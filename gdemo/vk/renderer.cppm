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
import :stage_time;

import glm;

namespace gdemo
{

/// @brief Per-frame shader input. Mirrors shaders/level.glsl, in std140.
struct frame_uniforms {
    glm::mat4 view_proj;
    glm::vec4 eye;
    glm::mat3x4 sky_rotation; // A mat3, which has padded columns
    std::array<glm::vec4, light_style_count / 4> light_styles;
    glm::vec4 clip_plane;
    float wave_phase;
};
static_assert(sizeof(frame_uniforms) == 196);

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

/// @brief How the picture is developed from the light in the level.
export struct picture_settings {
    float exposure = 0.0f; // In stops: each one doubles the light
    float bloom = 0.1f;    // The share of the light that is spread around; 0 turns it off
};

/// @brief Push constants of shaders/tonemap.frag.
struct tonemap_constants {
    float exposure; // A factor
    float bloom_share;
};

/// @brief What the simulation wants to show.
export struct frame_view {
    camera eye;
    std::chrono::duration<float> time; // Drives the lights, the sky, textures and liquids

    // One for each model of the level. The identity leaves a model where the level has it.
    std::span<const glm::mat4> model_transforms;

    picture_settings picture;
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

    /// @brief How long the GPU took for each stage of a recent frame. See render_graph.
    [[nodiscard]] std::span<const stage_time> stage_times() const noexcept { return stage_times_; }

private:
    void build_graph();
    /// @brief Adds the stages that turn the finished scene into what the display shows.
    /// @return The back buffer with the picture on it
    [[nodiscard]] image_version add_post_processing(const image_version& scene,
                                                    const image_version& back_buffer);
    void update_frame_uniforms(const frame_view& view);
    /// @brief Finds the mirror to reflect in this frame, which is the nearest one in view.
    /// @details There is only one image for reflections. Other mirrors just show their texture.
    [[nodiscard]] std::optional<std::uint32_t> find_visible_mirror() const;

    /// @return A rectangle in pixels around all the faces of a mirror
    [[nodiscard]] vk::Rect2D screen_bounds(std::uint32_t mirror) const;

    void draw_batch(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf,
                    const level_mesh::batch& batch, draw_constants::surface kind) const;
    /// @brief Draws everything but the mirror that reflects in this frame.
    void draw_level(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf,
                    glm::vec3 eye);
    void draw_mirror(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf) const;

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
    shader mirror_frag_;
    shader fullscreen_vert_;
    shader bloom_down_frag_;
    shader bloom_up_frag_;
    shader tonemap_frag_;
    debug_ui ui_;
    render_graph graph_;
    node_handle<buffer_resource> frame_uniform_buffer_;
    node_handle<buffer_resource> reflection_uniform_buffer_;

    level_mesh mesh_;
    std::span<const glm::mat4> model_transforms_; // For draw_level(); only valid during draw()
    std::vector<texture_shift> texture_shifts_;   // For draw_level(), one for each texture
    frame_uniforms uniforms_{};
    frame_uniforms reflection_uniforms_{}; // As seen from the mirrored camera
    std::optional<std::uint32_t> mirror_;  // The one to reflect in this frame
    vk::Rect2D mirror_bounds_;             // Where it is on the screen

    picture_settings picture_;

