// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

/// @brief Tests that run while this is compiled.
module gdemo:triggers_test;

import std;
import glm;
import :mechanism;
import :trigger_volume;

namespace gdemo
{

using std::chrono_literals::operator""s;

static constexpr motion_time step = 0.25s;

/// @brief Opens in 2 s, stays open for 3 s, and closes in 2 s.
static constexpr mechanism make_door()
{
    return mechanism{{{0s, 2s, 3s}, {5s, 7s}}};
}

/// @brief Lets a door run for a while.
static constexpr void run(mechanism& door, bool is_occupied, motion_time duration)
{
    for (motion_time t{0}; t < duration; t += step) {
        door.attend(is_occupied, step);
        door.advance(step);
    }
}

// A door stays shut without anyone there
static_assert([] {
    auto door = make_door();
    run(door, false, 10s);
    return door.is_home() && door.now() == 0s;
}());

// It opens all the way for someone who has just passed by, waits, and closes
static_assert([] {
    auto door = make_door();
    run(door, true, step);
    run(door, false, 2s - step);
    const bool opened = !door.is_moving() && door.now() == 2s;
    run(door, false, 3s - step);
    const bool waited = !door.is_moving() && door.now() == 2s;
    run(door, false, 1s);
    const bool closes = door.is_moving() && door.now() == 6s;
    run(door, false, 1s);
    return opened && waited && closes && door.is_home();
}());

// It stays open for as long as someone is there, and only then starts to wait
static_assert([] {
    auto door = make_door();
    run(door, true, 60s);
    const bool stayed = !door.is_moving() && door.now() == 2s;
    run(door, false, 3s - step);
    return stayed && !door.is_moving() && door.now() == 2s;
}());

// It opens again from halfway, by the way that it came, and can still close after that
static_assert([] {
    auto door = make_door();
    run(door, true, 2s);
    run(door, false, 3.75s);
    const bool is_halfway = door.is_moving() && door.now() == 6s;
    run(door, true, 0.5s);
    const bool goes_back = door.is_moving() && door.now() == 5.5s;
    run(door, true, 5s);
    const bool is_open = !door.is_moving() && !door.is_home() && door.now() == 5s;
    run(door, false, 10s);
    return is_halfway && goes_back && is_open && door.is_home();
}());

// A leg can play backward
static_assert([] {
    mechanism door{{{0s, 1s}, {1s, 0s}}};
    run(door, true, 5s);
    const bool opened = door.now() == 1s;
    run(door, false, 0.5s);
    const bool is_halfway = door.now() == 0.5s;
    run(door, false, 5s);
    return opened && is_halfway && door.is_home() && door.now() == 0s;
}());

// One start is one leg, and starting again in between does nothing
static_assert([] {
    mechanism lift{{{0s, 1s}, {1s, 2s}, {2s, 3s}}};
    for (const motion_time stop : {1s, 2s, 3s, 1s}) {
        if (!lift.start() || lift.start()) {
            return false;
        }
        lift.advance(0.75s);
        if (lift.start() || !lift.is_moving()) {
            return false;
        }
        lift.advance(0.75s);
        if (lift.is_moving() || lift.now() != stop) {
            return false;
        }
    }
    return true;
}());

// What is in the way turns it back, and the leg is still to be done
static_assert([] {
    mechanism lift{{{0s, 1s}, {1s, 2s}}};
    lift.reverse();
    const bool stayed = !lift.is_moving();
    lift.start();
    lift.advance(0.5s);
    lift.reverse();
    lift.advance(0.25s);
    const bool goes_back = lift.is_moving() && lift.now() == 0.25s;
    lift.advance(0.25s);
    const bool is_back = lift.is_home() && lift.now() == 0s;
    lift.start();
    lift.advance(0.5s);
    lift.reverse();
    lift.reverse();
    lift.advance(0.5s);
    return stayed && goes_back && is_back && !lift.is_moving() && lift.now() == 1s;
}());

static constexpr trigger_volume box{.mins{0.0f}, .maxs{10.0f}, .reach = 5.0f};

[[nodiscard]] static constexpr presence point(glm::vec3 p)
{
    return {.bottom = p, .top = p};
}

static_assert(box.touches(point({5.0f, 5.0f, 5.0f})));
static_assert(box.touches(point({-5.0f, 5.0f, 5.0f})));
static_assert(!box.touches(point({-5.5f, 5.0f, 5.0f})));
static_assert(!box.touches(point({-4.0f, 14.0f, 5.0f}))); // The corners are round

// A capsule reaches farther than a point, and its ends can both be beyond the box
static_assert(
    box.touches({.bottom{-6.0f, 20.0f, 5.0f}, .top{-6.0f, 90.0f, 5.0f}, .radius = 11.0f}));
static_assert(
    !box.touches({.bottom{-6.0f, 21.0f, 5.0f}, .top{-6.0f, 90.0f, 5.0f}, .radius = 7.0f}));
static_assert(box.touches({.bottom{5.0f, -90.0f, 5.0f}, .top{5.0f, 90.0f, 5.0f}}));

} // namespace gdemo
