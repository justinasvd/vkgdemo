// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:walk_controller;

import std;
import glm;
import :fly_controller;
import :physics;
import :pose;
import :trigger_volume;

namespace gdemo
{

/// @brief How to walk, in units of the level, which are centimeters, and in seconds.
export struct walk_settings {
    capsule size{.radius = 15.0f, .height = 175.0f};
    float crouched_height = 70.0f; // Fits through the lowest doors
    float step_height = 20.0f;
    float gravity = 980.0f;
    float jump_speed = 490.0f; // Jumps 122.5 units high
    float walk_speed = 200.0f;
    float run_speed = 400.0f;
    float crouch_speed = 100.0f;

    [[nodiscard]] constexpr capsule crouched() const noexcept
    {
        return {.radius = size.radius, .height = std::min(crouched_height, size.height)};
    }
};

/// @brief How high the eyes are above the feet.
[[nodiscard]] constexpr float eye_height(const capsule& body) noexcept
{
    return body.height * 0.92f;
}

/// @brief Walks around upright. Looking up and down has no effect on where it goes.
/// @details Like fly_controller, it moves in fixed steps and shows what is in between.
export class walk_controller
{
public:
    /// @param start Where the eyes are. What they look at stays in the middle of the view, which
    /// then turns upright.
    /// @param settings Can change at any time
    /// @return Nothing if there is no room there, not even to crouch
    [[nodiscard]] static std::optional<walk_controller> create(physics_world& world,
                                                               const pose& start,
                                                               const walk_settings& settings)
    {
        for (const capsule& size : {settings.size, settings.crouched()}) {
            if (const auto feet = world.find_room(start.position, eye_height(size), size)) {
                return walk_controller{character{world, *feet, size}, start, settings};
            }
        }
        return std::nullopt;
    }

    /// @brief Turns right away, and not with the next step, so that looking around doesn't lag.
    void turn(const rotation_angles& by) noexcept
    {
        static constexpr float max_pitch = glm::radians(89.0f);
        yaw_ = std::remainder(yaw_ + by.yaw, 2.0f * std::numbers::pi_v<float>);
        pitch_ = std::clamp(pitch_ + by.pitch, -max_pitch, max_pitch);
    }

    void step(const move_input& in, std::chrono::duration<float> dt);

    /// @param t How far the time is from the last step but one, 0, to the last one, 1
    [[nodiscard]] pose interpolated(float t) const noexcept
    {
        pose res{.position = glm::mix(previous_.eye, current_.eye, t)};
        res.turn(
            {.yaw = yaw_, .pitch = pitch_, .roll = std::lerp(previous_.roll, current_.roll, t)});
        return res;
    }

    [[nodiscard]] const character& body() const noexcept { return body_; }

    [[nodiscard]] presence where() const
    {
        const auto [radius, height] = body_.size();
        const glm::vec3 feet = body_.position();
        return {.bottom = feet + glm::vec3{0.0f, radius, 0.0f},
                .top = feet + glm::vec3{0.0f, std::max(height - radius, radius), 0.0f},
                .radius = radius};
    }

private:
    struct state {
        glm::vec3 eye;
        float roll;
    };

    walk_controller(character body, const pose& start, const walk_settings& settings)
        : settings_(&settings)
        , body_(std::move(body))
    {
        const glm::vec3 forward = start.orientation * glm::vec3{0.0f, 0.0f, -1.0f};
        const glm::vec3 up = start.orientation * glm::vec3{0.0f, 1.0f, 0.0f};

        // Looking straight up or down, the top of the view tells the direction
        const bool is_steep = std::abs(forward.y) > 0.99999f;
        const glm::vec3 heading = is_steep ? -std::copysign(1.0f, forward.y) * up : forward;
        turn({.yaw = std::atan2(-heading.x, -heading.z),
              .pitch = std::asin(std::clamp(forward.y, -1.0f, 1.0f))});

        // What is left is the roll
        pose upright;
        upright.turn({.yaw = yaw_, .pitch = pitch_});
        const glm::vec3 local_up = glm::conjugate(upright.orientation) * up;

        // Start from where the camera was, in case there was no room right there
        eye_offset_ = start.position - standing_eye();
        current_ = {.eye = start.position, .roll = std::atan2(local_up.x, local_up.y)};
        previous_ = current_;
    }

