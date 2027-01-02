// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <spdlog/spdlog.h>

export module gdemo:level_lights;

import std;
import glm;
import :bsp_file;
import :entity;
import :level_effects;
import :motion;

namespace gdemo
{

/// @brief Genesis3D numbers the patterns in which lights flicker or pulse.
export inline constexpr std::size_t light_style_count = 12;

/// @return The brightness of each style, 0 to 1
export [[nodiscard]] std::array<float, light_style_count> light_style_intensities(
    std::chrono::duration<float> time)
{
    // From 'a' (off) to 'z' (full), ten steps per second
    static constexpr std::array<std::string_view, light_style_count> patterns{
        "z",
        "mmnmmommommnonmmonqnmmo",
        "abcdefghijklmnopqrstuvwxyzyxwvutsrqponmlkjihgfedcba",
        "mmmmmaaaaammmmmaaaaaabcdefgabcdefg",
        "mamamamamama",
        "jklmnopqrstuvwxyzyxwvutsrqponmlkj",
        "nmonqnmomnmomomno",
        "mmmaaaabcdefgmmmmaaaammmaamm",
        "mmmaaammmaaammmabcdefaaaammmmabcdefmmmaaaa",
        "aaaaaaaazzzzzzzz",
        "mmamammmmammamamaaamammma",
        "abcdefghijklmnopqrrqponmlkjihgfedcba",
    };
    const auto step = static_cast<std::size_t>(time.count() * 10.0f);

    std::array<float, light_style_count> res;
    std::ranges::transform(patterns, res.begin(), [step](std::string_view pattern) {
        return static_cast<float>(pattern[step % pattern.size()] - 'a') / ('z' - 'a');
    });
    return res;
}

/// @brief Something that lights up the surfaces around it.
/// @details Its light falls off linearly, and is 1 at a distance of `reach - 255`. Like all the
/// lighting of a level, that is meant for math on sRGB values.
export struct light {
    glm::vec3 position{};
    float reach = 0.0f;
    glm::vec3 color{1.0f};
    std::uint32_t style = 0; // Index of a light style
    glm::vec3 direction{};   // Of a spotlight
    float cos_cone = -1.0f;  // Of the angle between the direction and the edge; -1 for all around

    /// @return How much of it a surface gets that nothing shades
    /// @param normal Of length 1
    [[nodiscard]] float falloff(glm::vec3 point, glm::vec3 normal) const noexcept
    {
        const glm::vec3 to_light = position - point;
        const float distance = glm::length(to_light);
        const float facing = glm::dot(to_light, normal);
        if (distance >= reach || facing <= 0.0f ||
            -glm::dot(to_light, direction) < cos_cone * distance) {
            return 0.0f;
        }
        return (reach - distance) / 255.0f * facing / distance;
    }
};

/// @brief A light that changes, or moves with a model.
export struct dynamic_light {
    glm::vec3 position{};    // While its model is at rest
    std::uint32_t model = 0; // Index of the bsp::model that carries it

    // It varies between the two
    float min_reach = 0.0f;
    float max_reach = 0.0f;
    glm::vec3 min_color{1.0f};
    glm::vec3 max_color{1.0f};

    // How much it has of the maximum, 0 to 1, at regular steps over a period. Without any, it
    // flickers at random.
    std::vector<float> pattern;
    float period = 1.0f; // In seconds
    bool is_smooth = true;

    // If it comes from one, it flickers along with it
    std::optional<level_effects::bolt> bolt;

    // A sphere that it never leaves, along with everything that it lights up
    glm::vec3 center{};
    float radius = 0.0f;

