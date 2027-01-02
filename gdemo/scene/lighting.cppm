// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <cstddef> // For offsetof

#include <spdlog/spdlog.h>

export module gdemo:lighting;

import :device;
import :level_geometry;
import :level_lights;
import :render_graph;
import :scene_view;
import :shadow_maps;

import glm;

namespace gdemo
{

/// @brief A light for the shaders. Mirrors shaders/lights.glsl, in std430.
struct gpu_light {
    static constexpr std::uint32_t no_style = ~0u;

    glm::vec3 position{};
    float reach = 0.0f;
    glm::vec3 color{};
    std::uint32_t style = no_style;
    glm::vec3 direction{};
    float cos_cone = -1.0f;
    glm::vec2 shadow_origin{}; // In texels
    float shadow_size = 0.0f;
    float shadow_reach = 0.0f;
};
static_assert(sizeof(gpu_light) == 64 && offsetof(gpu_light, shadow_origin) == 48);

/// @brief The start of the buffer that tells which lights matter where. Mirrors
/// shaders/lights.glsl, in std430.
struct grid_header {
    glm::vec3 origin;
    float cell_size;
    glm::uvec3 size;
};
static_assert(sizeof(grid_header) == 28);

/// @brief Lights the surfaces of a level, each pixel on its own, with shadows.
/// @details The lights of a level hardly move. So there is no need to sort them into the view
/// frustum in every frame: a grid in the space of the level has to be built only once, and works
/// for every camera.
class lighting
{
public:
    /// @param geometry Must outlive the lighting
    lighting(const device& dev, render_graph& graph, const level_geometry& geometry,
             level_lights lights);

    // Stages refer to it
    lighting(lighting&&) = delete;
    lighting& operator=(lighting&&) = delete;

    /// @brief Adds the stage that draws the shadow maps.
    /// @return What a stage needs to light surfaces
    [[nodiscard]] surface_lights add_stages(render_graph& graph)
    {
        return {.lights = light_buffer_,
                .grid = grid_buffer_,
                .shadow_maps = shadow_maps_.add_stage(graph)};
    }

    /// @brief Moves on to the next frame. Comes after level_geometry::update().
    /// @param bolts Whether those give off light
    /// @param views The cameras of this frame
    void update(std::chrono::duration<float> time, light_mode mode, bool bolts,
                std::span<const frame_uniforms* const> views);

private:
    /// @return The contents of the buffer
    [[nodiscard]] std::vector<std::uint32_t> build_grid() const;

