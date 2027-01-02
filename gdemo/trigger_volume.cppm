// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:trigger_volume;

import std;
import glm;

namespace gdemo
{

/// @brief The space that the visitor of a level takes up: an upright capsule on foot, or just a
/// point while flying.
export struct presence {
    glm::vec3 bottom; // The ends of the line in the middle of the capsule
    glm::vec3 top;    // Right above `bottom`
    float radius = 0.0f;
};

/// @brief Everything that is no farther than `reach` from a box, which can be flat.
export struct trigger_volume {
    glm::vec3 mins;
    glm::vec3 maxs;
    float reach = 0.0f;

    [[nodiscard]] constexpr bool touches(const presence& who) const noexcept
    {
        // Between two intervals. Since the capsule is upright, each axis can be looked at on its
        // own.
        const auto gap = [](float lo, float hi, float other_lo, float other_hi) {
            return std::max({lo - other_hi, other_lo - hi, 0.0f});
        };
        const float x = gap(mins.x, maxs.x, who.bottom.x, who.bottom.x);
        const float y = gap(mins.y, maxs.y, who.bottom.y, who.top.y);
        const float z = gap(mins.z, maxs.z, who.bottom.z, who.bottom.z);
        const float distance = reach + who.radius;
        return x * x + y * y + z * z <= distance * distance;
    }
};

} // namespace gdemo
