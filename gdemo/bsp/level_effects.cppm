// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <cstddef> // For offsetof

#include <spdlog/spdlog.h>

export module gdemo:level_effects;

import std;
import glm;
import :bsp_file;
import :entity;

namespace gdemo
{

/// @brief What particles are supposed to be, which decides how they look and move.
export enum class particle_look : std::uint32_t { smoke, flame, glow, bubble };

/// @brief What glows in a level without being a part of its surfaces.
export struct level_effects {
    /// @brief The glare around a light. Mirrors shaders/corona.glsl, in std430.
    struct corona {
        glm::vec3 position{};    // While its model is at rest
        std::uint32_t model = 0; // Index of the bsp::model that carries it
        glm::vec3 color{};       // Linear
        float fade_time = 0.0f;  // In seconds
        // The radius grows with the distance to the viewer, in multiples of the bitmap that the
        // original used
        float min_radius = 0.0f;
        float max_radius = 0.0f;
        float min_distance = 0.0f;
        float max_distance = 0.0f;
        float max_visible_distance = 0.0f;
        std::array<float, 3> padding{};
    };
    static_assert(sizeof(corona) == 64 && offsetof(corona, color) == 16);

    /// @brief A source of particles. Mirrors shaders/particles.comp, in std430.
    /// @details One particle leaves in every interval. The properties with a minimum and a maximum
    /// are random in between.
    struct emitter {
        glm::vec3 position{};
        float interval = 1.0f; // In seconds
        glm::vec3 direction{0.0f, 1.0f, 0.0f};
        float source_spread = 0.0f; // To each side
        glm::vec3 acceleration{};
        float target_spread = 0.0f; // To each side, at a distance of 50
        glm::vec3 min_color{1.0f};  // Linear, and already lit
        float min_size = 1.0f;      // Half of the width
        glm::vec3 max_color{1.0f};
        float max_size = 1.0f;
        float min_speed = 0.0f;
        float max_speed = 0.0f;
        float min_life = 1.0f; // In seconds
        float max_life = 1.0f;
        glm::vec2 slant{};   // Away from the vertical, in radians, about the X and Z axes
        float height = 0.0f; // If not zero, particles float up this far, whatever their life
        float pause = 0.0f;  // If not zero, it works for so long, and then rests for as long
        particle_look look = particle_look::glow;
        // Every particle that is alive has a slot
        std::uint32_t first_slot = 0;
        std::uint32_t slot_count = 0;
        std::uint32_t padding = 0;
    };
    static_assert(sizeof(emitter) == 128 && offsetof(emitter, slant) == 96);

    /// @brief A ball of glowing fog. Mirrors shaders/fog_light.glsl, in std430.
    struct fog_light {
        glm::vec3 position{};
        float radius = 0.0f;
        glm::vec3 color{}; // Linear. About what a look through the middle adds.
        float padding = 0.0f;
    };
    static_assert(sizeof(fog_light) == 32);