    const level_geometry& geometry_;
    level_lights lights_;
    shadow_maps shadow_maps_;
    std::vector<gpu_light> gpu_lights_; // First the static ones
    std::vector<std::uint32_t> grid_;
    node_handle<buffer_resource> light_buffer_;
    node_handle<buffer_resource> grid_buffer_;
};

[[nodiscard]] static std::vector<shadow_caster> shadow_casters(const level_lights& lights)
{
    std::vector<shadow_caster> res;
    for (const light& l : lights.baked) {
        res.push_back({.position = l.position,
                       .reach = l.reach,
                       .center = l.position,
                       .radius = l.reach});
    }
    for (const dynamic_light& l : lights.dynamic) {
        res.push_back({.position = l.position,
                       .reach = l.max_reach,
                       .model = l.model,
                       .center = l.center,
                       .radius = l.radius});
    }
    return res;
}

lighting::lighting(const device& dev, render_graph& graph, const level_geometry& geometry,
                   level_lights lights)
    : geometry_(geometry)
    , lights_(std::move(lights))
    , shadow_maps_(dev, graph, geometry, shadow_casters(lights_))
    , grid_(build_grid())
    , light_buffer_(graph.add<buffer_resource>("lights", vk::BufferUsageFlagBits::eStorageBuffer))
    , grid_buffer_(
          graph.add<buffer_resource>("light grid", vk::BufferUsageFlagBits::eStorageBuffer))
{
    for (const light& l : lights_.baked) {
        gpu_lights_.push_back({.position = l.position,
                               .reach = l.reach,
                               .color = l.color,
                               .style = l.style,
                               .direction = l.direction,
                               .cos_cone = l.cos_cone,
                               .shadow_reach = l.reach});
    }
    for (const dynamic_light& l : lights_.dynamic) {
        gpu_lights_.push_back({.shadow_reach = l.max_reach}); // update() does the rest
    }
    for (auto&& [l, tile] : std::views::zip(gpu_lights_, shadow_maps_.tiles())) {
        l.shadow_origin = glm::vec2{tile.origin};
        l.shadow_size = static_cast<float>(tile.size);
    }
    if (gpu_lights_.empty()) {
        gpu_lights_.emplace_back(); // Buffers can't be empty. No cell refers to it.
    }
    light_buffer_->schedule_upload(std::span<const gpu_light>{gpu_lights_});
    grid_buffer_->schedule_upload(std::span<const std::uint32_t>{grid_});
}

std::vector<std::uint32_t> lighting::build_grid() const
{
    static constexpr float min_cell_size = 128.0f;
    static constexpr std::size_t max_cells = 1 << 20;
    static constexpr std::size_t max_list = 255;

    struct sphere {
        glm::vec3 center;
        float radius;
    };
    std::vector<sphere> spheres;
    for (const light& l : lights_.baked) {
        spheres.push_back({l.position, l.reach});
    }
    for (const dynamic_light& l : lights_.dynamic) {
        spheres.push_back({l.center, l.radius});
    }

    grid_header header{.origin = {}, .cell_size = min_cell_size, .size = glm::uvec3{1}};
    if (!spheres.empty()) {
        glm::vec3 min = spheres.front().center;
        glm::vec3 max = min;
        for (const sphere& s : spheres) {
            min = glm::min(min, s.center - s.radius);
            max = glm::max(max, s.center + s.radius);
        }
        header.origin = min;
        const auto cells = [&] {
            return std::size_t{header.size.x} * header.size.y * header.size.z;
        };
        while (true) {
            // The float is there first, because anything can be in a file
            const glm::vec3 size = glm::ceil((max - min) / header.cell_size);
            if (std::max({size.x, size.y, size.z}) < 1024.0f) {
                header.size = glm::max(glm::uvec3{size}, 1u);
                if (cells() <= max_cells) {
                    break;
                }
            }
            header.cell_size *= 2.0f;
        }
    }

    std::vector<std::vector<std::uint32_t>> lists(std::size_t{header.size.x} * header.size.y *
                                                  header.size.z);
    for (const auto [i, s] : std::views::enumerate(spheres)) {
        const auto cell_of = [&](glm::vec3 p) {
            return glm::min(glm::uvec3{glm::max((p - header.origin) / header.cell_size, 0.0f)},
                            header.size - 1u);
        };
        const glm::uvec3 first = cell_of(s.center - s.radius);
        const glm::uvec3 last = cell_of(s.center + s.radius);
        for (std::uint32_t z = first.z; z <= last.z; ++z) {
            for (std::uint32_t y = first.y; y <= last.y; ++y) {
                for (std::uint32_t x = first.x; x <= last.x; ++x) {
                    const glm::vec3 min =
                        header.origin + header.cell_size * glm::vec3{glm::uvec3{x, y, z}};
                    const glm::vec3 closest = glm::clamp(s.center, min, min + header.cell_size);
                    auto& list = lists[(z * header.size.y + y) * header.size.x + x];
                    if (glm::distance(closest, s.center) < s.radius && list.size() < max_list) {
                        list.push_back(static_cast<std::uint32_t>(i));
                    }
                }
            }
        }
    }

    std::vector<std::uint32_t> words(sizeof(header) / sizeof(std::uint32_t) + lists.size());
    std::memcpy(words.data(), &header, sizeof(header));
    std::size_t longest = 0;
    for (const auto [cell, list] : std::views::enumerate(lists)) {
        // Relative to what follows the header
        const std::size_t first = words.size() - sizeof(header) / sizeof(std::uint32_t);
        if (first >= 1u << 24) {
            throw std::runtime_error{"The level has too many lights"};
        }
        words[sizeof(header) / sizeof(std::uint32_t) + cell] =
            static_cast<std::uint32_t>(first | list.size() << 24);
        words.append_range(list);
        longest = std::max(longest, list.size());
    }
    spdlog::debug("Light grid: {}x{}x{} cells of {}, {} lights in one at most", header.size.x,
                  header.size.y, header.size.z, header.cell_size, longest);
    return words;
}

void lighting::update(std::chrono::duration<float> time, light_mode mode, bool bolts,
                      std::span<const frame_uniforms* const> views)
{
    shadow_maps_.update(mode == light_mode::shadowed ? views
                                                     : std::span<const frame_uniforms* const>{});
    if (mode == light_mode::baked || lights_.dynamic.empty()) {
        return;
    }
    const auto dynamic = std::span{gpu_lights_}.subspan(lights_.baked.size());
    for (const auto [i, l] : std::views::enumerate(lights_.dynamic)) {
        const light now = l.at(time, static_cast<std::uint32_t>(i));
        dynamic[i].position = glm::vec3{geometry_.model_transform(l.model) *
                                        glm::vec4{now.position, 1.0f}};
        dynamic[i].reach = bolts || !l.bolt ? now.reach : 0.0f;
        dynamic[i].color = now.color;
    }
    light_buffer_->schedule_upload(std::span<const gpu_light>{gpu_lights_});
}

} // namespace gdemo
