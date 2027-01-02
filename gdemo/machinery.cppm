// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:machinery;

import std;
import glm;
import :level;
import :mechanism;
import :physics;
import :pose;
import :trigger_volume;

namespace gdemo
{

/// @brief Runs the doors, lifts and levers of a level.
/// @details Like the controllers, it moves in fixed steps and shows what is in between.
export class machinery
{
public:
    /// @param lvl Has to outlive this, as does `world`
    machinery(const level& lvl, physics_world& world);

    /// @brief Looks who is there, and moves everything that has been triggered.
    /// @param walker Nothing is going to crush it. Null if the visitor can't be touched.
    void step(const presence& visitor, const character* walker, motion_time dt);

    /// @brief Looks for a switch or a lever that can be used right now.
    /// @param eye Where the visitor looks from
    /// @return An index for use()
    [[nodiscard]] std::optional<std::size_t> find_control(const pose& eye) const;

    void use(std::size_t control);

    /// @brief What the sensors have set off apart from machines, and when.
    [[nodiscard]] std::span<const signal> signals() const noexcept { return signals_; }

    /// @brief Puts the models in place for a frame.
    /// @param t How far the time is from the last step but one, 0, to the last one, 1
    /// @param transforms One for each model of the level
    void place_models(float t, std::span<glm::mat4> transforms) const;

private:
    /// @brief Lets go of something, by turning back a machine and all that works with it.
    void reverse(std::uint32_t machine);

    struct state {
        mechanism run;
        pose previous;
        pose current;
        bool is_body_moving = false;
    };

    const level* level_;
    physics_world* world_;
    std::vector<state> states_;      // One for each of level::machines
    std::vector<bool> was_occupied_; // One for each of level::sensors, as is the next one
    std::vector<bool> is_used_up_;
    std::vector<signal> signals_; // One for each of level::sensors
    motion_time now_{0};
};

machinery::machinery(const level& lvl, physics_world& world)
    : level_(&lvl)
    , world_(&world)
    , was_occupied_(lvl.sensors.size(), false)
    , is_used_up_(lvl.sensors.size(), false)
{
    for (const sensor& s : lvl.sensors) {
        signals_.push_back({.name = s.signal});
    }
    for (const machine& m : lvl.machines) {
        mechanism run{m.legs};
        const pose home = m.path.at(run.now());
        states_.push_back({.run = std::move(run), .previous = home, .current = home});
        world.place_model(m.path.model, home);
    }
}

void machinery::step(const presence& visitor, const character* walker, motion_time dt)
{
    now_ += dt;
    for (const auto [i, s] : std::views::enumerate(level_->sensors)) {
        const bool is_occupied = std::ranges::any_of(
            s.volumes, [&](const trigger_volume& v) { return v.touches(visitor); });
        const bool has_come = is_occupied && !was_occupied_[i];
        was_occupied_[i] = is_occupied;
        for (const std::uint32_t m : s.machines) {
            mechanism& run = states_[m].run;
            if (s.what == sensor::effect::hold_open) {
                run.attend(is_occupied, dt);
            } else if (has_come && !is_used_up_[i]) {
                run.start();
            }
        }
        if (has_come && !is_used_up_[i]) {
            signals_[i].last = now_;
            is_used_up_[i] = s.what == sensor::effect::start_once;
        }
    }

    for (auto&& [m, s] : std::views::zip(level_->machines, states_)) {
        const std::uint32_t model = m.path.model;
        s.previous = s.current;
        if (!s.run.is_moving()) {
            if (std::exchange(s.is_body_moving, false)) {
                world_->place_model(model, s.current);
            }
            continue;
        }
        const pose next = m.path.at(s.run.next(dt));
        if (walker != nullptr && world_->would_crush(model, next, *walker)) {
            reverse(static_cast<std::uint32_t>(&m - level_->machines.data()));
        } else {
            s.run.advance(dt);
            s.current = next;
        }
        world_->move_model(model, s.previous, s.current, dt);
        s.is_body_moving = true;
    }
}

void machinery::reverse(std::uint32_t machine)
{
    std::set<std::uint32_t> together{machine};
    const auto add = [&](const std::vector<std::uint32_t>& machines) {
        if (std::ranges::contains(machines, machine)) {
            together.insert_range(machines);
        }
    };
    std::ranges::for_each(level_->sensors, add, &sensor::machines);
    std::ranges::for_each(level_->controls, add, &control::machines);
    for (const std::uint32_t m : together) {
        states_[m].run.reverse();
    }
}

std::optional<std::size_t> machinery::find_control(const pose& eye) const
{
    static constexpr float max_distance = 140.0f;
    static constexpr float min_cos = 0.93f;   // About 20 degrees
    static constexpr float tolerance = 16.0f; // Some of them are halfway in the wall

    const glm::vec3 forward = eye.orientation * glm::vec3{0.0f, 0.0f, -1.0f};
    std::optional<std::size_t> res;
    float best = min_cos;
    for (const auto [i, c] : std::views::enumerate(level_->controls)) {
        const glm::vec3 to = c.position - eye.position;
        const float distance = glm::length(to);
        if (distance > max_distance || distance < 1.0f) {
            continue;
        }
        const float cos = glm::dot(to, forward) / distance;
        const auto is_busy = [this](std::uint32_t m) { return states_[m].run.is_moving(); };
        if (cos > best && std::ranges::none_of(c.machines, is_busy) &&
            world_->clear_distance(eye.position, c.position) > distance - tolerance) {
            best = cos;
            res = static_cast<std::size_t>(i);
        }
    }
    return res;
}

void machinery::use(std::size_t control)
{
    for (const std::uint32_t m : level_->controls.at(control).machines) {
        states_[m].run.start();
    }
}

void machinery::place_models(float t, std::span<glm::mat4> transforms) const
{
    for (const auto& [m, s] : std::views::zip(level_->machines, states_)) {
        transforms[m.path.model] = to_matrix(interpolate(s.previous, s.current, t));
    }
}

} // namespace gdemo