    std::vector<corona> coronas;
    std::vector<emitter> emitters;
    std::vector<fog_light> fog_lights;
};

/// @brief Parses a color from 0 to 255, which is meant for a display.
/// @return It is linear
[[nodiscard]] static std::optional<glm::vec3> parse_color(const bsp::entity& ent,
                                                          std::string_view key)
{
    return bsp::vec3(ent, key).transform([](glm::vec3 color) {
        const auto to_linear = [](float c) {
            c = std::clamp(c / 255.0f, 0.0f, 1.0f);
            return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        };
        return glm::vec3{to_linear(color.x), to_linear(color.y), to_linear(color.z)};
    });
}

/// @return A property that can't be negative, or 0 if the entity doesn't have it
[[nodiscard]] static float parse_size(const bsp::entity& ent, std::string_view key)
{
    return std::max(bsp::numbers(ent, key).value_or(std::array{0.0f})[0], 0.0f);
}

using emitter = level_effects::emitter;

/// @brief Tells from the name of the bitmap, which isn't a part of the level, what the particles
/// are supposed to be.
[[nodiscard]] static particle_look guess_look(std::string_view bitmap)
{
    const auto lower = bitmap | std::views::transform([](char c) {
                           return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
                       }) |
                       std::ranges::to<std::string>();
    using enum particle_look;
    return lower.contains("smoke")    ? smoke
           : lower.contains("flame")  ? flame
           : lower.contains("bubble") ? bubble
                                      : glow;
}

/// @return Half the width of a particle with a scale of 1. That was up to the bitmap, so these are
/// a matter of taste.
[[nodiscard]] static constexpr float half_width(particle_look look) noexcept
{
    switch (look) {
    case particle_look::smoke:
        return 32.0f;
    case particle_look::flame:
        return 20.0f;
    default:
        return 16.0f;
    }
}

/// @brief How many particles there are for each one that the level asks for, which had to make do
/// with few.
[[nodiscard]] static constexpr float abundance(particle_look look) noexcept
{
    switch (look) {
    case particle_look::smoke:
    case particle_look::flame:
        return 4.0f;
    case particle_look::bubble:
        return 1.0f;
    default:
        return 2.0f;
    }
}

/// @brief Reads a fountain of particles that fly off in one direction.
[[nodiscard]] static emitter parse_spout(const bsp::entity& ent)
{
    const auto look = guess_look(bsp::value(ent, "BmpName"));
    const float size = half_width(look);

    // In degrees. Without any, the particles fly in the direction of -X.
    const glm::vec3 angles = glm::radians(bsp::vec3(ent, "Angles").value_or(glm::vec3{}));
    const glm::quat turn = glm::angleAxis(angles.z, glm::vec3{0.0f, 0.0f, 1.0f}) *
                           glm::angleAxis(angles.y - glm::half_pi<float>(),
                                          glm::vec3{0.0f, 1.0f, 0.0f}) *
                           glm::angleAxis(angles.x, glm::vec3{1.0f, 0.0f, 0.0f});

    const float rate = parse_size(ent, "ParticleCreateRate"); // Despite the name, in seconds
    return {
        .interval = (rate > 0.0f ? rate : 0.1f) / abundance(look),
        .direction = turn * glm::vec3{0.0f, 0.0f, 1.0f},
        .source_spread = parse_size(ent, "SourceVariance"),
        .acceleration = bsp::vec3(ent, "Gravity").value_or(glm::vec3{}),
        .target_spread = parse_size(ent, "DestVariance"),
        .min_color = parse_color(ent, "ColorMin").value_or(glm::vec3{1.0f}),
        .min_size = size * parse_size(ent, "MinScale"),
        .max_color = parse_color(ent, "ColorMax").value_or(glm::vec3{1.0f}),
        .max_size = size * parse_size(ent, "MaxScale"),
        .min_speed = parse_size(ent, "MinSpeed"),
        .max_speed = parse_size(ent, "MaxSpeed"),
        .min_life = parse_size(ent, "MinUnitLife"),
        .max_life = parse_size(ent, "MaxUnitLife"),
        .pause = std::midpoint(parse_size(ent, "MinPauseTime"), parse_size(ent, "MaxPauseTime")),
        .look = look,
    };
}

/// @brief Reads a column of particles that float up.
/// @return Nothing if they stay in place
[[nodiscard]] static std::optional<emitter> parse_floating(const bsp::entity& ent)
{
    const auto look = guess_look(bsp::value(ent, "BmpName"));
    const float size = half_width(look) * parse_size(ent, "Scale");
    const float count = parse_size(ent, "ParticleCount") * abundance(look);
    const glm::vec3 color = parse_color(ent, "Color").value_or(glm::vec3{1.0f});
    const glm::vec2 slant{parse_size(ent, "XSlant"), parse_size(ent, "ZSlant")};
    const float height = parse_size(ent, "Height");
    const float min_speed = parse_size(ent, "MinSpeed");
    const float max_speed = parse_size(ent, "MaxSpeed");
    if (count < 1.0f || height == 0.0f || min_speed == 0.0f || max_speed < min_speed ||
        std::max(slant.x, slant.y) > 1.5f) {
        return std::nullopt;
    }

    const float max_life = height / (min_speed * std::cos(slant.x) * std::cos(slant.y));
    const float average_life = height / std::midpoint(min_speed, max_speed);
    return emitter{
        .interval = average_life / count,
        .source_spread = 0.5f * parse_size(ent, "Radius"),
        .min_color = color,
        .min_size = size,
        .max_color = color,
        .max_size = size,
        .min_speed = min_speed,
        .max_speed = max_speed,
        .max_life = max_life,
        .slant = slant,
        .height = height,
        .look = look,
    };
}

/// @return The light that reaches `position`, as far as the lamps of the level are concerned. Walls
/// don't block it.
[[nodiscard]] static glm::vec3 light_at(const bsp::file& file, std::span<const emitter> emitters,
                                        glm::vec3 position)
{
    glm::vec3 sum{0.03f};
    const auto add = [&](glm::vec3 source, glm::vec3 color, float reach) {
        sum += color * std::max(reach - glm::distance(source, position), 0.0f) / 255.0f;
    };
    for (const bsp::entity& ent : file.entities) {
        if (bsp::value(ent, "classname") == "light") {
            if (const auto origin = bsp::vec3(ent, "origin")) {
                add(*origin, parse_color(ent, "color").value_or(glm::vec3{1.0f}),
                    parse_size(ent, "light"));
            }
        }
    }
    for (const emitter& e : emitters) {
        if (e.look == particle_look::flame) {
            add(e.position, {1.0f, 0.3f, 0.06f}, 150.0f);
        }
    }
    return sum;
}

/// @brief Adds all the sources of particles that work on their own.
static void add_emitters(const bsp::file& file, level_effects& effects)
{
    for (const bsp::entity& ent : file.entities) {
        const std::string_view type = bsp::value(ent, "classname");
        std::optional<emitter> e;
        if (type == "EM_Spout") {
            // The others are short bursts, which something has to trigger
            if (parse_size(ent, "TotalLife") == 0.0f) {
                e = parse_spout(ent);
            }
        } else if (type == "EM_FloatingParticles") {
            e = parse_floating(ent);
        }
        const auto position = bsp::vec3(ent, "Position");
        if (!e || !position) {
            continue;
        }
        e->position = *position;
        effects.emitters.push_back(*e);
    }

    std::uint32_t slots = 0;
    for (emitter& e : effects.emitters) {
        static constexpr float max_slots = 4096.0f; // Something must be wrong if it takes more
        e.interval = std::max({e.interval, 0.001f, e.max_life / max_slots});
        e.first_slot = slots;
        e.slot_count = static_cast<std::uint32_t>(std::ceil(e.max_life / e.interval)) + 1;
        slots += e.slot_count;

        if (e.look == particle_look::smoke) {
            static constexpr float smoke_albedo = 0.3f;
            const glm::vec3 light = smoke_albedo * light_at(file, effects.emitters, e.position);
            e.min_color *= light;
            e.max_color *= light;
        }
    }
}

export [[nodiscard]] level_effects build_level_effects(const bsp::file& file)
{
    level_effects effects;
    add_emitters(file, effects);
    for (const bsp::entity& ent : file.entities) {
        // The same thing, by different authors
        const std::string_view type = bsp::value(ent, "classname");
        const bool is_gp_corona = type == "GPCorona";
        if (is_gp_corona || type == "EM_Corona") {
            const auto position = bsp::vec3(ent, is_gp_corona ? "origin" : "Position");
            if (!position) {
                spdlog::warn("{} has no position", bsp::value(ent, "%name%"));
                continue;
            }
            effects.coronas.push_back({
                .position = *position,
                .model = bsp::find_model(file, ent),
                .color = parse_color(ent, "Color").value_or(glm::vec3{1.0f}),
                .fade_time = parse_size(ent, "FadeTime"),
                .min_radius = parse_size(ent, "MinRadius"),
                .max_radius = parse_size(ent, "MaxRadius"),
                .min_distance = parse_size(ent, "MinRadiusDistance"),
                .max_distance = parse_size(ent, "MaxRadiusDistance"),
                .max_visible_distance = parse_size(ent, "MaxVisibleDistance"),
            });
        } else if (type == "FogLight") {
            const auto position = bsp::vec3(ent, "Origin");
            const float radius = parse_size(ent, "Radius");
            if (position && radius > 0.0f) {
                // A matter of taste
                static constexpr float scale = 0.07f / 255.0f;
                const glm::vec3 color = parse_color(ent, "Color").value_or(glm::vec3{1.0f});
                effects.fog_lights.push_back(
                    {.position = *position,
                     .radius = radius,
                     .color = scale * parse_size(ent, "Brightness") * color});
            }
        }
    }
    spdlog::debug("Effects: {} coronas, {} sources of particles, {} fog lights",
                  effects.coronas.size(), effects.emitters.size(), effects.fog_lights.size());
    return effects;
}

} // namespace gdemo
