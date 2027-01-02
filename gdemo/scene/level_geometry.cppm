// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <cstddef> // For offsetof

export module gdemo:level_geometry;

import :device;
import :level_mesh;
import :level_shaders;
import :render_graph;
import :scene_view;
import :shader;

import glm;

namespace gdemo
{

/// @brief Where a texture_motion is at some point in time.
struct texture_shift {
    glm::vec2 sway;
    glm::vec2 sway_phase;
    glm::vec2 scroll;
    glm::vec2 flow;
};

/// @brief Per-draw shader input. Mirrors shaders/level.glsl.
struct draw_constants {
    glm::mat4 transform;
    texture_shift shift;
    enum class surface : std::uint32_t { opaque, translucent, sky } kind;
};
static_assert(sizeof(draw_constants) == 100);

/// @brief What a stage needs to light surfaces. Mirrors shaders/lights.glsl.
struct surface_lights {
    node_handle<buffer_resource> lights;
    node_handle<buffer_resource> grid;
    image_version shadow_maps;
};

/// @brief The surfaces of a level, for any stage that draws them.
class level_geometry
{
public:
    level_geometry(const device& dev, render_graph& graph, level_mesh mesh);

    // Stages refer to it
    level_geometry(level_geometry&&) = delete;
    level_geometry& operator=(level_geometry&&) = delete;

    [[nodiscard]] const level_mesh& mesh() const noexcept { return mesh_; }

    /// @brief Gives a stage what it needs to call draw() or draw_mirror().
    /// @param uniforms The frame_uniforms of the camera
    void set_up(graphics_stage& stage, const node_handle<buffer_resource>& uniforms,
                const surface_lights& lights) const
    {
        set_up(stage, uniforms, lights, level_frag_);
    }

    /// @overload
    /// @param frag Used instead of shaders/level.frag
    void set_up(graphics_stage& stage, const node_handle<buffer_resource>& uniforms,
                const surface_lights& lights, const shader& frag) const;

    /// @brief Moves on to the next frame.
    /// @param model_transforms One for each model. They must stay valid until the frame is
    /// recorded.
    void update(std::span<const glm::mat4> model_transforms, std::chrono::duration<float> time);

    /// @brief Where a model is in this frame.
    [[nodiscard]] const glm::mat4& model_transform(std::uint32_t model) const
    {
        return model_transforms_[model];
    }

    /// @brief Draws everything, apart from the faces of one mirror.
    void draw(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf, glm::vec3 eye,
              std::optional<std::uint32_t> skipped_mirror);

    void draw_mirror(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf,
                     std::uint32_t mirror) const;

private:
    void draw_batch(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf,
                    const level_mesh::batch& batch, draw_constants::surface kind) const;

    shader level_vert_;
    shader level_frag_;

    level_mesh mesh_;
    node_handle<buffer_resource> vertices_;
    node_handle<buffer_resource> indices_;
    node_handle<texture_resource> lightmap_;
    std::vector<node_handle<texture_resource>> textures_;

