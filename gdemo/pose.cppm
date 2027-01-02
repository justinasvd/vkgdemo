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

    /// @brief Looks to the left and up, as seen by the one who looks, without rolling.
    /// @details However often this is done, the horizon stays as tilted as it was. Looking past the
    /// vertical is fine, and ends upside down.
    void look(float left, float up) noexcept
    {
        static constexpr glm::vec3 x_axis{1.0f, 0.0f, 0.0f};
        static constexpr glm::vec3 y_axis{0.0f, 1.0f, 0.0f};
        static constexpr glm::vec3 z_axis{0.0f, 0.0f, 1.0f};

        // The up axis of the world as seen from here, which tells the tilt. There is none while
        // looking straight up or down.
        const glm::vec3 world_up = glm::conjugate(orientation) * y_axis;
        const bool is_vertical = std::hypot(world_up.x, world_up.y) < 1e-4f;
        const float tilt = is_vertical ? 0.0f : std::atan2(world_up.x, world_up.y);

        // Turning about the up axis of the world and a level axis keeps the tilt
        const float yaw = left * std::cos(tilt) + up * std::sin(tilt);
        const float pitch = up * std::cos(tilt) - left * std::sin(tilt);
        const glm::quat untilt = glm::angleAxis(tilt, z_axis);
        orientation = glm::normalize(glm::angleAxis(yaw, y_axis) * orientation *
                                     glm::conjugate(untilt) * glm::angleAxis(pitch, x_axis) *
                                     untilt);
    }
};

/// @return The matrix that takes a point from the space of `p` to the world
export [[nodiscard]] glm::mat4 to_matrix(const pose& p) noexcept
{
    glm::mat4 res = glm::mat4_cast(p.orientation);
    res[3] = glm::vec4{p.position, 1.0f};
    return res;
}

/// @param t From 0, which gives `from`, to 1, which gives `to`
export [[nodiscard]] pose interpolate(const pose& from, const pose& to, float t) noexcept
{
    return {.position = glm::mix(from.position, to.position, t),
            .orientation = glm::slerp(from.orientation, to.orientation, t)};
}

} // namespace gdemo
