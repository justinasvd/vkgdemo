// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

/// @brief Tests that run while this is compiled.
module gdemo:frame_plan_test;

import std;
import :frame_plan;

namespace gdemo
{

// The resources of the tests
inline constexpr resource_ref screen{resource_kind::image, 0};
inline constexpr resource_ref scene{resource_kind::image, 1};
inline constexpr resource_ref glow{resource_kind::image, 2};
inline constexpr resource_ref particles{resource_kind::buffer, 0};

[[nodiscard]] constexpr resource_ref version(resource_ref r, std::uint32_t number) noexcept
{
    r.version = number;
    return r;
}

/// @brief Images are empty at first, and buffers aren't.
[[nodiscard]] static constexpr bool has_contents(const resource_ref& r) noexcept
{
    return r.kind == resource_kind::buffer;
}

using indices = std::vector<std::size_t>;
using masks = std::vector<std::uint32_t>;

/// @brief Draws a scene, makes it glow, and shows both. Declared back to front.
struct glowing_scene {
    enum stage : std::size_t { show, add_glow, draw_particles, draw };

    std::vector<stage_io> stages{
        {.reads = {version(scene, 2), version(glow, 1)}, .writes = {{screen, load_op::discard}}},
        {.reads = {version(scene, 2)}, .writes = {{glow, load_op::discard}}},
        {.reads = {particles}, .writes = {{version(scene, 1), load_op::load}}},
        {.reads = {}, .writes = {{scene, load_op::clear}}},
    };
    indices order{draw, draw_particles, add_glow, show};

    /// @param disabled A stage that is turned off
    [[nodiscard]] constexpr masks needed(std::optional<std::size_t> disabled, bool shows_glow) const
    {
        return find_needed_writes(
            stages, order, [&](std::size_t s) { return s != disabled; },
            [&](std::size_t s, std::size_t read) { return s != show || read != 1 || shows_glow; },
            [](const resource_ref& r) { return r.is_same_resource(screen); });
    }
};

/// @return Why the stages can't be ordered
[[nodiscard]] static constexpr std::optional<order_error::reason> failure(
    std::span<const stage_io> stages)
{
    const auto order = order_stages(stages, has_contents);
    return order ? std::nullopt : std::optional{order.error().why};
}

// What is declared first doesn't matter
static_assert([] {
    glowing_scene g;
    return order_stages(g.stages, has_contents) == g.order;
}());

// Who replaces a version waits for everyone who reads it
static_assert([] {
    std::vector<stage_io> stages{
        {.reads = {}, .writes = {{version(particles, 1), load_op::load}}},
        {.reads = {version(particles, 1)}, .writes = {{screen, load_op::clear}}},
        {.reads = {}, .writes = {{particles, load_op::load}}},
    };
    return order_stages(stages, has_contents) == indices{2, 1, 0};
}());

static_assert([] {
    using enum order_error::reason;
    // GCC 16 can't make these constant if they are const
    stage_io draw{.reads = {}, .writes = {{scene, load_op::clear}}};
    stage_io draw_on_itself{.reads = {version(scene, 1)}, .writes = {{scene, load_op::clear}}};
    stage_io show_future{.reads = {version(scene, 2)}, .writes = {{screen, load_op::discard}}};
    stage_io show_nothing{.reads = {scene}, .writes = {{screen, load_op::discard}}};
    stage_io add_to_nothing{.reads = {}, .writes = {{scene, load_op::load}}};
    stage_io glow_from_scene{.reads = {version(scene, 1)}, .writes = {{glow, load_op::discard}}};
    stage_io scene_from_glow{.reads = {version(glow, 1)}, .writes = {{scene, load_op::discard}}};
    return failure(std::array{draw, draw}) == written_twice &&
           failure(std::array{draw_on_itself}) == used_twice &&
           failure(std::array{draw, show_future}) == unknown_version &&
           failure(std::array{show_nothing}) == reads_nothing &&
           failure(std::array{add_to_nothing}) == loads_nothing &&
           failure(std::array{glow_from_scene, scene_from_glow}) == cycle;
}());

// Everything is needed
static_assert(glowing_scene{}.needed(std::nullopt, true) == masks{1, 1, 1, 1});

// Nobody looks at the glow, so there is no need to make it
static_assert(glowing_scene{}.needed(std::nullopt, false) == masks{1, 0, 1, 1});

// Without the particles, the scene is still what was drawn before
static_assert(glowing_scene{}.needed(glowing_scene::draw_particles, true) == masks{1, 1, 0, 1});

// Nothing leads to the screen
static_assert(glowing_scene{}.needed(glowing_scene::show, true) == masks{0, 0, 0, 0});

// Of two results, only one is used. What gets covered isn't needed either.
static_assert([] {
    std::vector<stage_io> stages{
        {.reads = {}, .writes = {{scene, load_op::clear}, {glow, load_op::clear}}},
        {.reads = {},
         .writes = {{version(scene, 1), load_op::discard}, {version(glow, 1), load_op::load}}},
        {.reads = {version(scene, 2)}, .writes = {{screen, load_op::discard}}},
    };
    static constexpr auto always = [](auto...) { return true; };
    return find_needed_writes(stages, indices{0, 1, 2}, always, always, [](const resource_ref& r) {
               return r.is_same_resource(screen);
           }) == masks{0b10, 0b01, 0b1};
}());

// The glow is made once all of the scene is there, and both are needed for the picture
static_assert([] {
    glowing_scene g;
    const lifetime of_scene = find_lifetime(g.stages, g.order, scene);
    const lifetime of_glow = find_lifetime(g.stages, g.order, glow);
    const lifetime of_particles = find_lifetime(g.stages, g.order, particles);
    return of_scene.first == 0 && of_scene.last == 3 && of_glow.first == 2 && of_glow.last == 3 &&
           of_glow.overlaps(of_scene) && of_particles.first == 1 && of_particles.last == 1 &&
           !of_particles.overlaps(of_glow);
}());

// Two small blocks fit next to each other into the place of a big one that isn't used any more.
// What is used along with the big one doesn't.
static_assert([] {
    const std::array<memory_block, 4> blocks{{
        {.size = 30, .alignment = 16, .used = {3, 4}},
        {.size = 20, .alignment = 16, .used = {4, 5}},
        {.size = 100, .alignment = 16, .used = {0, 2}},
        {.size = 50, .alignment = 16, .used = {2, 3}},
    }};
    const memory_layout layout = share_memory(blocks);
    return layout.offsets == std::vector<std::uint64_t>{0, 32, 0, 112} && layout.size == 162;
}());

static_assert(share_memory({}).size == 0);

} // namespace gdemo