    std::span<const glm::mat4> model_transforms_; // Only valid while a frame is drawn
    std::vector<texture_shift> texture_shifts_;   // One for each texture
};

/// @brief Hands the texels over to the graph.
[[nodiscard]] static node_handle<texture_resource> add_texture(render_graph& graph,
                                                               level_mesh::texture& src)
{
    auto tex = graph.add<texture_resource>(src.name, vk::Format::eR8G8B8A8Unorm,
                                           vk::Extent2D{src.width, src.height}, src.mip_levels,
                                           src.layers);
    tex->address_mode(src.repeat ? vk::SamplerAddressMode::eRepeat
                                 : vk::SamplerAddressMode::eClampToEdge);
    tex->schedule_upload(std::move(src.texels));
    return tex;
}

level_geometry::level_geometry(const device& dev, render_graph& graph, level_mesh mesh)
    : level_vert_(dev, vk::ShaderStageFlagBits::eVertex, "level.vert", shaders::level_vert())
    , level_frag_(dev, vk::ShaderStageFlagBits::eFragment, "level.frag", shaders::level_frag())
    , mesh_(std::move(mesh))
    , vertices_(
          graph.add<buffer_resource>("level vertices", vk::BufferUsageFlagBits::eVertexBuffer))
    , indices_(graph.add<buffer_resource>("level indices", vk::BufferUsageFlagBits::eIndexBuffer))
    , lightmap_(add_texture(graph, mesh_.lightmap))
    , textures_(std::from_range, mesh_.textures | std::views::transform([&](auto& src) {
                                     return add_texture(graph, src);
                                 }))
{
    using vertex = level_mesh::vertex;
    vertices_->add_vertex_attribute(vk::Format::eR32G32B32Sfloat, offsetof(vertex, pos));
    vertices_->add_vertex_attribute(vk::Format::eR32G32Sfloat, offsetof(vertex, uv));
    vertices_->add_vertex_attribute(vk::Format::eR32G32Sfloat, offsetof(vertex, light_uv));
    vertices_->add_vertex_attribute(vk::Format::eR32Sfloat, offsetof(vertex, light_step));
    vertices_->add_vertex_attribute(vk::Format::eR16G16B16A16Snorm, offsetof(vertex, normal));
    vertices_->add_vertex_attribute(vk::Format::eR8G8B8A8Unorm, offsetof(vertex, color));
    vertices_->add_vertex_attribute(vk::Format::eR8G8B8A8Unorm, offsetof(vertex, ambient));
    vertices_->add_vertex_attribute(vk::Format::eR8G8B8A8Uint, offsetof(vertex, light_styles));
    vertices_->add_vertex_attribute(vk::Format::eR32Sfloat, offsetof(vertex, wave));
    vertices_->add_vertex_attribute(vk::Format::eR32Sfloat, offsetof(vertex, glow));
    vertices_->schedule_upload(std::span<const vertex>{mesh_.vertices});
    indices_->schedule_upload(std::span<const std::uint32_t>{mesh_.indices});
}

void level_geometry::set_up(graphics_stage& stage, const node_handle<buffer_resource>& uniforms,
                            const surface_lights& lights, const shader& frag) const
{
    stage.set_options(graphics_stage::options::depth_test | graphics_stage::options::depth_write);
    stage.read(vertices_);
    stage.bind_buffer(vertices_, 0);
    stage.read(indices_);
    stage.read(uniforms);
    stage.bind_buffer(uniforms, 0);

    // One pipeline draws everything, because opaque surfaces have an alpha of 1
    stage.set_blend_attachment({
        true,
        vk::BlendFactor::eOne,
        vk::BlendFactor::eOneMinusSrcAlpha,
        vk::BlendOp::eAdd,
        vk::BlendFactor::eOne,
        vk::BlendFactor::eOneMinusSrcAlpha,
        vk::BlendOp::eAdd,
    });
    stage.add_push_constant_range({
        vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
        0,
        sizeof(draw_constants),
    });
    stage.add_shader(level_vert_);
    stage.add_shader(frag);

    stage.bind_texture(lightmap_, 1);
    stage.read(lights.lights);
    stage.bind_buffer(lights.lights, 3);
    stage.read(lights.grid);
    stage.bind_buffer(lights.grid, 4);
    stage.bind_texture(lights.shadow_maps, 5);
    for (const auto& tex : textures_) {
        stage.add_material(tex); // Materials are numbered like the textures
    }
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

void level_geometry::update(std::span<const glm::mat4> model_transforms,
                            std::chrono::duration<float> time)
{
    if (model_transforms.size() != mesh_.model_count) {
        throw std::logic_error{std::format("{} transforms for {} models", model_transforms.size(),
                                           mesh_.model_count)};
    }
    model_transforms_ = model_transforms;
    texture_shifts_.assign_range(mesh_.textures |
                                 std::views::transform([time](const level_mesh::texture& tex) {
                                     return shift_at(tex.motion, time);
                                 }));
}

void level_geometry::draw_batch(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf,
                                const level_mesh::batch& batch, draw_constants::surface kind) const
{
    pass.bind_material(cmd_buf, batch.texture);
    cmd_buf.pushConstants<draw_constants>(
        *pass.layout, vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
        draw_constants{model_transforms_[batch.model], texture_shifts_[batch.texture], kind});
    cmd_buf.drawIndexed(batch.index_count, 1, batch.first_index, 0, 0);
}

void level_geometry::draw_mirror(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf,
                                 std::uint32_t mirror) const
{
    for (const level_mesh::batch& batch : mesh_.translucent) {
        if (batch.mirror == mirror) {
            draw_batch(pass, cmd_buf, batch, draw_constants::surface::translucent);
        }
    }
}

void level_geometry::draw(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf,
                          glm::vec3 eye, std::optional<std::uint32_t> skipped_mirror)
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
        if (!skipped_mirror || batch.mirror != skipped_mirror) {
            // They are sorted, so depth is only there for the effects, which come later. What is
            // behind glass or in water should show.
            cmd_buf.setDepthWriteEnable(!batch.see_through);
            draw_batch(pass, cmd_buf, batch, draw_constants::surface::translucent);
        }
    }
}

} // namespace gdemo
