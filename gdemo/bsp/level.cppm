// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <spdlog/spdlog.h>

export module gdemo:level;

import std;
import glm;
import :bsp_file;
import :entity;
import :pose;

namespace gdemo
{

/// @brief What the simulation has to know of a level. How it looks is up to level_mesh.
export struct level {
    std::vector<bsp::plane> planes;
    std::vector<bsp::node> nodes;
    std::vector<bsp::leaf> leafs;
    std::vector<bsp::leaf_side> leaf_sides;
    std::vector<bsp::model> models; // The first one is the world, the others can move

    pose start;
};

[[nodiscard]] static std::optional<glm::vec3> parse_vec3(const bsp::entity& ent,
                                                         std::string_view key)
{
    return bsp::numbers<3>(ent, key).transform(
        [](const auto& v) { return glm::vec3{v[0], v[1], v[2]}; });
}

[[nodiscard]] static pose find_start(const bsp::file& file)
{
    auto it = std::ranges::find(file.entities, "CameraStart1",
                                [](const bsp::entity& ent) { return bsp::value(ent, "%name%"); });
    if (it == file.entities.end()) {
        it = std::ranges::find(file.entities, "CameraStart",
                               [](const bsp::entity& ent) { return bsp::value(ent, "classname"); });
    }
    if (it != file.entities.end()) {
        if (const auto origin = parse_vec3(*it, "origin")) {
            // In degrees: pitch down, and yaw from the X axis
            const glm::vec3 angles = parse_vec3(*it, "angles").value_or(glm::vec3{});
            pose start{.position = *origin};
            start.turn({.yaw = glm::radians(angles.y + 90.0f), .pitch = glm::radians(-angles.x)});
            return start;
        }
    }
    spdlog::warn("The level has no starting camera");
    return {};
}

export [[nodiscard]] level build_level(bsp::file file)
{
    const pose start = find_start(file);
    return {.planes = std::move(file.planes),
            .nodes = std::move(file.nodes),
            .leafs = std::move(file.leafs),
            .leaf_sides = std::move(file.leaf_sides),
            .models = std::move(file.models),
            .start = start};
}

} // namespace gdemo
