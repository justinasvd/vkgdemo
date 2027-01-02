// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

/// @brief Tests that run while this is compiled.
module gdemo:barrier_plan_test;

import std;
import vulkan;
import :barrier_plan;

namespace gdemo
{

using stage_bit = vk::PipelineStageFlagBits2;
using access_bit = vk::AccessFlagBits2;
using layout = vk::ImageLayout;

inline constexpr access_state drawn{stage_bit::eColorAttachmentOutput,
                                    access_bit::eColorAttachmentRead |
                                        access_bit::eColorAttachmentWrite,
                                    layout::eColorAttachmentOptimal};
inline constexpr access_state sampled{stage_bit::eFragmentShader, access_bit::eShaderRead,
                                      layout::eShaderReadOnlyOptimal};
inline constexpr access_state sampled_by_compute{stage_bit::eComputeShader, access_bit::eShaderRead,
                                                 layout::eShaderReadOnlyOptimal};
inline constexpr access_state filled{stage_bit::eComputeShader,
                                     access_bit::eShaderRead | access_bit::eShaderWrite};
inline constexpr access_state used_as_vertices{stage_bit::eVertexInput,
                                               access_bit::eVertexAttributeRead};
inline constexpr access_state used_as_indices{stage_bit::eVertexInput, access_bit::eIndexRead};

inline constexpr resource_ref picture{resource_kind::image, 0};
inline constexpr resource_ref shadow{resource_kind::image, 1};
inline constexpr resource_ref triangles{resource_kind::buffer, 0};

[[nodiscard]] static constexpr bool is_same(const access_state& lhs,
                                            const access_state& rhs) noexcept
{
    return lhs.stages == rhs.stages && lhs.access == rhs.access && lhs.layout == rhs.layout;
}

/// @brief Two images and a buffer.
struct test_resources {
    access_state picture_state{};
    access_state shadow_state{};
    access_state triangles_state{};
    bool images_share_memory = false;

    /// @brief Plans a frame with one stage for each element of `uses`.
    /// @param needed Not zero for the stages that aren't left out
    [[nodiscard]] constexpr barrier_plan plan(std::span<const std::vector<resource_use>> uses,
                                              std::span<const std::uint32_t> needed)
    {
        std::vector<std::size_t> order(uses.size());
        std::ranges::iota(order, std::size_t{0});
        const auto state_of = [this](const resource_ref& r) -> access_state& {
            if (r.kind == resource_kind::buffer) {
                return triangles_state;
            }
            return r.is_same_resource(picture) ? picture_state : shadow_state;
        };
        const auto neighbors_of = [this](const resource_ref& r) {
            std::vector<resource_ref> res;
            if (images_share_memory && r.kind == resource_kind::image) {
                res.push_back(r.is_same_resource(picture) ? shadow : picture);
            }
            return res;
        };
        return barrier_plan{uses, order, needed, state_of, neighbors_of};
    }
};

// What one stage writes, the next one waits for
static_assert([] {
    test_resources res;
    std::array<std::vector<resource_use>, 2> uses{
        {{{triangles, filled}}, {{triangles, used_as_vertices}}}};
    const barrier_plan plan = res.plan(uses, std::array{1u, 1u});
    const auto barriers = plan.before(1);
    return barriers.size() == 1 && barriers[0].resource == triangles &&
           is_same(barriers[0].before, {stage_bit::eComputeShader, access_bit::eShaderWrite}) &&
           is_same(barriers[0].after, used_as_vertices) &&
           is_same(res.triangles_state, used_as_vertices);
}());

// A writer waits for the readers, but there is nothing of theirs to make visible
static_assert([] {
    test_resources res{.triangles_state = used_as_vertices};
    std::array<std::vector<resource_use>, 1> uses{{{{triangles, filled}}}};
    const barrier_plan plan = res.plan(uses, std::array{1u});
    return plan.before(0).size() == 1 &&
           is_same(plan.before(0)[0].before, {stage_bit::eVertexInput, {}});
}());

// Reading the same way again needs no barrier. Another way does, and after that both are fine.
static_assert([] {
    test_resources res{.triangles_state = used_as_vertices};
    std::array<std::vector<resource_use>, 4> uses{{{{triangles, used_as_vertices}},
                                                   {{triangles, used_as_indices}},
                                                   {{triangles, used_as_vertices}},
                                                   {{triangles, used_as_indices}}}};
    const barrier_plan plan = res.plan(uses, std::array{1u, 1u, 1u, 1u});
    return plan.before(0).empty() && plan.before(1).size() == 1 && plan.before(2).empty() &&
           plan.before(3).empty();
}());

// Between drawing and sampling, the layout changes. Two writes in a row keep it, but still wait.
static_assert([] {
    test_resources res;
    std::array<std::vector<resource_use>, 4> uses{{{{picture, drawn, true}},
                                                   {{picture, drawn}},
                                                   {{picture, sampled}},
                                                   {{picture, sampled_by_compute}}}};
    const barrier_plan plan = res.plan(uses, std::array{1u, 1u, 1u, 1u});
    const access_state written{drawn.stages, access_bit::eColorAttachmentWrite, drawn.layout};
    return is_same(plan.before(0)[0].before, {}) && is_same(plan.before(1)[0].before, written) &&
           is_same(plan.before(2)[0].before, written) &&
           is_same(plan.before(2)[0].after, sampled) &&
           plan.before(3)[0].before.layout == sampled.layout;
}());

// An image that starts over still waits for what the last frame did with it
static_assert([] {
    test_resources res{.picture_state = sampled};
    std::array<std::vector<resource_use>, 1> uses{{{{picture, drawn, true}}}};
    const barrier_plan plan = res.plan(uses, std::array{1u});
    return is_same(plan.before(0)[0].before, {stage_bit::eFragmentShader, {}, layout::eUndefined});
}());

// It also waits for the image that had its memory before, and for what was written there
static_assert([] {
    const auto wait_for = [](const access_state& last_use, bool images_share_memory) {
        test_resources res{.shadow_state = last_use, .images_share_memory = images_share_memory};
        std::array<std::vector<resource_use>, 1> uses{{{{picture, drawn, true}}}};
        return res.plan(uses, std::array{1u}).before(0)[0];
    };
    const barrier after_reading = wait_for(sampled_by_compute, true);
    const barrier after_writing = wait_for(drawn, true);
    const barrier alone = wait_for(drawn, false);
    return is_same(after_reading.before, {stage_bit::eComputeShader, {}, layout::eUndefined}) &&
           !after_reading.neighbor_writes &&
           is_same(after_writing.before, {drawn.stages, {}, layout::eUndefined}) &&
           after_writing.neighbor_writes == access_bit::eColorAttachmentWrite &&
           is_same(alone.before, {}) && !alone.neighbor_writes;
}());

// A stage that is left out changes nothing, and the one after it waits for the one before
static_assert([] {
    test_resources res;
    std::array<std::vector<resource_use>, 3> uses{
        {{{picture, drawn, true}}, {{picture, sampled_by_compute}}, {{picture, sampled}}}};
    const barrier_plan plan = res.plan(uses, std::array{1u, 0u, 1u});
    return plan.before(1).empty() && plan.before(2).size() == 1 &&
           is_same(plan.before(2)[0].before,
                   {drawn.stages, access_bit::eColorAttachmentWrite, drawn.layout});
}());

} // namespace gdemo
