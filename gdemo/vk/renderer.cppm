// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <cstddef> // For offsetof

#include <spdlog/spdlog.h>

export module gdemo:renderer;

import :window;
import :debug_ui;
import :frame_context;
import :render_graph;
import :level_mesh;
import :level_shaders;
import :camera;

import glm;

namespace gdemo
{

/// @brief Per-frame shader input. Mirrors shaders/level.glsl, in std140.
struct frame_uniforms {
    glm::mat4 view_proj;
    glm::vec4 eye;
    glm::mat3x4 sky_rotation; // A mat3, which has padded columns
    std::array<glm::vec4, light_style_count / 4> light_styles;
    float wave_phase;
};
static_assert(sizeof(frame_uniforms) == 180);

/// @brief Where a texture_motion is at some point in time.
struct texture_shift {
    glm::vec2 sway;
    glm::vec2 sway_phase;
    glm::vec2 scroll;
    glm::vec2 flow;
};

/// @brief Per-draw shader input.
struct draw_constants {
    glm::mat4 transform;
    texture_shift shift;
    enum class surface : std::uint32_t { opaque, translucent, sky } kind;
};
static_assert(sizeof(draw_constants) == 100);

/// @brief What the simulation wants to show.
export struct frame_view {
    camera eye;
    std::chrono::duration<float> time; // Drives the lights, the sky, textures and liquids

    // One for each model of the level. The identity leaves a model where the level has it.
    std::span<const glm::mat4> model_transforms;
};

export class [[nodiscard("renderer owns GPU resources and must outlive the render loop")]] renderer
{
public:
    static constexpr unsigned int renderer_version = vk::makeApiVersion(0, 0, 0, 1);

    renderer(const std::string& title, level_mesh mesh, unsigned int width, unsigned int height,
             window::creation_mode mode = window::creation_mode::windowed,
             present_policy policy = present_policy::vsync,
             const vk::PhysicalDeviceFeatures& required_features = {},
             std::optional<unsigned int> gpu_index = std::nullopt);
    ~renderer();

    // The graph refers to the other members
    renderer(renderer&&) = delete;
    renderer& operator=(renderer&&) = delete;

    void show() { window_.show(); }

    void resize(vk::Extent2D size);

    /// @brief Takes effect with the next frame.
    void set_present_policy(present_policy policy) noexcept;

    void set_fullscreen(bool fullscreen);

    /// @brief Drawn on top of the level. Build it before draw().
    [[nodiscard]] debug_ui& ui() noexcept { return ui_; }

    void draw(const frame_view& view);

private:
    void build_graph();
    void update_frame_uniforms(const frame_view& view);
    void draw_level(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf);

    /// @return ``false`` if the window has no area to draw on
    bool recreate_swapchain(unsigned int width, unsigned int height);

private:
    window window_;
    instance instance_;
    window_surface surface_;
    device device_;

    static constexpr std::size_t frames_in_flight = 2;
    std::array<frame_context, frames_in_flight> frames_;
    std::size_t frame_index_ = 0;

    swapchain swapchain_;

    // The graph refers to them, so they must outlive it
    shader level_vert_;
    shader level_frag_;
    debug_ui ui_;
    render_graph graph_;
    node_handle<buffer_resource> frame_uniform_buffer_;

    level_mesh mesh_;
    std::span<const glm::mat4> model_transforms_; // For draw_level(); only valid during draw()
    std::vector<texture_shift> texture_shifts_;   // For draw_level(), one for each texture
    frame_uniforms uniforms_{};

