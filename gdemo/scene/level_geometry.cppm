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

/// @brief Where a texture_motion is at some point in time. Mirrors shaders/level.glsl, in std430.
struct texture_shift {
    glm::vec2 sway;
    glm::vec2 sway_phase;
    glm::vec2 scroll;
    glm::vec2 flow;
};

/// @brief What the instance index of a draw call refers to. Mirrors shaders/level.glsl, in std430.
struct level_draw {
    std::uint32_t model;
    std::uint32_t texture;
    enum class surface : std::uint32_t { opaque, translucent, sky } kind;
};
static_assert(sizeof(level_draw) == 12);

/// @brief What culling needs to know of a level_mesh::face. Mirrors shaders/culling.glsl, in
/// std430.
struct gpu_face {
    glm::vec3 min; // While its model is at rest, and so is the rest
    std::uint32_t first_index;
    glm::vec3 max;
    std::uint32_t index_count;
    glm::vec3 normal;
    float tilt; // The normals of the triangles are this far off at most
    glm::vec3 point;
    std::uint32_t draw;
};
static_assert(sizeof(gpu_face) == 64);

/// @brief What a stage needs to light surfaces. Mirrors shaders/lights.glsl.
struct surface_lights {
    const buffer_resource& lights;
    const buffer_resource& grid;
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

    /// @brief Gives a stage what it needs to draw the surfaces.
    /// @details The first instance of a draw call is an index into draws().
    /// @param uniforms The frame_uniforms of the camera
    void set_up(graphics_stage& stage, const buffer_resource& uniforms,
                const surface_lights& lights) const
    {
        set_up(stage, uniforms, lights, level_frag_);
    }

    /// @overload
    /// @param frag Used instead of shaders/level.frag
    void set_up(graphics_stage& stage, const buffer_resource& uniforms,
                const surface_lights& lights, const shader& frag) const;

    /// @brief Gives a stage what shaders/culling.glsl takes from the level.
    void set_up_culling(compute_stage& stage) const;

    [[nodiscard]] const shader& cull_early_shader() const noexcept { return cull_early_comp_; }
    [[nodiscard]] const shader& cull_late_shader() const noexcept { return cull_late_comp_; }
    [[nodiscard]] const shader& depth_pyramid_shader() const noexcept
    {
        return depth_pyramid_comp_;
    }

    [[nodiscard]] const buffer_resource& index_buffer() const noexcept { return indices_; }

    /// @brief Moves on to the next frame.
    /// @param model_transforms One for each model. They must stay valid until the frame is
    /// recorded.
    void update(std::span<const glm::mat4> model_transforms, std::chrono::duration<float> time);

    /// @brief Where a model is in this frame.
    [[nodiscard]] const glm::mat4& model_transform(std::uint32_t model) const
    {
        return model_transforms_[model];
    }

    /// @brief First the opaque batches of the mesh, and then the translucent ones.
    [[nodiscard]] std::span<const level_draw> draws() const noexcept { return draws_; }

    void draw_mirror(const vk::raii::CommandBuffer& cmd_buf, std::uint32_t mirror) const;

private:
    shader level_vert_;
    shader level_frag_;
    shader cull_early_comp_;
    shader cull_late_comp_;
    shader depth_pyramid_comp_;

    level_mesh mesh_;
    buffer_resource& vertices_;
    buffer_resource& indices_;
    buffer_resource& face_buffer_;
    buffer_resource& draw_buffer_;
    buffer_resource& transform_buffer_;
    buffer_resource& shift_buffer_;
    texture_resource& lightmap_;
    std::vector<std::reference_wrapper<const texture_resource>> textures_;

    std::vector<gpu_face> faces_;
    std::vector<level_draw> draws_;
    std::span<const glm::mat4> model_transforms_; // Only valid while a frame is drawn
    std::vector<texture_shift> texture_shifts_;   // One for each texture
};

/// @brief Hands the texels over to the graph.
[[nodiscard]] static texture_resource& add_texture(render_graph& graph, level_mesh::texture& src)
{
    auto& tex = graph.add<texture_resource>(src.name, vk::Format::eR8G8B8A8Unorm,
                                            vk::Extent2D{src.width, src.height}, src.mip_levels,
                                            src.layers);
    tex.address_mode(src.repeat ? vk::SamplerAddressMode::eRepeat
                                : vk::SamplerAddressMode::eClampToEdge);
    tex.schedule_upload(std::move(src.texels));
    return tex;
}

