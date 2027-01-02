// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <spdlog/spdlog.h>

export module gdemo:shadow_maps;

import :device;
import :level_geometry;
import :level_mesh;
import :level_shaders;
import :render_graph;
import :scene_view;
import :shader;

import glm;

namespace gdemo
{

/// @brief A light, as far as its shadows are concerned.
struct shadow_caster {
    glm::vec3 position{};
    float reach = 0.0f;      // At most
    std::uint32_t model = 0; // Index of the bsp::model that carries it, and never shades it

    // A sphere that it never leaves, along with everything that it lights up
    glm::vec3 center{};
    float radius = 0.0f;
};

/// @brief Where the shadow map of a light is in the image.
/// @details The light is in the middle of a cube. Its sides are in two rows of three squares.
struct shadow_tile {
    glm::uvec2 origin{};    // In texels
    std::uint32_t size = 0; // Of one side
};

/// @brief Push constants of shaders/shadow.vert.
struct shadow_constants {
    glm::mat4 transform; // From the space of a model to the image
};

/// @brief Draws how far the light of every lamp gets.
/// @details All the maps are in one image, and stay there. Only the sides that a moving model has
/// changed are drawn again, and only once their light matters for the picture.
class shadow_maps
{
public:
    /// @param geometry Must outlive the shadow maps
    shadow_maps(const device& dev, render_graph& graph, const level_geometry& geometry,
                std::vector<shadow_caster> lights);

    // Stages refer to it
    shadow_maps(shadow_maps&&) = delete;
    shadow_maps& operator=(shadow_maps&&) = delete;

    /// @brief Adds the stage that draws what has changed.
    /// @return The image with all the maps. Shaders see a sampler2DShadow.
    [[nodiscard]] image_version add_stage(render_graph& graph);

    /// @return One for each light
    [[nodiscard]] std::span<const shadow_tile> tiles() const noexcept { return tiles_; }

    /// @brief Finds out what to draw in this frame. Comes after level_geometry::update().
    /// @param views The cameras of this frame; without any, nothing is drawn
    void update(std::span<const frame_uniforms* const> views);

    // Mirrored by shaders/lights.glsl

    /// @brief How many texels around each side show what belongs to its neighbors, which the
    /// shaders need to filter across the edges.
    static constexpr float border = 3.0f;
    /// @brief How much farther light gets than the distance from which it casts shadows.
    static constexpr float reach_per_near_plane = 64.0f;

private:
    static constexpr std::size_t side_count = 6;

    struct index_range {
        std::uint32_t first = 0;
        std::uint32_t count = 0;
    };

    /// @brief What can cast a shadow and move.
    struct occluder {
        std::uint32_t model = 0;
        index_range indices;
        glm::vec3 center{}; // While at rest
        float radius = 0.0f;
        glm::mat4 transform{1.0f}; // In the last frame
    };

    struct side_draw {
        std::uint32_t light;
        std::uint32_t side;
    };

    void place_tiles(const device& dev);
    void collect_indices();

    [[nodiscard]] glm::vec3 position(std::size_t light) const;
    void draw(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf);

    shader shadow_vert_;
    const level_geometry& geometry_;
    node_handle<image_resource> image_;
    node_handle<buffer_resource> vertex_buffer_;
    node_handle<buffer_resource> index_buffer_;

    std::vector<shadow_caster> lights_;
    std::vector<shadow_tile> tiles_;
    vk::Extent2D extent_;

    std::vector<glm::vec3> positions_;   // Of the vertices of the mesh
    std::vector<std::uint32_t> indices_; // Of the world, and of the models

    std::vector<std::array<index_range, side_count>> world_; // What each light can see of it
    std::vector<occluder> occluders_;

    std::vector<std::uint8_t> outdated_; // A bit for each side of a light
    std::vector<side_draw> draws_;       // In this frame
};

/// @brief The axes of a side of the cube around a light.
struct cube_side {
    glm::vec3 right;
    glm::vec3 down;
    glm::vec3 forward;

