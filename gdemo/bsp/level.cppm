// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <spdlog/spdlog.h>

export module gdemo:level;

import std;
import glm;
import :bsp_file;
import :entity;
import :motion;
import :pose;

namespace gdemo
{

/// @brief A model that always moves, without anything that triggers it.
export struct mover {
    std::uint32_t model = 0; // Index of a bsp::model
    glm::vec3 origin{};      // What it turns about
    bsp::motion motion;

    /// @return Where the space of the level ends up that the model is in while at rest
    [[nodiscard]] pose at(std::chrono::duration<double> time) const
    {
        pose res = motion.at(time);
        res.position += origin - res.orientation * origin;
        return res;
    }
};

/// @brief What the simulation has to know of a level. How it looks is up to level_mesh.
export struct level {
    std::vector<bsp::plane> planes;
    std::vector<bsp::node> nodes;
    std::vector<bsp::leaf> leafs;
    std::vector<bsp::leaf_side> leaf_sides;
    std::vector<bsp::model> models; // The first one is the world, the others can move
    std::vector<mover> movers;

    pose start;
};

[[nodiscard]] static pose find_start(const bsp::file& file)
{
    auto it = std::ranges::find(file.entities, "CameraStart1",
                                [](const bsp::entity& ent) { return bsp::value(ent, "%name%"); });
    if (it == file.entities.end()) {
        it = std::ranges::find(file.entities, "CameraStart",
                               [](const bsp::entity& ent) { return bsp::value(ent, "classname"); });
    }
    if (it != file.entities.end()) {
        if (const auto origin = bsp::vec3(*it, "origin")) {
            // In degrees: pitch down, and yaw from the X axis
            const glm::vec3 angles = bsp::vec3(*it, "angles").value_or(glm::vec3{});
            pose start{.position = *origin};
            start.turn({.yaw = glm::radians(angles.y + 90.0f), .pitch = glm::radians(-angles.x)});
            return start;
        }
    }
    spdlog::warn("The level has no starting camera");
    return {};
}

[[nodiscard]] static std::vector<mover> find_movers(const bsp::file& file)
{
    std::vector<mover> movers;
    for (const bsp::entity& ent : file.entities) {
        // Those with a trigger stay at rest, because there are no triggers yet
        const std::string_view trigger = bsp::value(ent, "TriggerName");
        if (bsp::value(ent, "classname") != "ModelController" ||
            !(trigger.empty() || bsp::same_name(trigger, "NULL"))) {
            continue;
        }
        const std::uint32_t model = bsp::find_model(file, ent);
        const auto it = std::ranges::find(file.motions, model, &bsp::motion::model);
        if (model != 0 && it != file.motions.end() &&
            !std::ranges::contains(movers, model, &mover::model)) {
            movers.push_back(
                {.model = model, .origin = file.models[model].origin, .motion = *it});
        }
    }
    spdlog::debug("{} of {} models move on their own", movers.size(), file.models.size() - 1);
    return movers;
}

export [[nodiscard]] level build_level(bsp::file file)
{
    const pose start = find_start(file);
    std::vector<mover> movers = find_movers(file);
    return {.planes = std::move(file.planes),
            .nodes = std::move(file.nodes),
            .leafs = std::move(file.leafs),
            .leaf_sides = std::move(file.leaf_sides),
            .models = std::move(file.models),
            .movers = std::move(movers),
            .start = start};
}

} // namespace gdemo
