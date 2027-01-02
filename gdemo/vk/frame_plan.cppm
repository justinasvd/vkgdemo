// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

/// @brief What the render graph decides, apart from Vulkan: the order of the stages, which of them
/// a frame needs, and which images can share memory.
/// @details All of it works at compile time, and that is where tests/frame_plan.cppm checks it.
export module gdemo:frame_plan;

import std;

namespace gdemo
{

/// @brief What a stage finds in an image that it is about to write.
export enum class load_op {
    discard, // Nothing in particular, for stages that cover all of it
    clear,   // The clear color, or the farthest depth
    load,    // What the previous writer has left there
};

enum class resource_kind { image, buffer, texture };

/// @brief A version of any kind of resource. Zero is what it holds before any stage has written it.
struct resource_ref {
    resource_kind kind;
    std::uint32_t index;
    std::uint32_t version = 0;

    auto operator<=>(const resource_ref&) const = default;

    [[nodiscard]] constexpr bool is_same_resource(const resource_ref& rhs) const noexcept
    {
        return kind == rhs.kind && index == rhs.index;
    }
};

struct resource_write {
    resource_ref target; // The version that gets replaced by the next one
    load_op load;
};

/// @brief What a stage has to do with the resources of the graph.
struct stage_io {
    std::vector<resource_ref> reads;
    std::vector<resource_write> writes; // At most 32
};

/// @brief Why stages can't be ordered.
struct order_error {
    enum class reason {
        written_twice,   // `stage` and `other` write the same version
        used_twice,      // By `stage`
        unknown_version, // That `stage` uses
        reads_nothing,   // `stage` reads what nothing has written
        loads_nothing,   // `stage` loads what nothing has written
        cycle,
    } why;
    std::size_t stage = 0;
    std::size_t other = 0;
    resource_ref resource{};
    std::vector<std::size_t> cycle{}; // The stages that are left, and form at least one
};

/// @brief Sorts the stages with Kahn's algorithm.
/// @param has_contents Tells whether there is something in version 0 of a resource
/// @return Indices into `stages` in execution order
[[nodiscard]] constexpr std::expected<std::vector<std::size_t>, order_error> order_stages(
    std::span<const stage_io> stages, std::predicate<const resource_ref&> auto has_contents)
{
    using enum order_error::reason;

    // The stage that replaces each version
    std::vector<std::pair<resource_ref, std::size_t>> writers;
    for (std::size_t s = 0; s != stages.size(); ++s) {
        for (const resource_write& write : stages[s].writes) {
            writers.emplace_back(write.target, s);
        }
    }
    static constexpr auto target = &std::pair<resource_ref, std::size_t>::first;
    std::ranges::sort(writers);
    if (const auto it = std::ranges::adjacent_find(writers, {}, target); it != writers.end()) {
        const std::size_t first = it->second;
        const std::size_t second = std::next(it)->second;
        return std::unexpected{
            order_error{first == second ? used_twice : written_twice, first, second, it->first}};
    }
    const auto writer_of = [&](const resource_ref& r) -> std::optional<std::size_t> {
        const auto it = std::ranges::lower_bound(writers, r, {}, target);
        return it != writers.end() && it->first == r ? std::optional{it->second} : std::nullopt;
    };

    std::vector<std::vector<std::size_t>> edges(stages.size());
    std::vector<std::size_t> indegree(stages.size(), 0);
    const auto add_edge = [&](std::size_t from, std::size_t to) {
        edges[from].push_back(to);
        ++indegree[to];
    };
    for (std::size_t s = 0; s != stages.size(); ++s) {
        // Whoever uses a version comes after the stage that has made it
        const auto add_producer = [&](const resource_ref& r,
                                      order_error::reason if_empty) -> std::optional<order_error> {
            if (r.version == 0) {
                return has_contents(r) ? std::nullopt
                                       : std::optional{order_error{if_empty, s, s, r}};
            }
            const auto producer = writer_of({r.kind, r.index, r.version - 1});
            if (!producer) {
                return order_error{unknown_version, s, s, r};
            }
            if (*producer == s) {
                return order_error{used_twice, s, s, r};
            }
            add_edge(*producer, s);
            return std::nullopt;
        };

        for (const auto& [replaced, load] : stages[s].writes) {
            if (replaced.version == 0 && load != load_op::load) {
                continue;
            }
            if (auto error = add_producer(replaced, loads_nothing)) {
                return std::unexpected{*std::move(error)};
            }
        }
        for (const resource_ref& r : stages[s].reads) {
            if (auto error = add_producer(r, reads_nothing)) {
                return std::unexpected{*std::move(error)};
            }
            // The next version overwrites this one, so it has to wait for the readers
            if (const auto next = writer_of(r)) {
                if (*next == s) {
                    return std::unexpected{order_error{used_twice, s, s, r}};
                }
                add_edge(s, *next);
            }
        }
    }

    // Start with the stages that depend on no others
    std::vector<std::size_t> order;
    order.reserve(stages.size());
    for (std::size_t s = 0; s != stages.size(); ++s) {
        if (indegree[s] == 0) {
            order.push_back(s);
        }
    }
    for (std::size_t i = 0; i != order.size(); ++i) {
        for (const std::size_t next : edges[order[i]]) {
            if (--indegree[next] == 0) {
                order.push_back(next);
            }
        }
    }
    if (order.size() != stages.size()) {
        order_error error{.why = cycle};
        for (std::size_t s = 0; s != stages.size(); ++s) {
            if (indegree[s] != 0) {
                error.cycle.push_back(s);
            }
        }
        return std::unexpected{std::move(error)};
    }
    return order;
}

/// @brief Finds out what a frame has to do, by going back from what it shows.
/// @param order From order_stages
/// @param is_enabled Called with the index of a stage. What another one would have written keeps
/// what it holds.
/// @param is_read Called with the index of a stage, and that of one of its reads
/// @param is_shown Tells whether the last version of a resource is what the frame is there for
/// @return For each stage a bit for each of its writes, which tells whether anyone needs the
/// result. A stage without any can be left out.
[[nodiscard]] constexpr std::vector<std::uint32_t> find_needed_writes(
    std::span<const stage_io> stages, std::span<const std::size_t> order,
    std::predicate<std::size_t> auto is_enabled,
    std::predicate<std::size_t, std::size_t> auto is_read,
    std::predicate<const resource_ref&> auto is_shown)
{
    std::vector<std::uint32_t> res(stages.size(), 0);
    // At the current point of the frame, later stages depend on what is in these
    std::vector<resource_ref> needed;
    const auto find = [&](const resource_ref& r) {
        return std::ranges::find_if(needed,
                                    [&](const resource_ref& n) { return n.is_same_resource(r); });
    };
    const auto need = [&](const resource_ref& r) {
        if (find(r) == needed.end()) {
            needed.push_back(r);
        }
    };
    for (const stage_io& stage : stages) {
        for (const resource_write& write : stage.writes) {
            if (is_shown(write.target)) {
                need(write.target);
            }
        }
    }

    for (const std::size_t s : std::views::reverse(order)) {
        const stage_io& stage = stages[s];
        for (std::size_t i = 0; i != stage.writes.size(); ++i) {
            if (find(stage.writes[i].target) != needed.end()) {
                res[s] |= 1u << i;
            }
        }
        if (res[s] == 0 || !is_enabled(s)) {
            res[s] = 0;
            continue;
        }
        for (const auto& [target, load] : stage.writes) {
            if (load == load_op::load) {
                need(target);
            } else if (const auto it = find(target); it != needed.end()) {
                needed.erase(it); // Whatever was there before gets covered
            }
        }
        for (std::size_t i = 0; i != stage.reads.size(); ++i) {
            if (is_read(s, i)) {
                need(stage.reads[i]);
            }
        }
    }
    return res;
}

/// @brief From the first stage that uses a resource to the last one, as positions in the order.
struct lifetime {
    std::size_t first = 0;
    std::size_t last = 0;