[[nodiscard]] static gpu_face to_gpu_face(const level_mesh& mesh, const level_mesh::face& face)
{
    const auto corners = std::span{mesh.indices}.subspan(face.first_index, face.index_count) |
                         std::views::transform([&](std::uint32_t i) { return mesh.vertices[i]; });
    const glm::vec3 first = corners.front().pos;

    gpu_face res{.min = first,
                 .first_index = face.first_index,
                 .max = first,
                 .index_count = face.index_count,
                 .normal = face.normal,
                 .tilt = 0.001f, // For what happens when vertices are rounded to pixels
                 .point = {},
                 .draw = face.batch};
    bool sways = false;
    float deepest = 0.0f; // Behind the first corner
    for (const level_mesh::vertex& v : corners) {
        res.min = glm::min(res.min, v.pos);
        res.max = glm::max(res.max, v.pos);
        deepest = std::min(deepest, glm::dot(v.pos - first, face.normal));
        sways = sways || v.wave != 0.0f;
    }
    res.point = first + deepest * face.normal;

    if (sways) {
        static constexpr glm::vec3 extent{4.0f, 0.0f, 5.0f}; // Mirrors shaders/level.vert
        res.min -= extent;
        res.max += extent;
        res.tilt = 1.0f; // So it is never taken for turned away
        return res;
    }
    for (const auto triangle : corners | std::views::chunk(3)) {
        const glm::dvec3 a{triangle[0].pos};
        // Seen from the front, they turn clockwise
        const glm::dvec3 normal =
            glm::cross(glm::dvec3{triangle[2].pos} - a, glm::dvec3{triangle[1].pos} - a);
        if (const double length = glm::length(normal); length > 0.0) {
            const double off = glm::distance(normal / length, glm::dvec3{face.normal});
            res.tilt = std::max(res.tilt, static_cast<float>(off));
        }
    }
    return res;
}

level_geometry::level_geometry(const device& dev, render_graph& graph, level_mesh mesh)
    : level_vert_(dev, vk::ShaderStageFlagBits::eVertex, "level.vert", shaders::level_vert())
    , level_frag_(dev, vk::ShaderStageFlagBits::eFragment, "level.frag", shaders::level_frag())
    , cull_early_comp_(dev, vk::ShaderStageFlagBits::eCompute, "cull_early.comp",
                       shaders::cull_early_comp())
    , cull_late_comp_(dev, vk::ShaderStageFlagBits::eCompute, "cull_late.comp",
                      shaders::cull_late_comp())
    , depth_pyramid_comp_(dev, vk::ShaderStageFlagBits::eCompute, "depth_pyramid.comp",
                          shaders::depth_pyramid_comp())
    , mesh_(std::move(mesh))
    , vertices_(
          graph.add<buffer_resource>("level vertices", vk::BufferUsageFlagBits::eVertexBuffer))
    , indices_(
          graph.add<buffer_resource>("level indices", vk::BufferUsageFlagBits::eIndexBuffer |
                                                          vk::BufferUsageFlagBits::eStorageBuffer))
    , face_buffer_(
          graph.add<buffer_resource>("level faces", vk::BufferUsageFlagBits::eStorageBuffer))
    , draw_buffer_(
          graph.add<buffer_resource>("level draws", vk::BufferUsageFlagBits::eStorageBuffer))
    , transform_buffer_(
          graph.add<buffer_resource>("model transforms", vk::BufferUsageFlagBits::eStorageBuffer))
    , shift_buffer_(
          graph.add<buffer_resource>("texture shifts", vk::BufferUsageFlagBits::eStorageBuffer))
    , lightmap_(add_texture(graph, mesh_.lightmap))
    , textures_(std::from_range, mesh_.textures | std::views::transform([&](auto& src) {
                                     return std::cref(add_texture(graph, src));
                                 }))
    , texture_shifts_(mesh_.textures.size())
{
    using vertex = level_mesh::vertex;
    vertices_.add_vertex_attribute(vk::Format::eR32G32B32Sfloat, offsetof(vertex, pos));
    vertices_.add_vertex_attribute(vk::Format::eR32G32Sfloat, offsetof(vertex, uv));
    vertices_.add_vertex_attribute(vk::Format::eR32G32Sfloat, offsetof(vertex, light_uv));
    vertices_.add_vertex_attribute(vk::Format::eR32Sfloat, offsetof(vertex, light_step));
    vertices_.add_vertex_attribute(vk::Format::eR16G16B16A16Snorm, offsetof(vertex, normal));
    vertices_.add_vertex_attribute(vk::Format::eR8G8B8A8Unorm, offsetof(vertex, color));
    vertices_.add_vertex_attribute(vk::Format::eR8G8B8A8Unorm, offsetof(vertex, ambient));
    vertices_.add_vertex_attribute(vk::Format::eR8G8B8A8Uint, offsetof(vertex, light_styles));
    vertices_.add_vertex_attribute(vk::Format::eR32Sfloat, offsetof(vertex, wave));
    vertices_.add_vertex_attribute(vk::Format::eR32Sfloat, offsetof(vertex, glow));
    vertices_.schedule_upload(std::span<const vertex>{mesh_.vertices});
    indices_.schedule_upload(std::span<const std::uint32_t>{mesh_.indices});

    faces_.assign_range(mesh_.faces | std::views::transform([this](const level_mesh::face& face) {
                            return to_gpu_face(mesh_, face);
                        }));
    face_buffer_.schedule_upload(std::span<const gpu_face>{faces_});

    using enum level_draw::surface;
    for (const level_mesh::batch& b : mesh_.opaque) {
        draws_.emplace_back(b.model, b.texture, b.texture == mesh_.sky_texture ? sky : opaque);
    }
    for (const level_mesh::batch& b : mesh_.translucent) {
        draws_.emplace_back(b.model, b.texture, translucent);
    }
    draw_buffer_.schedule_upload(std::span<const level_draw>{draws_});
    // update() fills them in
    transform_buffer_.reserve<glm::mat4>(mesh_.model_count);
    shift_buffer_.reserve<texture_shift>(texture_shifts_.size());
}