    present_policy present_policy_;
    bool swapchain_stale_ = false; // Recreate it before the next frame
};

[[nodiscard]] static std::vector<const char*> optional_layers_extensions()
{
    const std::vector<const char*> ext{
#if !defined(NDEBUG)
        // Drivers don't check how the API is used, and mistakes tend to end in a crash
        "VK_LAYER_KHRONOS_validation",
#endif
    };
    return ext;
}

[[nodiscard]] static std::vector<const char*> optional_instance_extensions()
{
    const std::vector<const char*> ext{
#if !defined(NDEBUG)
        // For object names and validation messages
        vk::EXTDebugUtilsExtensionName,
#endif
    };
    return ext;
}

static constexpr std::array<const char* const, 1> required_device_extensions = {
    vk::KHRSwapchainExtensionName,
};

renderer::renderer(const std::string& title, level_mesh mesh, unsigned int width,
                   unsigned int height, window::creation_mode mode, present_policy policy,
                   const vk::PhysicalDeviceFeatures& required_features,
                   std::optional<unsigned int> gpu_index)
    : window_(title, width, height, mode)

    , instance_(title, title, renderer_version, renderer_version,
                window::required_instance_extensions(), optional_layers_extensions(),
                optional_instance_extensions())

    , surface_(window_, instance_)

    , device_(instance_, surface_, required_device_extensions, required_features, gpu_index)

    , frames_{frame_context{device_}, frame_context{device_}}

    , swapchain_(device_, surface_, width, height, policy)

    , level_vert_(device_, vk::ShaderStageFlagBits::eVertex, "level.vert", shaders::level_vert())
    , level_frag_(device_, vk::ShaderStageFlagBits::eFragment, "level.frag", shaders::level_frag())
    , ui_(window_, instance_, device_, frames_in_flight)
    , frame_uniform_buffer_(
          graph_.add<buffer_resource>("frame uniforms", vk::BufferUsageFlagBits::eUniformBuffer))