    [[nodiscard]] constexpr bool overlaps(const lifetime& rhs) const noexcept
    {
        return first <= rhs.last && rhs.first <= last;
    }
};

/// @param order From order_stages
/// @param resource Of any version
/// @details Stages count even if they are left out of some frames.
[[nodiscard]] constexpr lifetime find_lifetime(std::span<const stage_io> stages,
                                               std::span<const std::size_t> order,
                                               const resource_ref& resource)
{
    const auto is_user = [&](std::size_t s) {
        const auto is_it = [&](const resource_ref& r) { return r.is_same_resource(resource); };
        return std::ranges::any_of(stages[s].reads, is_it) ||
               std::ranges::any_of(stages[s].writes, is_it, &resource_write::target);
    };
    const auto first = std::ranges::find_if(order, is_user);
    if (first == order.end()) {
        return {};
    }
    const auto last = std::ranges::find_last_if(order, is_user).begin();
    return {static_cast<std::size_t>(first - order.begin()),
            static_cast<std::size_t>(last - order.begin())};
}

/// @brief Something that needs memory, but only for a part of the frame.
struct memory_block {
    std::uint64_t size = 0;
    std::uint64_t alignment = 1; // A power of two
    lifetime used;
};

struct memory_layout {
    std::vector<std::uint64_t> offsets; // One for each block
    std::uint64_t size = 0;
};

/// @brief Finds a place for each block, which only shares memory with blocks that are used at other
/// times.
[[nodiscard]] constexpr memory_layout share_memory(std::span<const memory_block> blocks)
{
    memory_layout res{.offsets = std::vector<std::uint64_t>(blocks.size(), 0)};

    // The big ones go first, and the small ones fill the gaps
    std::vector<std::size_t> order(blocks.size());
    std::ranges::iota(order, std::size_t{0});
    std::ranges::sort(order, [&](std::size_t lhs, std::size_t rhs) {
        return std::tuple{blocks[rhs].size, lhs} < std::tuple{blocks[lhs].size, rhs};
    });

    std::vector<std::pair<std::uint64_t, std::uint64_t>> taken; // Begin and end
    for (const auto [i, block] : std::views::enumerate(order)) {
        const memory_block& b = blocks[block];
        taken.clear();
        for (const std::size_t other : order | std::views::take(i)) {
            if (blocks[other].used.overlaps(b.used)) {
                taken.emplace_back(res.offsets[other], res.offsets[other] + blocks[other].size);
            }
        }
        std::ranges::sort(taken);

        std::uint64_t offset = 0;
        for (const auto& [begin, end] : taken) {
            if (offset + b.size <= begin) {
                break;
            }
            offset = std::max(offset, (end + b.alignment - 1) & ~(b.alignment - 1));
        }
        res.offsets[block] = offset;
        res.size = std::max(res.size, offset + b.size);
    }
    return res;
}

} // namespace gdemo