void level_geometry::set_up(graphics_stage& stage, const buffer_resource& uniforms,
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
    stage.add_shader(level_vert_);
    stage.add_shader(frag);

    stage.bind_texture(lightmap_, 1);
    stage.read(lights.lights);
    stage.bind_buffer(lights.lights, 3);
    stage.read(lights.grid);
    stage.bind_buffer(lights.grid, 4);
    stage.bind_texture(lights.shadow_maps, 5);
    stage.bind_textures(textures_, 6);
    stage.read(draw_buffer_);
    stage.bind_buffer(draw_buffer_, 7);
    stage.read(transform_buffer_);
    stage.bind_buffer(transform_buffer_, 8);
    stage.read(shift_buffer_);
    stage.bind_buffer(shift_buffer_, 9);
}

void level_geometry::set_up_culling(compute_stage& stage) const
{
    // Mirrored by shaders/culling.glsl
    const std::array buffers{&face_buffer_, &draw_buffer_, &transform_buffer_, &indices_};
    for (const auto [i, buffer] : std::views::enumerate(buffers)) {
        stage.read(*buffer);
        stage.bind_buffer(*buffer, static_cast<std::uint32_t>(i + 1));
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
        throw std::logic_error{
            std::format("{} transforms for {} models", model_transforms.size(), mesh_.model_count)};
    }
    model_transforms_ = model_transforms;
    texture_shifts_.assign_range(mesh_.textures |
                                 std::views::transform([time](const level_mesh::texture& tex) {
                                     return shift_at(tex.motion, time);
                                 }));
    transform_buffer_.schedule_upload(model_transforms_);
    shift_buffer_.schedule_upload(std::span<const texture_shift>{texture_shifts_});
}

void level_geometry::draw_mirror(const vk::raii::CommandBuffer& cmd_buf, std::uint32_t mirror) const
{
    for (const auto [i, batch] : std::views::enumerate(mesh_.translucent)) {
        if (batch.mirror == mirror) {
            cmd_buf.drawIndexed(batch.index_count, 1, batch.first_index, 0,
                                static_cast<std::uint32_t>(mesh_.opaque.size() + i));
        }
    }
}

} // namespace gdemo