    /// @brief Where the eyes are once they have caught up with the body.
    [[nodiscard]] glm::vec3 standing_eye() const
    {
        return body_.position() + glm::vec3{0.0f, eye_height(body_.size()), 0.0f};
    }

    /// @brief What is left of something that dies away.
    [[nodiscard]] static float remaining(std::chrono::duration<float> dt, float time) noexcept
    {
        return std::exp(-dt.count() / time);
    }

    const walk_settings* settings_;
    character body_;
    float fall_speed_ = 0.0f; // Negative while going up
    float yaw_ = 0.0f;
    float pitch_ = 0.0f;
    float jump_time_left_ = 0.0f; // To land, for a jump that was asked for
    glm::vec3 eye_offset_;        // Smooths out steps and crouching
    state previous_;
    state current_;
    bool is_jump_used_ = true; // Each jump takes a new key press, which can come before the landing
};

void walk_controller::step(const move_input& in, std::chrono::duration<float> dt)
{
    const walk_settings& s = *settings_;

    // Stands up as soon as there is room for it
    const glm::vec3 before = standing_eye();
    const capsule crouched = s.crouched();
    body_.resize(in.crouch ? crouched : s.size);
    if (body_.size() != s.size) {
        body_.resize(crouched); // In case that the settings have changed
    }
    const bool is_crouched = body_.size() != s.size;

    glm::vec3 wanted =
        glm::angleAxis(yaw_, glm::vec3{0.0f, 1.0f, 0.0f}) * glm::vec3{in.right, 0.0f, -in.forward};
    const bool is_idle = wanted == glm::vec3{0.0f};
    if (!is_idle) {
        wanted = glm::normalize(wanted) * (is_crouched ? s.crouch_speed
                                           : in.fast   ? s.run_speed
                                                       : s.walk_speed);
    }

    const bool on_ground = body_.is_on_ground() && fall_speed_ >= 0.0f;
    if (!in.jump) {
        is_jump_used_ = false;
        jump_time_left_ -= dt.count();
    } else if (!is_jump_used_) {
        static constexpr float memory = 0.1f; // For a key that is released just before the landing
        jump_time_left_ = memory;
    }
    const bool jump = on_ground && jump_time_left_ > 0.0f;
    if (jump) {
        is_jump_used_ = true;
        jump_time_left_ = 0.0f;
    }
    if (on_ground) {
        fall_speed_ = jump ? -s.jump_speed : 0.0f;
    }
    if (!on_ground || !is_idle) { // Don't slide down gentle slopes
        fall_speed_ += s.gravity * dt.count();
    }

    // Gets up to speed in an instant on the ground, but takes its time in the air
    glm::vec3 velocity = body_.velocity();
    velocity.y = 0.0f;
    if (on_ground) {
        velocity = wanted;
    } else if (!is_idle) {
        static constexpr float reaction_time = 0.3f;
        velocity = glm::mix(wanted, velocity, remaining(dt, reaction_time));
    }

    // Goes along with what it stands on. In the air, the velocity already has that.
    const glm::vec3 ground = on_ground ? body_.ground_velocity() : glm::vec3{0.0f};
    velocity += ground;

    velocity.y = ground.y - fall_speed_;
    body_.move(velocity, s.step_height, dt);

    // Hitting something takes the speed away
    if (!on_ground || jump) {
        const float moved = -body_.velocity().y;
        fall_speed_ = fall_speed_ < 0.0f ? std::max(fall_speed_, std::min(moved, 0.0f))
                                         : std::min(fall_speed_, std::max(moved, 0.0f));
    }

    // Whatever isn't part of a jump or a fall is a step, or comes from crouching
    const float rise = standing_eye().y - before.y;
    const float expected = (on_ground && !jump ? ground.y : velocity.y) * dt.count();
    eye_offset_.y -= rise - std::clamp(rise, std::min(expected, 0.0f), std::max(expected, 0.0f));
    static constexpr float catch_up_time = 0.06f;
    eye_offset_ *= remaining(dt, catch_up_time);
    previous_ = current_;
    current_.eye = standing_eye() + eye_offset_;
    current_.roll *= remaining(dt, 0.1f);
}

} // namespace gdemo
