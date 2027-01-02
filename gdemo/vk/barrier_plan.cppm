// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

/// @brief Works out which barriers the stages of a frame need, before any of them is recorded.
/// @details All of it works at compile time, and that is where tests/barrier_plan.cppm checks it.
export module gdemo:barrier_plan;

import std;
import vulkan;
import :frame_plan;

namespace gdemo
{

/// @brief How a resource was last used, or is about to be used.
struct access_state {
    vk::PipelineStageFlags2 stages;
    vk::AccessFlags2 access;
    vk::ImageLayout layout = vk::ImageLayout::eUndefined; // Not applicable to buffers
};

inline constexpr vk::AccessFlags2 write_mask =
    vk::AccessFlagBits2::eShaderWrite | vk::AccessFlagBits2::eColorAttachmentWrite |
    vk::AccessFlagBits2::eDepthStencilAttachmentWrite | vk::AccessFlagBits2::eTransferWrite;

/// @brief Moves `cur` on to `next`.
/// @return The source scope of the barrier this requires, or nothing if no barrier is needed.
[[nodiscard]] constexpr std::optional<access_state> advance(access_state& cur,
                                                            const access_state& next) noexcept
{
    if (cur.layout != next.layout || ((cur.access | next.access) & write_mask)) {
        access_state src = std::exchange(cur, next);
        src.access &= write_mask;
        return src;
    }

    // Read after read. The last write has only been made visible to the readers seen so far.
    if ((cur.stages & next.stages) == next.stages && (cur.access & next.access) == next.access) {
        return std::nullopt;
    }
    const access_state src{cur.stages, vk::AccessFlagBits2::eMemoryWrite, cur.layout};
    cur.stages |= next.stages;
    cur.access |= next.access;
    return src;
}

/// @brief What a stage does with a resource.
struct resource_use {
    resource_ref resource;
    access_state state;
    bool discards = false; // Whatever is in the image
};

/// @brief Waits for `before`, and makes the resource ready for `after`.
struct barrier {
    resource_ref resource;
    access_state before;
    access_state after;
    // What was written through other resources in the same memory, in the stages of `before`. It
    // takes a global barrier, because the one of an image only covers the image itself.
    vk::AccessFlags2 neighbor_writes{};
};

/// @brief Moves a resource on to its next use.
/// @param state_of Called with a resource_ref. Returns a reference to the access_state.
/// @param neighbors_of Called with a resource_ref. Returns the resources that share its memory.
/// @return Nothing if there is no need to wait
template <std::invocable<const resource_ref&> StateOf,
          std::invocable<const resource_ref&> NeighborsOf>
[[nodiscard]] constexpr std::optional<barrier> plan_barrier(const resource_use& use,
                                                            StateOf&& state_of,
                                                            NeighborsOf&& neighbors_of)
{
    access_state& state = state_of(use.resource);
    if (use.discards) {
        state.layout = vk::ImageLayout::eUndefined;
    }
    vk::AccessFlags2 neighbor_writes;
    if (state.layout == vk::ImageLayout::eUndefined) {
        // It starts over, so whoever had the memory before has to be done with it
        for (const resource_ref& neighbor : neighbors_of(use.resource)) {
            const access_state& other = state_of(neighbor);
            state.stages |= other.stages;
            neighbor_writes |= other.access & write_mask;
        }
    }
    return advance(state, use.state).transform([&](const access_state& before) {
        return barrier{use.resource, before, use.state, neighbor_writes};
    });
}

/// @brief The barriers of a frame.
class barrier_plan
{
public:
    /// @param uses What each stage does with its resources
    /// @param order From order_stages
    /// @param needed_writes From find_needed_writes. Stages without any are left out.
    /// @param state_of See plan_barrier. The states move on to the end of the frame.
    template <typename StateOf, typename NeighborsOf>
    constexpr barrier_plan(std::span<const std::vector<resource_use>> uses,
                           std::span<const std::size_t> order,
                           std::span<const std::uint32_t> needed_writes, StateOf&& state_of,
                           NeighborsOf&& neighbors_of)
    {
        barriers_.reserve(
            std::ranges::fold_left(uses | std::views::transform(&std::vector<resource_use>::size),
                                   std::size_t{0}, std::plus{}));
        ends_.reserve(order.size());
        for (const std::size_t stage : order) {
            if (needed_writes[stage] != 0) {
                for (const resource_use& use : uses[stage]) {
                    if (const auto b = plan_barrier(use, state_of, neighbors_of)) {
                        barriers_.push_back(*b);
                    }
                }
            }
            ends_.push_back(barriers_.size());
        }
    }

    /// @brief What comes in front of a stage.
    /// @param position In the order
    [[nodiscard]] constexpr std::span<const barrier> before(std::size_t position) const
    {
        const std::size_t first = position == 0 ? 0 : ends_[position - 1];
        return std::span{barriers_}.subspan(first, ends_[position] - first);
    }

private:
    std::vector<barrier> barriers_; // In the order of the stages
    std::vector<std::size_t> ends_; // One for each stage
};

} // namespace gdemo