    , mesh_(std::move(mesh))
    , present_policy_(policy)
{
    if (mode != window::creation_mode::fullscreen) {
        window_.set_minimum_size(width / 2, height / 2);
    }

    build_graph();
    graph_.compile(device_, swapchain_);
}

void renderer::build_graph()
{
    auto back_buffer =
        graph_.add<image_resource>("back buffer", vk::ImageUsageFlagBits::eColorAttachment);
    back_buffer->bind_to_swapchain();

    auto depth_buffer =
        graph_.add<image_resource>("depth buffer", vk::ImageUsageFlagBits::eDepthStencilAttachment);
    depth_buffer->format(vk::Format::eD32Sfloat);

    // Tells the graph the size; draw() fills it in
    frame_uniform_buffer_->schedule_upload(std::span<const frame_uniforms>{&uniforms_, 1});

    auto vertices =
        graph_.add<buffer_resource>("level vertices", vk::BufferUsageFlagBits::eVertexBuffer);
    vertices->add_vertex_attribute(vk::Format::eR32G32B32Sfloat, offsetof(level_mesh::vertex, pos));
    vertices->add_vertex_attribute(vk::Format::eR32G32Sfloat, offsetof(level_mesh::vertex, uv));
    vertices->add_vertex_attribute(vk::Format::eR32G32Sfloat,
                                   offsetof(level_mesh::vertex, light_uv));
    vertices->add_vertex_attribute(vk::Format::eR32Sfloat,
                                   offsetof(level_mesh::vertex, light_step));
    vertices->add_vertex_attribute(vk::Format::eR8G8B8A8Unorm, offsetof(level_mesh::vertex, color));
    vertices->add_vertex_attribute(vk::Format::eR8G8B8A8Uint,
                                   offsetof(level_mesh::vertex, light_styles));
    vertices->add_vertex_attribute(vk::Format::eR32Sfloat, offsetof(level_mesh::vertex, wave));
    vertices->schedule_upload(std::span<const level_mesh::vertex>{mesh_.vertices});

    auto indices =
        graph_.add<buffer_resource>("level indices", vk::BufferUsageFlagBits::eIndexBuffer);
    indices->schedule_upload(std::span<const std::uint32_t>{mesh_.indices});

    auto stage = graph_.add<graphics_stage>("level");
    stage->set_options(graphics_stage::options::depth_test | graphics_stage::options::depth_write);
    const image_version level_drawn = stage->write(back_buffer, load_op::clear);
    stage->write(depth_buffer, load_op::clear);
    stage->read(vertices);
    stage->bind_buffer(vertices, 0);
    stage->read(indices);
    stage->read(frame_uniform_buffer_);
    stage->bind_buffer(frame_uniform_buffer_, 0);

    const auto add_texture = [this](level_mesh::texture& src, auto use) {
        auto tex = graph_.add<texture_resource>(src.name, vk::Format::eR8G8B8A8Unorm,
                                                vk::Extent2D{src.width, src.height}, src.mip_levels,
                                                src.layers);
        tex->address_mode(src.repeat ? vk::SamplerAddressMode::eRepeat
                                     : vk::SamplerAddressMode::eClampToEdge);
        tex->schedule_upload(std::move(src.texels));
        use(tex);
    };
    add_texture(mesh_.lightmap, [&](const auto& tex) { stage->bind_texture(tex, 1); });
    for (level_mesh::texture& src : mesh_.textures) {
        // Materials are numbered like the textures
        add_texture(src, [&](const auto& tex) { stage->add_material(tex); });
    }

    // One pipeline draws everything: opaque surfaces have an alpha of 1, and translucent ones are
    // sorted, so they may write depth
    stage->set_blend_attachment({
        true,
        vk::BlendFactor::eOne,
        vk::BlendFactor::eOneMinusSrcAlpha,
        vk::BlendOp::eAdd,
        vk::BlendFactor::eOne,
        vk::BlendFactor::eOneMinusSrcAlpha,
        vk::BlendOp::eAdd,
    });
    stage->add_push_constant_range({
        vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
        0,
        sizeof(draw_constants),
    });
    stage->add_shader(level_vert_);
    stage->add_shader(level_frag_);
    stage->set_on_record([this](const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf) {
        draw_level(pass, cmd_buf);
    });

    auto overlay = graph_.add<graphics_stage>("debug ui");
    overlay->write(level_drawn, load_op::load);
    overlay->set_on_create(
        [this](const graphics_pass& pass) { ui_.create_pipeline(pass.formats.create_info()); });
    overlay->set_on_record(
        [this](const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf) {
            ui_.record(*cmd_buf, pass.extent);
        });
}

renderer::~renderer()
{
    device_.handle().waitIdle();
}

void renderer::resize(vk::Extent2D size)
{
    recreate_swapchain(size.width, size.height);
}

void renderer::set_present_policy(present_policy policy) noexcept
{
    if (policy != present_policy_) {
        present_policy_ = policy;
        swapchain_stale_ = true;
    }
}

bool renderer::recreate_swapchain(unsigned int width, unsigned int height)
{
    if (width == 0 || height == 0) {
        swapchain_stale_ = true;
        return false;
    }

    device_.handle().waitIdle();

    spdlog::trace("Resize window: {}x{} vsync:{}", width, height,
                  present_policy_ == present_policy::vsync);

    swapchain_.recreate(device_, surface_, width, height, present_policy_);
    graph_.rebuild_swapchain_targets(device_, swapchain_);
    swapchain_stale_ = false;
    return true;
}

void renderer::set_fullscreen(bool fullscreen)
{
    device_.handle().waitIdle();
    window_.set_fullscreen(fullscreen);
}

/// @brief Takes off whole periods, because small numbers are more precise in the shader.
[[nodiscard]] static glm::vec2 advance(glm::vec2 speed, std::chrono::duration<float> time,
                                       float period) noexcept
{
    return glm::mod(speed * time.count(), period);
}

[[nodiscard]] static texture_shift shift_at(const texture_motion& motion,
                                            std::chrono::duration<float> time) noexcept
{
    return {
        .sway = motion.sway,
        .sway_phase = advance(motion.sway_speed, time, 2.0f * std::numbers::pi_v<float>),
        .scroll = advance(motion.scroll, time, 1.0f),
        .flow = advance(motion.flow, time, 1.0f),
    };
}

void renderer::update_frame_uniforms(const frame_view& view)
{
    const auto [width, height] = swapchain_.extent();
    uniforms_.view_proj =
        view.eye.view_projection(static_cast<float>(width) / static_cast<float>(height));
    uniforms_.eye = glm::vec4{view.eye.viewpoint.position, 1.0f};

    // Turning the sky is the same as turning the view direction the other way
    const float angle = -glm::radians(mesh_.sky_degrees_per_minute * view.time.count() / 60.0f);
    uniforms_.sky_rotation = glm::mat3x4{glm::rotate(glm::mat4{1.0f}, angle, mesh_.sky_axis)};

    const auto styles = light_style_intensities(view.time);
    static_assert(sizeof(styles) == sizeof(uniforms_.light_styles));
    std::memcpy(&uniforms_.light_styles, &styles, sizeof(styles));

    // Genesis3D ties it to the frame rate, so there is no right value
    static constexpr std::chrono::duration<float> wave_period{2.0f};
    uniforms_.wave_phase =
        2.0f * std::numbers::pi_v<float> * std::fmod(view.time / wave_period, 1.0f);

    frame_uniform_buffer_->schedule_upload(std::span<const frame_uniforms>{&uniforms_, 1});
}

void renderer::draw_level(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf)
{
    const auto draw = [&](const level_mesh::batch& batch, draw_constants::surface kind) {
        pass.bind_material(cmd_buf, batch.texture);
        cmd_buf.pushConstants<draw_constants>(
            *pass.layout, vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
            draw_constants{model_transforms_[batch.model], texture_shifts_[batch.texture], kind});
        cmd_buf.drawIndexed(batch.index_count, 1, batch.first_index, 0, 0);
    };

    for (const level_mesh::batch& batch : mesh_.opaque) {
        draw(batch, batch.texture == mesh_.sky_texture ? draw_constants::surface::sky
                                                       : draw_constants::surface::opaque);
    }

    // Blending needs the farthest ones first
    std::ranges::sort(mesh_.translucent, std::greater{},
                      [&, eye = glm::vec3{uniforms_.eye}](const level_mesh::batch& batch) {
                          const glm::vec4 center{batch.center, 1.0f};
                          const glm::vec3 d =
                              glm::vec3{model_transforms_[batch.model] * center} - eye;
                          return glm::dot(d, d);
                      });
    for (const level_mesh::batch& batch : mesh_.translucent) {
        draw(batch, draw_constants::surface::translucent);
    }
}

void renderer::draw(const frame_view& view)
{
    if (view.model_transforms.size() != mesh_.model_count) {
        throw std::logic_error{std::format("{} transforms for {} models",
                                           view.model_transforms.size(), mesh_.model_count)};
    }
    model_transforms_ = view.model_transforms;
    texture_shifts_.assign_range(mesh_.textures |
                                 std::views::transform([&](const level_mesh::texture& tex) {
                                     return shift_at(tex.motion, view.time);
                                 }));

    if (swapchain_stale_) {
        const auto [width, height] = window_.size_in_pixels();
        if (!recreate_swapchain(width, height)) {
            return;
        }
    }

    frame_context& frame = frames_[frame_index_];
    frame.wait();

    const auto image_index = swapchain_.acquire_next_image_index(frame.image_available());
    if (!image_index) {
        swapchain_stale_ = true;
        return;
    }

    frame.begin(); // Only now, because from here on the frame has to be submitted
    update_frame_uniforms(view);
    graph_.render(device_, *image_index, frame);

    const vk::Semaphore& finished = swapchain_.render_finished(*image_index);
    frame.submit(device_, finished);
    frame_index_ = (frame_index_ + 1) % frames_.size();

    const vk::PresentInfoKHR present_info{1, &finished, 1, &swapchain_.handle(), &*image_index};
    switch (const vk::Result rc = device_.present(present_info)) {
    case vk::Result::eSuccess:
        break;
    case vk::Result::eSuboptimalKHR:
    case vk::Result::eErrorOutOfDateKHR:
        swapchain_stale_ = true;
        break;
    default:
        throw std::system_error{vk::make_error_code(rc), "present"};
    }
}

} // namespace gdemo
