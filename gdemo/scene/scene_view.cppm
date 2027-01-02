// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:scene_view;

import std;
import vulkan;
import glm;
import :render_graph;
import :level_lights;

namespace gdemo
{

/// @brief Where the light on the surfaces comes from. Mirrors shaders/lights.glsl.
enum class light_mode : std::uint32_t {
    baked,      // Only the lightmaps
    unshadowed, // The dynamic lights are added, and nothing blocks them
    shadowed,   // The static lights are taken out of the lightmaps, and added as well
};

/// @brief Per-frame shader input. Mirrors shaders/frame.glsl, in std140.
struct frame_uniforms {
    glm::mat4 view_proj;
    glm::vec4 eye;
    glm::mat3x4 sky_rotation; // A mat3, which has padded columns
    std::array<glm::vec4, light_style_count / 4> light_styles;
    glm::vec4 clip_plane;
    float wave_phase;
    float near_plane;
    float far_plane;
    float time_step;
    float time;
    enum light_mode light_mode;
    float surface_glow;
};
static_assert(sizeof(frame_uniforms) == 220);

/// @brief Of everything that is drawn before tone mapping, where light can be brighter than white.
/// @details Every device can blend and filter it.
inline constexpr vk::Format hdr_format = vk::Format::eR16G16B16A16Sfloat;

/// @brief A camera that the level is drawn for, as seen by the effects that are added to it.
struct scene_view {
    std::string_view name;                        // Goes into the names of the stages
    const node_handle<buffer_resource>& uniforms; // The frame_uniforms of the camera
    std::function<bool()> is_drawn;               // In this frame. If empty, it always is.

    /// @brief The condition of a stage that also depends on `enabled`.
    template <std::predicate Enabled>
    [[nodiscard]] std::function<bool()> when(Enabled enabled) const
    {
        if (!is_drawn) {
            return enabled;
        }
        return [enabled, is_drawn = is_drawn] { return enabled() && is_drawn(); };
    }
};

/// @brief What has been drawn for a scene_view so far.
struct scene_images {
    image_version color; // In hdr_format
    image_version depth;
};

} // namespace gdemo
