// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:mirrors;

import :device;
import :level_geometry;
import :level_mesh;
import :level_shaders;
import :level_view;
import :render_graph;
import :scene_view;
import :shader;

import glm;

namespace gdemo
{

/// @brief Reflects the level in the nearest mirror that is in view.
/// @details There is only one image for reflections. Other mirrors just show their texture.
class mirrors
{
public:
    /// @param geometry Must outlive the mirrors
    mirrors(const device& dev, render_graph& graph, const level_geometry& geometry);

    // Stages refer to it
    mirrors(mirrors&&) = delete;
    mirrors& operator=(mirrors&&) = delete;

    /// @brief Adds the stages that draw the level as the mirror shows it.
    /// @param depth Only used in passing
    [[nodiscard]] scene_images add_reflection(render_graph& graph, const surface_lights& lights,
                                              const image_version& depth);

    /// @brief The camera of add_reflection(), for the effects that show in the mirror.
    [[nodiscard]] scene_view reflected_view() const { return {"reflection", uniform_buffer_}; }

    /// @brief Adds the stage that draws the mirror itself. It clears the images.
    /// @param reflection The color from add_reflection(), with all the effects
    /// @param uniforms Of the camera that sees the mirror
    [[nodiscard]] scene_images add_surface(render_graph& graph, const image_version& reflection,
                                           const buffer_resource& uniforms,
                                           const surface_lights& lights,
                                           const scene_images& target);

    /// @brief Finds the mirror to reflect in this frame. Comes after level_geometry::update().
    /// @param viewer The camera that sees the mirror
    /// @param extent The size of the picture
    /// @param culling Whether to leave out what the mirror doesn't show
    void update(const frame_uniforms& viewer, vk::Extent2D extent, bool culling);

    /// @brief The mirror that reflects in this frame.
    [[nodiscard]] std::optional<std::uint32_t> visible() const noexcept { return visible_; }

    /// @brief Of the mirrored camera, if there is one in this frame.
    [[nodiscard]] const frame_uniforms& uniforms() const noexcept { return uniforms_; }

private:
    [[nodiscard]] std::optional<std::uint32_t> find_visible(const frame_uniforms& viewer) const;

    /// @return A rectangle in pixels around all the faces of a mirror
    [[nodiscard]] vk::Rect2D screen_bounds(std::uint32_t mirror, const glm::mat4& view_proj,
                                           vk::Extent2D extent) const;