    /// @return Whether the pyramid that this side covers may touch a sphere
    [[nodiscard]] bool may_touch(glm::vec3 center, float radius) const noexcept
    {
        // The pyramid is a little wider than 90 degrees, because of the border
        static constexpr float slope = 1.2f;
        const float depth = slope * glm::dot(center, forward);
        const float slack = radius * std::sqrt(1.0f + slope * slope);
        return std::abs(glm::dot(center, right)) <= depth + slack &&
               std::abs(glm::dot(center, down)) <= depth + slack;
    }
};

// Mirrored by shaders/lights.glsl. All of them are right-handed.
static constexpr std::array<cube_side, 6> cube_sides{{
    {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}},
    {{0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
    {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
    {{0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}},
    {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, -1.0f, 0.0f}},
    {{0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}},
}};

/// @return The top left corner of one side, in texels
[[nodiscard]] static glm::uvec2 side_origin(const shadow_tile& tile, std::uint32_t side) noexcept
{
    return tile.origin + tile.size * glm::uvec2{side % 3, side / 3};
}

shadow_maps::shadow_maps(const device& dev, render_graph& graph, const level_geometry& geometry,
                         std::vector<shadow_caster> lights)
    : shadow_vert_(dev, vk::ShaderStageFlagBits::eVertex, "shadow.vert", shaders::shadow_vert())
    , geometry_(geometry)
    , image_(graph.add<image_resource>("shadow maps",
                                       vk::ImageUsageFlagBits::eDepthStencilAttachment |
                                           vk::ImageUsageFlagBits::eSampled))
    , vertex_buffer_(graph.add<buffer_resource>("shadow vertices",
                                                vk::BufferUsageFlagBits::eVertexBuffer))
    , index_buffer_(graph.add<buffer_resource>("shadow indices",
                                               vk::BufferUsageFlagBits::eIndexBuffer))
    , lights_(std::move(lights))
    , positions_(std::from_range,
                 geometry.mesh().vertices | std::views::transform(&level_mesh::vertex::pos))
    , outdated_(lights_.size(), (1u << side_count) - 1)
{
    place_tiles(dev);
    image_->format(vk::Format::eD16Unorm);
    image_->compare(vk::CompareOp::eLessOrEqual);
    image_->persist(extent_);

    collect_indices();
    vertex_buffer_->add_vertex_attribute(vk::Format::eR32G32B32Sfloat, 0);
    vertex_buffer_->schedule_upload(std::span<const glm::vec3>{positions_});
    index_buffer_->schedule_upload(std::span<const std::uint32_t>{indices_});
    spdlog::debug("Shadows: {} lights in {}x{} texels, {} triangles", lights_.size(),
                  extent_.width, extent_.height, indices_.size() / 3);
}

void shadow_maps::place_tiles(const device& dev)
{
    // At half of its reach, a light has texels of this size at most. In the lightmaps, they have
    // a size of 16.
    static constexpr float texel_size = 3.0f;
    static constexpr std::uint32_t min_size = 64;
    static constexpr std::uint32_t max_size = 512;
    static constexpr std::uint32_t preferred_width = 8192;

    const std::uint32_t limit =
        dev.physical_device().getProperties().limits.maxImageDimension2D;
    const std::uint32_t width = std::min(limit, preferred_width);

    tiles_.resize(lights_.size());
    for (auto&& [tile, l] : std::views::zip(tiles_, lights_)) {
        const auto texels = static_cast<std::uint32_t>(std::ceil(l.reach / texel_size));
        tile.size = std::bit_ceil(std::clamp(texels, min_size, max_size));
    }

    // Shelves of decreasing height
    auto order = std::views::iota(std::size_t{0}, tiles_.size()) | std::ranges::to<std::vector>();
    std::ranges::stable_sort(order, std::greater{}, [&](std::size_t i) { return tiles_[i].size; });
    while (true) {
        glm::uvec2 next{0};
        std::uint32_t shelf = 0;
        for (const std::size_t i : order) {
            shadow_tile& tile = tiles_[i];
            if (next.x + 3 * tile.size > width) {
                next = {0, next.y + std::exchange(shelf, 0)};
            }
            tile.origin = next;
            next.x += 3 * tile.size;
            shelf = std::max(shelf, 2 * tile.size);
        }
        extent_ = vk::Extent2D{width, std::max(next.y + shelf, 1u)};
        if (extent_.height <= limit) {
            return;
        }
        for (shadow_tile& tile : tiles_) {
            tile.size = std::max(tile.size / 2, 1u);
        }
    }
}

void shadow_maps::collect_indices()
{
    const level_mesh& mesh = geometry_.mesh();
    const auto corner = [this](std::uint32_t index) { return positions_[index]; };

    std::span<const std::uint32_t> world;
    for (const level_mesh::occluder& o : mesh.occluders) {
        const auto triangles =
            std::span{mesh.occluder_indices}.subspan(o.first_index, o.index_count);
        if (o.model == 0) {
            world = triangles;
            continue;
        }
        occluders_.push_back({.model = o.model,
                              .indices = {static_cast<std::uint32_t>(indices_.size()),
                                          static_cast<std::uint32_t>(triangles.size())}});
        indices_.append_range(triangles);
    }
    for (occluder& o : occluders_) {
        const auto corners = std::span{indices_}.subspan(o.indices.first, o.indices.count) |
                             std::views::transform(corner);
        glm::vec3 min = corners.front();
        glm::vec3 max = min;
        for (const glm::vec3 p : corners) {
            min = glm::min(min, p);
            max = glm::max(max, p);
        }
        o.center = 0.5f * (min + max);
        o.radius = 0.5f * glm::distance(min, max);
    }

    struct triangle {
        std::array<std::uint32_t, 3> indices;
        glm::vec4 plane;
        glm::vec3 min;
        glm::vec3 max;
    };
    std::vector<triangle> triangles;
    for (const auto t : world | std::views::chunk(3)) {
        const std::array corners{corner(t[0]), corner(t[1]), corner(t[2])};
        // Seen from the front, they turn clockwise
        const glm::vec3 normal = glm::cross(corners[2] - corners[0], corners[1] - corners[0]);
        const float length = glm::length(normal);
        if (length == 0.0f) {
            continue;
        }
        triangles.push_back({
            .indices = {t[0], t[1], t[2]},
            .plane = glm::vec4{normal, -glm::dot(normal, corners[0])} / length,
            .min = glm::min(glm::min(corners[0], corners[1]), corners[2]),
            .max = glm::max(glm::max(corners[0], corners[1]), corners[2]),
        });
    }

    world_.resize(lights_.size());
    std::array<std::vector<std::uint32_t>, side_count> sides;
    for (auto&& [l, ranges] : std::views::zip(lights_, world_)) {
        const bool moves = l.model != 0;
        for (std::vector<std::uint32_t>& side : sides) {
            side.clear();
        }
        for (const triangle& t : triangles) {
            const glm::vec3 closest = glm::clamp(l.center, t.min, t.max);
            if (glm::distance(closest, l.center) >= l.radius) {
                continue;
            }
            if (moves) {
                // The sides show something else all the time, so they share everything
                sides.front().append_range(t.indices);
                continue;
            }
            const float distance = glm::dot(t.plane, glm::vec4{l.position, 1.0f});
            if (distance <= 0.0f || distance >= l.reach) {
                continue;
            }
            const glm::vec3 center = 0.5f * (t.min + t.max) - l.position;
            const float radius = 0.5f * glm::distance(t.min, t.max);
            for (auto&& [side, out] : std::views::zip(cube_sides, sides)) {
                if (side.may_touch(center, radius)) {
                    out.append_range(t.indices);
                }
            }
        }
        for (auto&& [range, side] : std::views::zip(ranges, sides)) {
            range = {static_cast<std::uint32_t>(indices_.size()),
                     static_cast<std::uint32_t>(side.size())};
            indices_.append_range(side);
        }
        if (moves) {
            ranges.fill(ranges.front());
        }
    }
    if (indices_.empty()) {
        indices_.assign(3, 0); // Buffers can't be empty
    }
}

image_version shadow_maps::add_stage(render_graph& graph)
{
    auto stage = graph.add<graphics_stage>("shadows");
    // Lamps often hang so close to something that the near plane would let the light through it
    stage->set_options(graphics_stage::options::depth_test | graphics_stage::options::depth_write |
                       graphics_stage::options::depth_clamp);
    stage->read(vertex_buffer_);
    stage->bind_buffer(vertex_buffer_, 0);
    stage->read(index_buffer_);
    stage->add_shader(shadow_vert_);
    stage->add_push_constant_range(
        {vk::ShaderStageFlagBits::eVertex, 0, sizeof(shadow_constants)});
    stage->set_condition([this] { return !draws_.empty(); });
    stage->set_on_record(std::bind_front(&shadow_maps::draw, this));
    return stage->write(image_, load_op::load);
}

glm::vec3 shadow_maps::position(std::size_t light) const
{
    const shadow_caster& l = lights_[light];
    return glm::vec3{geometry_.model_transform(l.model) * glm::vec4{l.position, 1.0f}};
}

/// @return Whether any of a sphere is in front of all the sides of the view frustum
[[nodiscard]] static bool is_in_view(const frame_uniforms& view, glm::vec3 center,
                                     float radius) noexcept
{
    const glm::mat4 rows = glm::transpose(view.view_proj);
    return std::ranges::all_of(
        std::array{rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1],
                   view.clip_plane},
        [&](const glm::vec4& plane) {
            return glm::dot(plane, glm::vec4{center, 1.0f}) >=
                   -radius * glm::length(glm::vec3{plane});
        });
}

void shadow_maps::update(std::span<const frame_uniforms* const> views)
{
    // What has moved leaves one shadow, and casts another one
    for (occluder& o : occluders_) {
        const glm::mat4& transform = geometry_.model_transform(o.model);
        if (transform == o.transform) {
            continue;
        }
        const glm::mat4 before = std::exchange(o.transform, transform);
        for (std::size_t i = 0; i != lights_.size(); ++i) {
            if (lights_[i].model == o.model) {
                outdated_[i] = (1u << side_count) - 1;
                continue;
            }
            const glm::vec3 light = position(i);
            for (const glm::mat4& m : {before, transform}) {
                const glm::vec3 center = glm::vec3{m * glm::vec4{o.center, 1.0f}} - light;
                if (glm::length(center) >= lights_[i].reach + o.radius) {
                    continue;
                }
                for (const auto [side, axes] : std::views::enumerate(cube_sides)) {
                    if (axes.may_touch(center, o.radius)) {
                        outdated_[i] |= 1u << side;
                    }
                }
            }
        }
    }

    draws_.clear();
    for (std::uint32_t i = 0; i != lights_.size(); ++i) {
        if (outdated_[i] == 0 || std::ranges::none_of(views, [&](const frame_uniforms* view) {
                return is_in_view(*view, position(i), lights_[i].reach);
            })) {
            continue;
        }
        for (std::uint32_t side = 0; side != side_count; ++side) {
            if ((outdated_[i] >> side & 1) != 0) {
                draws_.push_back({i, side});
            }
        }
    }
}

/// @return The matrix that takes a point of the world to where a side of a light has it
[[nodiscard]] static glm::mat4 side_transform(const shadow_tile& tile, std::uint32_t side,
                                              vk::Extent2D extent, glm::vec3 position,
                                              float reach) noexcept
{
    const float far = reach;
    const float near = reach / shadow_maps::reach_per_near_plane;
    const auto size = static_cast<float>(tile.size);
    const glm::vec2 half_image =
        0.5f * glm::vec2{static_cast<float>(extent.width), static_cast<float>(extent.height)};

    // The border is what makes it wider than 90 degrees
    const glm::vec2 scale = glm::vec2{0.5f * size - shadow_maps::border} / half_image;
    const glm::vec2 center =
        (glm::vec2{side_origin(tile, side)} + 0.5f * size) / half_image - 1.0f;

    const auto& [right, down, forward] = cube_sides[side];
    const glm::mat4 rows{
        glm::vec4{scale.x * right + center.x * forward, 0.0f},
        glm::vec4{scale.y * down + center.y * forward, 0.0f},
        glm::vec4{far / (far - near) * forward, -far * near / (far - near)},
        glm::vec4{forward, 0.0f},
    };
    return glm::transpose(rows) * glm::translate(glm::mat4{1.0f}, -position);
}

void shadow_maps::draw(const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf)
{
    const auto area = [this](const side_draw& d) {
        const shadow_tile& tile = tiles_[d.light];
        const glm::ivec2 origin{side_origin(tile, d.side)};
        return vk::Rect2D{{origin.x, origin.y}, {tile.size, tile.size}};
    };

    const auto cleared = draws_ | std::views::transform([&](const side_draw& d) {
                             return vk::ClearRect{area(d), 0, 1};
                         }) |
                         std::ranges::to<std::vector>();
    cmd_buf.clearAttachments(vk::ClearAttachment{vk::ImageAspectFlagBits::eDepth, 0,
                                                 vk::ClearDepthStencilValue{1.0f, 0}},
                             cleared);

    const auto draw_range = [&](const glm::mat4& transform, const index_range& range) {
        cmd_buf.pushConstants<shadow_constants>(*pass.layout, vk::ShaderStageFlagBits::eVertex, 0,
                                                shadow_constants{transform});
        cmd_buf.drawIndexed(range.count, 1, range.first, 0, 0);
    };
    for (const side_draw& d : draws_) {
        const shadow_caster& l = lights_[d.light];
        const glm::vec3 light = position(d.light);
        const glm::mat4 to_side =
            side_transform(tiles_[d.light], d.side, extent_, light, l.reach);
        cmd_buf.setScissor(0, area(d));
        if (const index_range& range = world_[d.light][d.side]; range.count != 0) {
            draw_range(to_side, range);
        }
        for (const occluder& o : occluders_) {
            const glm::vec3 center = glm::vec3{o.transform * glm::vec4{o.center, 1.0f}} - light;
            if (o.model != l.model && glm::length(center) < l.reach + o.radius &&
                cube_sides[d.side].may_touch(center, o.radius)) {
                draw_range(to_side * o.transform, o.indices);
            }
        }
        outdated_[d.light] &= ~(1u << d.side);
    }
}

} // namespace gdemo