    std::vector<stage_time> stage_times_;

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

/// @brief Adds what the shaders need.
[[nodiscard]] static vk::PhysicalDeviceFeatures with_shader_features(
    vk::PhysicalDeviceFeatures features) noexcept
{
    features.shaderClipDistance = true;
    return features;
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

    , device_(instance_, surface_, required_device_extensions,
              with_shader_features(required_features), gpu_index)

    , frames_{frame_context{device_}, frame_context{device_}}

    , swapchain_(device_, surface_, width, height, policy)

    , level_vert_(device_, vk::ShaderStageFlagBits::eVertex, "level.vert", shaders::level_vert())
    , level_frag_(device_, vk::ShaderStageFlagBits::eFragment, "level.frag", shaders::level_frag())
    , mirror_frag_(device_, vk::ShaderStageFlagBits::eFragment, "mirror.frag",
                   shaders::mirror_frag())
    , fullscreen_vert_(device_, vk::ShaderStageFlagBits::eVertex, "fullscreen.vert",
                       shaders::fullscreen_vert())
    , bloom_down_frag_(device_, vk::ShaderStageFlagBits::eFragment, "bloom_down.frag",
                       shaders::bloom_down_frag())
    , bloom_up_frag_(device_, vk::ShaderStageFlagBits::eFragment, "bloom_up.frag",
                     shaders::bloom_up_frag())
    , tonemap_frag_(device_, vk::ShaderStageFlagBits::eFragment, "tonemap.frag",
                    shaders::tonemap_frag())
    , ui_(window_, instance_, device_, frames_in_flight)
    , frame_uniform_buffer_(
          graph_.add<buffer_resource>("frame uniforms", vk::BufferUsageFlagBits::eUniformBuffer))
    , reflection_uniform_buffer_(graph_.add<buffer_resource>(
          "reflection uniforms", vk::BufferUsageFlagBits::eUniformBuffer))

    , mesh_(std::move(mesh))
    , present_policy_(policy)
{
    if (mode != window::creation_mode::fullscreen) {
        window_.set_minimum_size(width / 2, height / 2);
    }

    build_graph();
    graph_.compile(device_, swapchain_);
}

/// @brief Of everything that is drawn before tone mapping, where light can be brighter than white.
/// @details Every device can blend and filter it.
static constexpr vk::Format hdr_format = vk::Format::eR16G16B16A16Sfloat;

image_version renderer::add_post_processing(const image_version& scene,
                                            const image_version& back_buffer)
{
    const auto set_up_bloom = [this](node_handle<graphics_stage>& stage, const shader& frag) {
        stage->add_shader(fullscreen_vert_);
        stage->add_shader(frag);
        stage->time_as("bloom");
        stage->set_condition([this] { return picture_.bloom > 0.0f; });
    };

    // The smallest image is 1/64 of the size, so the glow reaches far with few samples
    static constexpr std::uint32_t bloom_levels = 6;
    std::vector<image_version> levels;
    for (std::uint32_t i = 0; i != bloom_levels; ++i) {
        auto image = graph_.add<image_resource>(std::format("bloom 1/{}", 2u << i),
                                                vk::ImageUsageFlagBits::eColorAttachment |
                                                    vk::ImageUsageFlagBits::eSampled);
        image->format(hdr_format);
        image->halve(i + 1);

        auto stage = graph_.add<graphics_stage>(std::format("bloom down to 1/{}", 2u << i));
        set_up_bloom(stage, bloom_down_frag_);
        stage->bind_texture(i == 0 ? scene : levels.back(), 0);
        stage->add_push_constant_range(
            {vk::ShaderStageFlagBits::eFragment, 0, sizeof(std::uint32_t)});
        const std::uint32_t is_first = i == 0;
        stage->set_on_record(
            [is_first](const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf) {
                cmd_buf.pushConstants<std::uint32_t>(
                    *pass.layout, vk::ShaderStageFlagBits::eFragment, 0, is_first);
                cmd_buf.draw(3, 1, 0, 0);
            });
        levels.push_back(stage->write(image, load_op::discard));
    }

    // Back up again. Each level takes in all the smaller ones.
    image_version bloom = levels.back();
    for (std::uint32_t i = bloom_levels - 1; i-- != 0;) {
        auto stage = graph_.add<graphics_stage>(std::format("bloom up to 1/{}", 2u << i));
        set_up_bloom(stage, bloom_up_frag_);
        stage->bind_texture(bloom, 0);
        stage->set_blend_attachment({
            true,
            vk::BlendFactor::eSrcAlpha,
            vk::BlendFactor::eOneMinusSrcAlpha,
            vk::BlendOp::eAdd,
            vk::BlendFactor::eOne,
            vk::BlendFactor::eZero,
            vk::BlendOp::eAdd,
        });
        stage->set_on_record([](const graphics_pass&, const vk::raii::CommandBuffer& cmd_buf) {
            cmd_buf.draw(3, 1, 0, 0);
        });
        bloom = stage->write(levels[i], load_op::load);
    }

    auto tonemap = graph_.add<graphics_stage>("tone mapping");
    tonemap->add_shader(fullscreen_vert_);
    tonemap->add_shader(tonemap_frag_);
    tonemap->bind_texture(scene, 0);
    tonemap->bind_texture(bloom, 1);
    tonemap->add_push_constant_range(
        {vk::ShaderStageFlagBits::eFragment, 0, sizeof(tonemap_constants)});
    tonemap->set_on_record(
        [this](const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf) {
            cmd_buf.pushConstants<tonemap_constants>(
                *pass.layout, vk::ShaderStageFlagBits::eFragment, 0,
                tonemap_constants{std::exp2(picture_.exposure), picture_.bloom});
            cmd_buf.draw(3, 1, 0, 0);
        });
    return tonemap->write(back_buffer, load_op::discard);
}

void renderer::build_graph()
{
    auto back_buffer =
        graph_.add<image_resource>("back buffer", vk::ImageUsageFlagBits::eColorAttachment);
    back_buffer->bind_to_swapchain();

    auto scene = graph_.add<image_resource>("scene", vk::ImageUsageFlagBits::eColorAttachment |
                                                         vk::ImageUsageFlagBits::eSampled);
    scene->format(hdr_format);

    auto depth_buffer =
        graph_.add<image_resource>("depth buffer", vk::ImageUsageFlagBits::eDepthStencilAttachment);
    depth_buffer->format(vk::Format::eD32Sfloat);

    // Tells the graph the size; draw() fills them in
    frame_uniform_buffer_->schedule_upload(std::span<const frame_uniforms>{&uniforms_, 1});
    reflection_uniform_buffer_->schedule_upload(
        std::span<const frame_uniforms>{&reflection_uniforms_, 1});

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
    vertices->add_vertex_attribute(vk::Format::eR32Sfloat, offsetof(level_mesh::vertex, glow));
    vertices->schedule_upload(std::span<const level_mesh::vertex>{mesh_.vertices});

    auto indices =
        graph_.add<buffer_resource>("level indices", vk::BufferUsageFlagBits::eIndexBuffer);
    indices->schedule_upload(std::span<const std::uint32_t>{mesh_.indices});

    // What all the stages share that draw any part of the level
    const auto set_up = [&](node_handle<graphics_stage>& stage,
                            const node_handle<buffer_resource>& uniforms, const shader& frag) {
        stage->set_options(graphics_stage::options::depth_test |
                           graphics_stage::options::depth_write);
        stage->read(vertices);
        stage->bind_buffer(vertices, 0);
        stage->read(indices);
        stage->read(uniforms);
        stage->bind_buffer(uniforms, 0);

        // One pipeline draws everything: opaque surfaces have an alpha of 1, and translucent ones
        // are sorted, so they may write depth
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
        stage->add_shader(frag);
    };
    const auto add_textures = [this](auto&... stages) {
        const auto add = [this](level_mesh::texture& src, auto use) {
            auto tex = graph_.add<texture_resource>(src.name, vk::Format::eR8G8B8A8Unorm,
                                                    vk::Extent2D{src.width, src.height},
                                                    src.mip_levels, src.layers);
            tex->address_mode(src.repeat ? vk::SamplerAddressMode::eRepeat
                                         : vk::SamplerAddressMode::eClampToEdge);
            tex->schedule_upload(std::move(src.texels));
            use(tex);
        };
        add(mesh_.lightmap, [&](const auto& tex) { (stages->bind_texture(tex, 1), ...); });
        for (level_mesh::texture& src : mesh_.textures) {
            // Materials are numbered like the textures
            add(src, [&](const auto& tex) { (stages->add_material(tex), ...); });
        }
    };

    auto stage = graph_.add<graphics_stage>("level");
    set_up(stage, frame_uniform_buffer_, level_frag_);
    stage->set_on_record([this](const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf) {
        draw_level(pass, cmd_buf, uniforms_.eye);
    });

    image_version color = scene;
    image_version depth = depth_buffer;
    if (mesh_.mirrors.empty()) {
        add_textures(stage);
        color = stage->write(color, load_op::clear);
        stage->write(depth, load_op::clear);
    } else {
        // First the level as the mirror shows it, then the mirror with this image on it, and then
        // the level around it
        auto reflection =
            graph_.add<image_resource>("reflection", vk::ImageUsageFlagBits::eColorAttachment |
                                                         vk::ImageUsageFlagBits::eSampled);
        reflection->format(hdr_format);

        auto reflection_stage = graph_.add<graphics_stage>("reflection");
        set_up(reflection_stage, reflection_uniform_buffer_, level_frag_);
        reflection_stage->set_front_face(vk::FrontFace::eCounterClockwise);
        const image_version reflection_drawn =
            reflection_stage->write(reflection, load_op::clear);
        depth = reflection_stage->write(depth, load_op::clear);
        reflection_stage->set_condition([this] { return mirror_.has_value(); });
        reflection_stage->set_on_record(
            [this](const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf) {
                // Nothing else of it shows, so this saves most of the shading
                cmd_buf.setScissor(0, mirror_bounds_);
                draw_level(pass, cmd_buf, reflection_uniforms_.eye);
            });

        auto mirror_stage = graph_.add<graphics_stage>("mirror");
        set_up(mirror_stage, frame_uniform_buffer_, mirror_frag_);
        mirror_stage->bind_texture(reflection_drawn, 2);
        color = mirror_stage->write(color, load_op::clear);
        depth = mirror_stage->write(depth, load_op::clear);
        mirror_stage->set_on_record(
            [this](const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf) {
                draw_mirror(pass, cmd_buf);
            });

        add_textures(stage, reflection_stage, mirror_stage);
        color = stage->write(color, load_op::load);
        stage->write(depth, load_op::load);
    }

    const image_version picture = add_post_processing(color, back_buffer);

    auto overlay = graph_.add<graphics_stage>("debug ui");
    overlay->write(picture, load_op::load);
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

/// @return `plane` after everything has moved by `transform`, with a normal of length 1
[[nodiscard]] static glm::vec4 transform_plane(const glm::mat4& transform, glm::vec4 plane) noexcept
{
    const glm::vec4 res = glm::transpose(glm::inverse(transform)) * plane;
    return res / glm::length(glm::vec3{res});
}

/// @return The matrix that swaps the two sides of `plane`, whose normal has length 1
[[nodiscard]] static glm::mat4 reflection(glm::vec4 plane) noexcept
{
    return glm::mat4{1.0f} - 2.0f * glm::outerProduct(glm::vec4{glm::vec3{plane}, 0.0f}, plane);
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

    uniforms_.clip_plane = glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}; // Everything is in front of it
    frame_uniform_buffer_->schedule_upload(std::span<const frame_uniforms>{&uniforms_, 1});

    mirror_ = find_visible_mirror();
    if (mirror_) {
        const level_mesh::mirror& mirror = mesh_.mirrors[*mirror_];
        const glm::vec4 plane = transform_plane(model_transforms_[mirror.model], mirror.plane);
        const glm::mat4 reflect = reflection(plane);
        mirror_bounds_ = screen_bounds(*mirror_);
        reflection_uniforms_ = uniforms_;
        reflection_uniforms_.view_proj = uniforms_.view_proj * reflect;
        reflection_uniforms_.eye = reflect * uniforms_.eye;
        reflection_uniforms_.clip_plane = plane;
        reflection_uniform_buffer_->schedule_upload(
            std::span<const frame_uniforms>{&reflection_uniforms_, 1});
    }
}

std::optional<std::uint32_t> renderer::find_visible_mirror() const
{
    const glm::vec3 eye{uniforms_.eye};

    std::optional<std::uint32_t> nearest;
    float min_distance = std::numeric_limits<float>::max();
    for (const level_mesh::batch& batch : mesh_.translucent) {
        if (!batch.mirror) {
            continue;
        }
        const glm::mat4& transform = model_transforms_[batch.model];
        const glm::vec4 plane = transform_plane(transform, mesh_.mirrors[*batch.mirror].plane);
        const float distance =
            glm::distance(glm::vec3{transform * glm::vec4{batch.center, 1.0f}}, eye);
        if (distance >= min_distance || glm::dot(plane, uniforms_.eye) <= 0.0f) {
            continue;
        }

        // It is out of view if all of it is beyond one side of the view frustum
        const glm::mat4 to_clip = uniforms_.view_proj * transform;
        unsigned int beyond = ~0u;
        for (const std::uint32_t i :
             std::span{mesh_.indices}.subspan(batch.first_index, batch.index_count)) {
            const glm::vec4 p = to_clip * glm::vec4{mesh_.vertices[i].pos, 1.0f};
            beyond &= (p.x < -p.w) << 0 | (p.x > p.w) << 1 | (p.y < -p.w) << 2 |
                      (p.y > p.w) << 3 | (p.z < 0.0f) << 4;
        }
        if (beyond == 0) {
            nearest = batch.mirror;
            min_distance = distance;
        }
    }
    return nearest;
}

vk::Rect2D renderer::screen_bounds(std::uint32_t mirror) const
{
    const auto [width, height] = swapchain_.extent();
    const glm::vec2 size{static_cast<float>(width), static_cast<float>(height)};

    glm::vec2 min = size;
    glm::vec2 max{0.0f};
    for (const level_mesh::batch& batch : mesh_.translucent) {
        if (batch.mirror != mirror) {
            continue;
        }
        const glm::mat4 to_clip = uniforms_.view_proj * model_transforms_[batch.model];
        for (const std::uint32_t i :
             std::span{mesh_.indices}.subspan(batch.first_index, batch.index_count)) {
            const glm::vec4 p = to_clip * glm::vec4{mesh_.vertices[i].pos, 1.0f};
            if (p.z < 0.0f) {
                // Clipping at the near plane makes corners of its own
                return {{}, {width, height}};
            }
            const glm::vec2 pixel = (glm::vec2{p} / p.w * 0.5f + 0.5f) * size;
            min = glm::min(min, pixel);
            max = glm::max(max, pixel);
        }
    }
    // One more pixel on each side makes up for rounding
    const glm::ivec2 first{glm::clamp(glm::floor(min) - 1.0f, glm::vec2{0.0f}, size)};
    const glm::ivec2 last{glm::clamp(glm::ceil(max) + 1.0f, glm::vec2{0.0f}, size)};
    const glm::uvec2 extent{last - first};
    return {{first.x, first.y}, {extent.x, extent.y}};
}

void renderer::draw_batch(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf,
                          const level_mesh::batch& batch, draw_constants::surface kind) const
{
    pass.bind_material(cmd_buf, batch.texture);
    cmd_buf.pushConstants<draw_constants>(
        *pass.layout, vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
        draw_constants{model_transforms_[batch.model], texture_shifts_[batch.texture], kind});
    cmd_buf.drawIndexed(batch.index_count, 1, batch.first_index, 0, 0);
}

void renderer::draw_mirror(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf) const
{
    for (const level_mesh::batch& batch : mesh_.translucent) {
        if (mirror_ && batch.mirror == mirror_) {
            draw_batch(pass, cmd_buf, batch, draw_constants::surface::translucent);
        }
    }
}

void renderer::draw_level(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf,
                          glm::vec3 eye)
{
    for (const level_mesh::batch& batch : mesh_.opaque) {
        draw_batch(pass, cmd_buf, batch,
                   batch.texture == mesh_.sky_texture ? draw_constants::surface::sky
                                                      : draw_constants::surface::opaque);
    }

    // Blending needs the farthest ones first
    std::ranges::sort(mesh_.translucent, std::greater{},
                      [&](const level_mesh::batch& batch) {
                          const glm::vec4 center{batch.center, 1.0f};
                          const glm::vec3 d =
                              glm::vec3{model_transforms_[batch.model] * center} - eye;
                          return glm::dot(d, d);
                      });
    for (const level_mesh::batch& batch : mesh_.translucent) {
        if (!mirror_ || batch.mirror != mirror_) {
            draw_batch(pass, cmd_buf, batch, draw_constants::surface::translucent);
        }
    }
}

void renderer::draw(const frame_view& view)
{
    if (view.model_transforms.size() != mesh_.model_count) {
        throw std::logic_error{std::format("{} transforms for {} models",
                                           view.model_transforms.size(), mesh_.model_count)};
    }
    model_transforms_ = view.model_transforms;
    picture_ = view.picture;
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
    stage_times_ = graph_.stage_times(frame);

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