    shader mirror_frag_;
    const level_geometry& geometry_;
    buffer_resource& uniform_buffer_;
    frame_uniforms uniforms_{}; // Of the mirrored camera
    level_view reflected_level_;
    std::optional<std::uint32_t> visible_;
};

mirrors::mirrors(const device& dev, render_graph& graph, const level_geometry& geometry)
    : mirror_frag_(dev, vk::ShaderStageFlagBits::eFragment, "mirror.frag", shaders::mirror_frag())
    , geometry_(geometry)
    , uniform_buffer_(graph.add<buffer_resource>("reflection uniforms",
                                                 vk::BufferUsageFlagBits::eUniformBuffer))
    , reflected_level_("reflection", graph, geometry)
{
    // Tells the graph the size; update() fills them in
    uniform_buffer_.schedule_upload(std::span<const frame_uniforms>{&uniforms_, 1});
}

scene_images mirrors::add_reflection(render_graph& graph, const surface_lights& lights,
                                     const image_version& depth)
{
    auto& image = graph.add<image_resource>("reflection", vk::ImageUsageFlagBits::eColorAttachment |
                                                              vk::ImageUsageFlagBits::eSampled);
    image.format(hdr_format);

    return reflected_level_.add_stages(graph, reflected_view(), lights,
                                       {.color = image, .depth = depth}, load_op::clear,
                                       vk::FrontFace::eCounterClockwise);
}

scene_images mirrors::add_surface(render_graph& graph, const image_version& reflection,
                                  const buffer_resource& uniforms, const surface_lights& lights,
                                  const scene_images& target)
{
    auto& stage = graph.add<graphics_stage>("mirror");
    geometry_.set_up(stage, uniforms, lights, mirror_frag_);
    // The frames that don't show the reflection don't draw it either, nor any of the effects in it
    stage.bind_texture(reflection, 2, [this] { return visible_.has_value(); });
    stage.set_on_record([this](const graphics_pass&, const vk::raii::CommandBuffer& cmd_buf) {
        if (visible_) {
            geometry_.draw_mirror(cmd_buf, *visible_);
        }
    });
    return {.color = stage.write(target.color, load_op::clear),
            .depth = stage.write(target.depth, load_op::clear)};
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

void mirrors::update(const frame_uniforms& viewer, vk::Extent2D extent, bool culling)
{
    visible_ = find_visible(viewer);
    if (!visible_) {
        return;
    }
    const level_mesh::mirror& mirror = geometry_.mesh().mirrors[*visible_];
    const glm::vec4 plane = transform_plane(geometry_.model_transform(mirror.model), mirror.plane);
    const glm::mat4 reflect = reflection(plane);
    uniforms_ = viewer;
    uniforms_.view_proj = viewer.view_proj * reflect;
    uniforms_.eye = reflect * viewer.eye;
    uniforms_.clip_plane = plane;
    uniform_buffer_.schedule_upload(std::span<const frame_uniforms>{&uniforms_, 1});
    // Nothing but the mirror itself shows the reflection
    reflected_level_.update(uniforms_.eye,
                            {.extent = extent,
                             .area = screen_bounds(*visible_, viewer.view_proj, extent),
                             .skipped_mirror = visible_,
                             .culling = culling});
}

std::optional<std::uint32_t> mirrors::find_visible(const frame_uniforms& viewer) const
{
    const level_mesh& mesh = geometry_.mesh();
    const glm::vec3 eye{viewer.eye};

    std::optional<std::uint32_t> nearest;
    float min_distance = std::numeric_limits<float>::max();
    for (const level_mesh::batch& batch : mesh.translucent) {
        if (!batch.mirror) {
            continue;
        }
        const glm::mat4& transform = geometry_.model_transform(batch.model);
        const glm::vec4 plane = transform_plane(transform, mesh.mirrors[*batch.mirror].plane);
        const float distance =
            glm::distance(glm::vec3{transform * glm::vec4{batch.center, 1.0f}}, eye);
        if (distance >= min_distance || glm::dot(plane, viewer.eye) <= 0.0f) {
            continue;
        }

        // It is out of view if all of it is beyond one side of the view frustum
        const glm::mat4 to_clip = viewer.view_proj * transform;
        unsigned int beyond = ~0u;
        for (const std::uint32_t i :
             std::span{mesh.indices}.subspan(batch.first_index, batch.index_count)) {
            const glm::vec4 p = to_clip * glm::vec4{mesh.vertices[i].pos, 1.0f};
            beyond &= (p.x < -p.w) << 0 | (p.x > p.w) << 1 | (p.y < -p.w) << 2 | (p.y > p.w) << 3 |
                      (p.z < 0.0f) << 4;
        }
        if (beyond == 0) {
            nearest = batch.mirror;
            min_distance = distance;
        }
    }
    return nearest;
}

vk::Rect2D mirrors::screen_bounds(std::uint32_t mirror, const glm::mat4& view_proj,
                                  vk::Extent2D extent) const
{
    const level_mesh& mesh = geometry_.mesh();
    const auto [width, height] = extent;
    const glm::vec2 size{static_cast<float>(width), static_cast<float>(height)};

    glm::vec2 min = size;
    glm::vec2 max{0.0f};
    for (const level_mesh::batch& batch : mesh.translucent) {
        if (batch.mirror != mirror) {
            continue;
        }
        const glm::mat4 to_clip = view_proj * geometry_.model_transform(batch.model);
        for (const std::uint32_t i :
             std::span{mesh.indices}.subspan(batch.first_index, batch.index_count)) {
            const glm::vec4 p = to_clip * glm::vec4{mesh.vertices[i].pos, 1.0f};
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
    const glm::uvec2 bounds{last - first};
    return {{first.x, first.y}, {bounds.x, bounds.y}};
}

} // namespace gdemo
