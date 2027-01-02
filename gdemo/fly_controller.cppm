// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:fly_controller;

import std;
import glm;
import :pose;
import :trigger_volume;

namespace gdemo
{

/// @brief Which way to go, relative to the one who moves. Each component is from -1 to 1.
export struct move_input {
    float forward = 0.0f;
    float right = 0.0f;
    float up = 0.0f;
    float roll = 0.0f; // To the right
    bool fast = false;
    bool jump = false; // These two are for walking
    bool crouch = false;
};

/// @brief Flies around with six degrees of freedom, through walls.
/// @details It moves in fixed steps, and keeps the last two poses to show what is in between.
export class fly_controller
{
public:
    explicit fly_controller(const pose& start) noexcept
        : previous_(start)
        , current_(start)
    {
    }

    /// @brief Only `by.roll` tilts the horizon. Otherwise looking around in circles would.
    /// @details It turns right away, and not with the next step, so that looking around doesn't
    /// lag.
    void turn(const rotation_angles& by) noexcept
    {
        for (pose* p : {&previous_, &current_}) {
            p->look(by.yaw, by.pitch);
            p->turn({.roll = by.roll});
        }
    }

    void step(const move_input& in, std::chrono::duration<float> dt) noexcept
    {
        static constexpr float roll_speed = glm::radians(90.0f); // Per second
        const float speed = in.fast ? 1200.0f : 300.0f;          // Units per second

        previous_ = current_;
        current_.turn({.roll = in.roll * roll_speed * dt.count()});

        const glm::vec3 dir{in.right, in.up, -in.forward};
        if (dir != glm::vec3{0.0f}) {
            current_.position += current_.orientation * glm::normalize(dir) * (speed * dt.count());
        }
    }

    /// @param t How far the time is from the last step but one, 0, to the last one, 1
    [[nodiscard]] pose interpolated(float t) const noexcept
    {
        return interpolate(previous_, current_, t);
    }

    [[nodiscard]] presence where() const noexcept
    {
        return {.bottom = current_.position, .top = current_.position};
    }

private:
    pose previous_;
    pose current_;
};

} // namespace gdemo