    /// @return What it is like at some point in time, while its model is at rest
    /// @param seed Different lights should flicker differently
    [[nodiscard]] light at(std::chrono::duration<float> time, std::uint32_t seed) const noexcept;
};

/// @brief The lights of a level.
export struct level_lights {
    std::vector<light> baked; // The level compiler has put their light into the lightmaps
    std::vector<dynamic_light> dynamic;
};

/// @return A random number from 0 to 1, which changes smoothly
[[nodiscard]] static float flicker(float time, std::uint32_t seed) noexcept
{
    const auto value = [seed](std::uint32_t step) {
        std::uint32_t h = step * 0x8da6b343u ^ seed * 0xd8163841u;
        h = (h ^ h >> 15) * 0x2c1b3c6du;
        h = (h ^ h >> 12) * 0x297a2d39u;
        return static_cast<float>((h ^ h >> 15) >> 8) / 16777215.0f;
    };
    const auto step = static_cast<std::uint32_t>(time);
    return std::lerp(value(step), value(step + 1), time - static_cast<float>(step));
}

light dynamic_light::at(std::chrono::duration<float> time, std::uint32_t seed) const noexcept
{
    float reach = 1.0f;
    float color = 1.0f;
    if (bolt) {
        reach = color = bolt->at(time).brightness;
    } else if (pattern.empty()) {
        static constexpr float steps_per_second = 10.0f;
        reach = flicker(time.count() * steps_per_second, 2 * seed);
        color = flicker(time.count() * steps_per_second, 2 * seed + 1);
    } else {
        const float position =
            std::fmod(time.count() / period, 1.0f) * static_cast<float>(pattern.size());
        const auto step = std::min(static_cast<std::size_t>(position), pattern.size() - 1);
        const float t = is_smooth ? position - static_cast<float>(step) : 0.0f;
        reach = color = std::lerp(pattern[step], pattern[(step + 1) % pattern.size()], t);
    }
    return {.position = position,
            .reach = std::lerp(min_reach, max_reach, reach),
            .color = glm::mix(min_color, max_color, color)};
}

/// @return Whether a point is inside of something that blocks light
/// @param model Index of the bsp::model that may be there, which is at rest
export [[nodiscard]] bool is_solid(const bsp::file& file, std::uint32_t model, glm::vec3 point)
{
    std::int32_t node = file.models[model].root_node[0];
    while (node >= 0) {
        const bsp::node& n = file.nodes[node];
        const bsp::plane& plane = file.planes[n.plane];
        node = n.children[glm::dot(plane.normal, point) < plane.dist];
    }
    return (file.leafs[-node - 1].contents & bsp::leaf::solid) != 0;
}

/// @return Whether there is nothing solid between two points of the world
export [[nodiscard]] bool is_visible(const bsp::file& file, glm::vec3 from, glm::vec3 to)
{
    const auto passes = [&file](auto& self, std::int32_t node, glm::vec3 a, glm::vec3 b) -> bool {
        while (node >= 0) {
            const bsp::node& n = file.nodes[node];
            const bsp::plane& plane = file.planes[n.plane];
            const float da = glm::dot(plane.normal, a) - plane.dist;
            const float db = glm::dot(plane.normal, b) - plane.dist;
            const bool side = da < 0.0f;
            if (side != (db < 0.0f)) {
                const glm::vec3 middle = glm::mix(a, b, da / (da - db));
                if (!self(self, n.children[side], a, middle)) {
                    return false;
                }
                a = middle;
                node = n.children[!side];
            } else {
                node = n.children[side];
            }
        }
        return (file.leafs[-node - 1].contents & bsp::leaf::solid) == 0;
    };
    return passes(passes, file.models.front().root_node[0], from, to);
}

/// @return The light that the level compiler has found at a point, apart from what came from
/// glowing surfaces, the sky, or other surfaces
/// @param style Only lights of this style count
export [[nodiscard]] glm::vec3 baked_light(const bsp::file& file, std::span<const light> lights,
                                           std::uint32_t style, glm::vec3 point, glm::vec3 normal)
{
    glm::vec3 sum{0.0f};
    for (const light& l : lights) {
        if (l.style != style) {
            continue;
        }
        const float share = l.falloff(point, normal);
        // Models didn't cast shadows
        if (share > 0.0f && is_visible(file, point, l.position)) {
            sum += share * l.color;
        }
    }
    return sum;
}

/// @return A property that can't be negative, or 0 if the entity doesn't have it
[[nodiscard]] static float parse_length(const bsp::entity& ent, std::string_view key)
{
    return std::max(bsp::numbers(ent, key).value_or(std::array{0.0f})[0], 0.0f);
}

/// @return A color from 0 to 1, in sRGB
[[nodiscard]] static glm::vec3 parse_light_color(const bsp::entity& ent, std::string_view key)
{
    return glm::clamp(bsp::vec3(ent, key).value_or(glm::vec3{255.0f}) / 255.0f, 0.0f, 1.0f);
}

/// @brief Reads a light that the level compiler knows.
[[nodiscard]] static std::optional<light> parse_baked(const bsp::file& file, const bsp::entity& ent)
{
    const auto origin = bsp::vec3(ent, "origin");
    const float reach = parse_length(ent, "light");
    // The level compiler ignored those inside of walls as well
    if (!origin || reach == 0.0f || is_solid(file, 0, *origin)) {
        return std::nullopt;
    }

    // Only the hue of the color counts
    const glm::vec3 color = parse_light_color(ent, "color");
    const float brightest = std::max({color.x, color.y, color.z});
    const float style = parse_length(ent, "style");
    light res{
        .position = *origin,
        .reach = reach,
        .color = brightest > 0.0f ? color / brightest : color,
        .style = style < static_cast<float>(light_style_count) ? static_cast<std::uint32_t>(style)
                                                               : 0,
    };
    if (bsp::value(ent, "classname") == "spotlight") {
        const glm::vec3 angles = glm::radians(bsp::vec3(ent, "angles").value_or(glm::vec3{}));
        res.direction = glm::angleAxis(angles.x, glm::vec3{1.0f, 0.0f, 0.0f}) *
                        glm::angleAxis(angles.y, glm::vec3{0.0f, 1.0f, 0.0f}) *
                        glm::angleAxis(angles.z, glm::vec3{0.0f, 0.0f, 1.0f}) *
                        glm::vec3{1.0f, 0.0f, 0.0f};
        res.cos_cone = std::cos(glm::radians(std::min(parse_length(ent, "arc"), 180.0f)));
    }
    return res;
}

/// @param letters From 'a', which is 0, to 'z', which is 1. Anything else isn't a pattern.
[[nodiscard]] static std::vector<float> parse_pattern(std::string_view letters)
{
    if (!std::ranges::all_of(letters, [](char c) { return c >= 'a' && c <= 'z'; })) {
        return {};
    }
    return letters | std::views::transform([](char c) {
               return static_cast<float>(c - 'a') / static_cast<float>('z' - 'a');
           }) |
           std::ranges::to<std::vector>();
}

/// @brief Reads a light of one of the two kinds that the game itself had to add.
[[nodiscard]] static std::optional<dynamic_light> parse_dynamic(const bsp::file& file,
                                                                const bsp::entity& ent)
{
    dynamic_light res{.min_reach = parse_length(ent, "MinRadius"),
                      .max_reach = parse_length(ent, "MaxRadius")};
    std::optional<glm::vec3> position;
    if (bsp::value(ent, "classname") == "DynamicLight") {
        position = bsp::vec3(ent, "origin");
        res.model = bsp::find_model(file, ent);
        res.min_color = res.max_color = parse_light_color(ent, "Color");
        res.pattern = parse_pattern(bsp::value(ent, "RadiusFunction"));
        res.period = parse_length(ent, "RadiusSpeed");
        res.is_smooth = parse_length(ent, "InterpolateValues") != 0.0f;
    } else {
        // Most of them belong to an actor, but start out where the level has them
        position = bsp::vec3(ent, "Position");
        res.min_color = parse_light_color(ent, "ColorMin");
        res.max_color = parse_light_color(ent, "ColorMax");
        res.pattern = parse_pattern(bsp::value(ent, "LString"));
        res.period = parse_length(ent, "LTime");
    }
    if (!position || res.max_reach == 0.0f) {
        return std::nullopt;
    }
    if (res.period == 0.0f) {
        res.pattern.clear();
    }
    res.min_reach = std::min(res.min_reach, res.max_reach);
    res.position = res.center = *position;
    res.radius = res.max_reach;
    return res;
}

/// @brief Makes the sphere around a light enclose the whole path of its model.
static void enclose_path(const bsp::file& file, dynamic_light& l)
{
    const auto it = std::ranges::find(file.motions, l.model, &bsp::motion::model);
    if (l.model == 0 || it == file.motions.end()) {
        return;
    }
    const glm::vec3 origin = file.models[l.model].origin;
    const double end = std::max(it->rotations.back().time, it->translations.back().time);

    static constexpr int samples = 256;
    glm::vec3 min{std::numeric_limits<float>::max()};
    glm::vec3 max{std::numeric_limits<float>::lowest()};
    for (int i = 0; i != samples; ++i) {
        const pose p = it->at(std::chrono::duration<double>{end * i / samples});
        const glm::vec3 position = origin + p.position + p.orientation * (l.position - origin);
        min = glm::min(min, position);
        max = glm::max(max, position);
    }
    // A little more makes up for what is between the samples
    l.center = 0.5f * (min + max);
    l.radius = l.max_reach + 0.5f * glm::distance(min, max) * 1.05f;
}

/// @brief Adds the light of a discharge. Long ones get several lights in a row.
static void add_bolt_lights(const bsp::file& file, const level_effects::bolt& bolt,
                            std::vector<dynamic_light>& lights)
{
    static constexpr float spacing = 260.0f;
    const float length = glm::distance(bolt.from, bolt.to);
    const int count = std::max(static_cast<int>(std::min(length / spacing, 8.0f) + 0.5f), 1);

    // A matter of taste
    const float reach = std::min(180.0f + 0.5f * length, 400.0f);
    const glm::vec3 color = glm::pow(bolt.color, glm::vec3{1.0f / 2.2f}); // To sRGB, more or less
    for (int i = 0; i != count; ++i) {
        const float place = (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
        const glm::vec3 position = glm::mix(bolt.from, bolt.to, place);
        if (is_solid(file, 0, position)) {
            continue;
        }
        lights.push_back({.position = position,
                          .max_reach = reach,
                          .min_color = glm::vec3{0.0f},
                          .max_color = color,
                          .bolt = bolt,
                          .center = position,
                          .radius = reach});
    }
}

export [[nodiscard]] level_lights build_level_lights(const bsp::file& file)
{
    level_lights lights;
    for (const bsp::entity& ent : file.entities) {
        const std::string_view type = bsp::value(ent, "classname");
        if (type == "light" || type == "spotlight") {
            if (const auto l = parse_baked(file, ent)) {
                lights.baked.push_back(*l);
            }
        } else if (type == "DynamicLight" || type == "EM_Light") {
            if (auto l = parse_dynamic(file, ent)) {
                enclose_path(file, *l);
                lights.dynamic.push_back(*std::move(l));
            }
        }
    }
    for (const level_effects::bolt& bolt : parse_bolts(file)) {
        if (!bolt.is_laser()) {
            add_bolt_lights(file, bolt, lights.dynamic);
        }
    }
    spdlog::debug("Lights: {} static, {} dynamic", lights.baked.size(), lights.dynamic.size());
    return lights;
}

} // namespace gdemo
