// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:pose;

import std;
import glm;

namespace gdemo
{

/// @brief Angles in radians, applied in this order about the axes of what is turned.
export struct rotation_angles {
    float yaw = 0.0f;   // To the left
    float pitch = 0.0f; // Up
    float roll = 0.0f;  // Clockwise as seen from behind
};

/// @brief Where something is and which way it faces, in the right-handed, Y-up space of Genesis3D.
/// @details It faces along its own -Z axis, with +X to the right.
export struct pose {
    glm::vec3 position{0.0f};
    glm::quat orientation = glm::identity<glm::quat>(); // From its own space to that of the world

    /// @brief Turns about its own axes. There is no fixed horizon.
    void turn(const rotation_angles& by) noexcept
    {
        // Rotations in its own space go on the right. Normalizing stops rounding errors from
        // piling up.
        orientation =
            glm::normalize(orientation * glm::angleAxis(by.yaw, glm::vec3{0.0f, 1.0f, 0.0f}) *
                           glm::angleAxis(by.pitch, glm::vec3{1.0f, 0.0f, 0.0f}) *
                           glm::angleAxis(-by.roll, glm::vec3{0.0f, 0.0f, 1.0f}));
    }
};

/// @param t From 0, which gives `from`, to 1, which gives `to`
export [[nodiscard]] pose interpolate(const pose& from, const pose& to, float t) noexcept
{
    return {.position = glm::mix(from.position, to.position, t),
            .orientation = glm::slerp(from.orientation, to.orientation, t)};
}

} // namespace gdemo
