// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:camera;

import std;
import glm;
import :pose;

namespace gdemo
{

/// @brief A point of view, and how it is projected. What moves it is up to others.
export struct camera {
    pose viewpoint;
    float vertical_fov = 2.0f * std::atan(0.75f); // In radians; 90 degrees across at 4:3
    float near_plane = 2.0f;
    float far_plane = 32768.0f;

    /// @brief World to Vulkan clip space, with depth from 0 to 1.
    /// @param aspect Width over height
    [[nodiscard]] glm::mat4 view_projection(float aspect) const noexcept
    {
        glm::mat4 proj = glm::perspectiveRH_ZO(vertical_fov, aspect, near_plane, far_plane);
        proj[1][1] = -proj[1][1]; // Y points down in Vulkan
        return proj * glm::mat4_cast(glm::conjugate(viewpoint.orientation)) *
               glm::translate(glm::mat4{1.0f}, -viewpoint.position);
    }
};

} // namespace gdemo
