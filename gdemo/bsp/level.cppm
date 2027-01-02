// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <spdlog/spdlog.h>

export module gdemo:level;

import std;
import glm;
import :bsp_file;
import :entity;
import :mechanism;
import :motion;
import :pose;
import :trigger_volume;

namespace gdemo
{

/// @brief A model and the path that it takes.
export struct mover {
    std::uint32_t model = 0; // Index of a bsp::model
    glm::vec3 origin{};      // What it turns about
    bsp::motion motion;

    // Both tell where the space of the level ends up that the model is in while at rest
    [[nodiscard]] pose at(std::chrono::duration<double> time) const
    {
        return about_origin(motion.at(time));
    }
    [[nodiscard]] pose looped(std::chrono::duration<double> time) const
    {
        return about_origin(motion.looped(time));
    }

private:
    [[nodiscard]] pose about_origin(pose p) const
    {
        p.position += origin - p.orientation * origin;
        return p;
    }
};

/// @brief A model that waits for something to trigger it.
export struct machine {
    mover path;
    std::vector<motion_leg> legs;
};

/// @brief Something other than a machine that was set off, by the name that the level has for it.
export struct signal {
    std::string name;
    std::optional<motion_time> last; // Nothing if it never was
};

/// @brief Notices visitors.
export struct sensor {
    enum class effect {
        hold_open, // For automatic doors
        start,     // Each time that someone comes
        start_once,
    };

    std::vector<trigger_volume> volumes; // Being in one of them is enough
    effect what = effect::start;
    std::vector<std::uint32_t> machines; // Into level::machines
    std::string signal = {};             // Empty if there are only machines
};

/// @brief A switch or a lever.
export struct control {
    glm::vec3 position;
    std::vector<std::uint32_t> machines; // Into level::machines. It is one itself.
};

/// @brief A model that hangs from its joints, and otherwise goes where it is pushed.
export struct hanging_model {
    std::uint32_t model = 0; // Index of a bsp::model
    float mass = 0.0f;       // In kilograms

    // The part of the speed that is lost per second
    float linear_damping = 0.0f;
    float angular_damping = 0.0f;
};

/// @brief A short rope between two models, both ends of which are at the same point at first.
export struct joint {
    glm::vec3 position;
    std::array<std::uint32_t, 2> models; // The second one can be the world
};

/// @brief What the simulation has to know of a level. How it looks is up to level_mesh.
export struct level {
    std::vector<bsp::plane> planes;
    std::vector<bsp::node> nodes;
    std::vector<bsp::leaf> leafs;
    std::vector<bsp::leaf_side> leaf_sides;
    std::vector<bsp::model> models; // The first one is the world, the others can move
    std::vector<mover> movers;      // They never stop

    std::vector<machine> machines;
    std::vector<sensor> sensors;
    std::vector<control> controls;

    std::vector<hanging_model> hanging_models;
    std::vector<joint> joints; // Between the hanging models, and from them to the world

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

/// @return Empty if the property says that there is no trigger
[[nodiscard]] static std::string_view trigger_name(const bsp::entity& ent, std::string_view key)
{
    const std::string_view name = bsp::value(ent, key);
    return bsp::same_name(name, "NULL") || bsp::same_name(name, "<null>") ? std::string_view{}
                                                                          : name;
}

/// @return Nothing if the model can't move
[[nodiscard]] static std::optional<mover> find_path(const bsp::file& file, std::uint32_t model)
{
    const auto it = std::ranges::find(file.motions, model, &bsp::motion::model);
    if (model == 0 || it == file.motions.end()) {
        return std::nullopt;
    }
    return mover{.model = model, .origin = file.models[model].origin, .motion = *it};
}

[[nodiscard]] static std::vector<mover> find_movers(const bsp::file& file)
{
    std::vector<mover> movers;
    for (const bsp::entity& ent : file.entities) {
        // None of the known ones has a trigger
        if (bsp::value(ent, "classname") != "ModelController" ||
            !trigger_name(ent, "TriggerName").empty()) {
            continue;
        }
        auto path = find_path(file, bsp::find_model(file, ent));
        if (path && !std::ranges::contains(movers, path->model, &mover::model)) {
            movers.push_back(*std::move(path));
        }
    }
    spdlog::debug("{} of {} models move on their own", movers.size(), file.models.size() - 1);
    return movers;
}

/// @brief Splits a motion where it has to wait.
[[nodiscard]] static std::vector<motion_leg> split(const mover& path)
{
    const bsp::motion& motion = path.motion;
    const auto at = [&](float time) { return motion.at(motion_time{time}); };
    const auto is_same = [](const pose& a, const pose& b) {
        return glm::distance(a.position, b.position) < 0.1f &&
               std::abs(glm::dot(a.orientation, b.orientation)) > 0.999f;
    };
    static constexpr motion_time min_rest{1.0};

    // A stop right after the beginning has put the model in its place
    float begin = motion.begin_time();
    std::span<const float> stops = motion.stops;
    if (!stops.empty() && stops.front() < begin + 0.05f) {
        begin = stops.front();
        stops = stops.subspan(1);
    }
    const float end = motion.end_time();
    const bool comes_back = is_same(at(begin), at(end));

    std::vector<motion_leg> legs;
    if (!stops.empty()) {
        for (const float stop : stops) {
            legs.push_back({motion_time{begin}, motion_time{stop}, min_rest});
            begin = stop;
        }
        legs.push_back({motion_time{begin}, motion_time{end}, min_rest});
        return legs;
    }

    std::vector<float> times{begin};
    const auto time_of = [](const auto& key) { return key.time; };
    times.append_range(motion.rotations | std::views::transform(time_of));
    times.append_range(motion.translations | std::views::transform(time_of));
    std::ranges::sort(times);

    if (!comes_back) {
        // Something that has turned on its hinges can turn back. Otherwise it has come down for
        // good.
        const float arrival =
            *std::ranges::find_if(times, [&](float time) { return is_same(at(time), at(end)); });
        legs.push_back({motion_time{begin}, motion_time{arrival}, min_rest});
        if (glm::distance(at(begin).position, at(end).position) < 0.1f) {
            legs.push_back({motion_time{arrival}, motion_time{begin}, min_rest});
        }
        return legs;
    }

    // If it pauses at the far end, that is where it is open
    const pose home = at(begin);
    const auto distance = [&](float time) {
        static constexpr float turn_weight = 100.0f; // So that it also works for what only turns
        const pose p = at(time);
        const float cos = std::abs(glm::dot(p.orientation, home.orientation));
        return glm::distance(p.position, home.position) +
               turn_weight * std::acos(std::min(cos, 1.0f));
    };
    const float farthest = std::ranges::max(times | std::views::transform(distance));
    const auto is_far = [&](float time) { return distance(time) > farthest - 0.1f; };
    const float arrival = *std::ranges::find_if(times, is_far);
    const float departure = *std::ranges::find_last_if(times, is_far).begin();
    if (arrival < departure) {
        const motion_time rest{departure - arrival};
        legs.push_back({motion_time{begin}, motion_time{arrival}, std::max(rest, min_rest)});
        begin = departure;
    }
    legs.push_back({motion_time{begin}, motion_time{end}, min_rest});
    return legs;
}

/// @brief What sets off what. The levels name what there is to trigger, but not what triggers it,
/// so these are made up, from what is close to what.
static constexpr std::array<std::pair<std::string_view, std::string_view>, 17> links{{
    {"gateopen", "gate"},
    {"gateopen", "gears"},
    {"gateopen", "wheel1"},
    {"gateclose", "gate"},
    {"gateclose", "gears"},
    {"gateclose", "wheel1"},
    {"switchA", "block1"},
    {"switchB", "block1"},
    {"switchC", "block2"},
    {"switchD", "block2"},
    {"switchF", "block3"},
    {"switchG", "block4"},
    {"switchI", "block4"},
    {"switchH", "block5"},
    {"switchJ", "block5"},
    {"switchK", "lava"},
    {"switchL", "lava"},
}};

/// @brief Finds the models that wait for a trigger, and what triggers them.
static void add_triggers(const bsp::file& file, level& lvl)
{
    struct group {
        std::string_view trigger;
        std::vector<std::uint32_t> machines;
        std::vector<trigger_volume> volumes;
        bool has_effects = false;
    };
    std::vector<group> groups;

    const auto add_machine = [&](group& to, std::uint32_t model) {
        const auto is_model = [model](const machine& m) { return m.path.model == model; };
        auto path = find_path(file, model);
        if (!path || std::ranges::any_of(lvl.machines, is_model) ||
            std::ranges::contains(lvl.movers, model, &mover::model)) {
            return false;
        }
        to.machines.push_back(static_cast<std::uint32_t>(lvl.machines.size()));
        auto legs = split(*path);
        lvl.machines.push_back({.path = *std::move(path), .legs = std::move(legs)});
        return true;
    };

    for (const bsp::entity& ent : file.entities) {
        const std::string_view type = bsp::value(ent, "classname");
        const bool is_door = type == "Door";
        std::string_view trigger;
        if (is_door) {
            trigger = bsp::value(ent, "%name%"); // It only has the radius where it opens
        } else if (type == "ModelTrigger") {
            trigger = trigger_name(ent, "TriggerName");
        } else if (type == "ActivateDoorEntity" || type == "ShapeEntity") {
            trigger = trigger_name(ent, "Trigger");
            if (trigger.empty()) {
                trigger = bsp::value(ent, "Name");
            }
        } else if (type == "EM_Spout" && bsp::burst_length(ent)) {
            trigger = trigger_name(ent, "TriggerName");
        }
        if (trigger.empty()) {
            continue;
        }

        auto it = std::ranges::find(groups, trigger, &group::trigger);
        if (it == groups.end()) {
            it = groups.insert(it, group{.trigger = trigger});
        }
        if (type == "EM_Spout") {
            if (const auto position = bsp::vec3(ent, "Position")) {
                it->volumes.push_back({.mins = *position, .maxs = *position, .reach = 128.0f});
                it->has_effects = true;
            }
            continue;
        }
        const std::uint32_t model = bsp::find_model(file, ent);
        if (!add_machine(*it, model)) {
            continue;
        }
        const glm::vec3 mins = file.models[model].mins;
        const glm::vec3 maxs = file.models[model].maxs;
        it->volumes.push_back({.mins = mins, .maxs = maxs});
        if (trigger == "push") {
            // That is a piston at the bottom of the lava, which throws the bridge up from below.
            // The level doesn't tell what sets it off. In a recording of the original, that happens
            // while the camera is still on its way to the bridge.
            static constexpr float up_to_bridge = 200.0f;
            it->volumes.back().maxs.y += up_to_bridge;
            it->volumes.back().reach = 300.0f;
        }
        if (is_door) {
            // The position is on the ground plan, and has nothing to do with the height
            const auto position = bsp::vec3(ent, "Origin");
            const float radius = bsp::numbers(ent, "Radius").value_or(std::array{0.0f})[0];
            if (position && radius > 0.0f) {
                it->volumes.push_back({.mins{position->x, mins.y, position->z},
                                       .maxs{position->x, maxs.y, position->z},
                                       .reach = radius});
            }
        }
        // The hull of the ship is a model of its own, and nothing else mentions it
        if (bsp::same_name(bsp::value(ent, "Model"), "ship")) {
            add_machine(*it, bsp::find_model(file, {{"Model", "solid"}}));
        }
    }
    std::erase_if(groups, [](const group& g) { return g.volumes.empty(); });

    for (group& g : groups) {
        if (std::ranges::contains(links | std::views::values, g.trigger)) {
            continue;
        }
        if (g.has_effects) {
            lvl.sensors.push_back({.volumes = std::move(g.volumes),
                                   .machines = std::move(g.machines),
                                   .signal = std::string{g.trigger}});
            continue;
        }
        std::vector<std::uint32_t> targets = g.machines;
        for (const std::string_view target : links | std::views::filter([&](const auto& l) {
                                                 return l.first == g.trigger;
                                             }) | std::views::values) {
            if (const auto it = std::ranges::find(groups, target, &group::trigger);
                it != groups.end()) {
                targets.append_range(it->machines);
            }
        }
        const machine& first = lvl.machines[g.machines.front()];
        if (std::ranges::contains(links | std::views::keys, g.trigger)) {
            const trigger_volume& box = g.volumes.front();
            lvl.controls.push_back(
                {.position = 0.5f * (box.mins + box.maxs), .machines = std::move(targets)});
        } else if (first.legs.size() > 1) {
            // Far enough away that the door is open by the time that someone gets there
            g.volumes.front().reach = g.volumes.size() > 1 ? 48.0f : 150.0f;
            lvl.sensors.push_back({.volumes = std::move(g.volumes),
                                   .what = sensor::effect::hold_open,
                                   .machines = std::move(targets)});
        } else {
            // Something to step on
            const auto& [begin, end, rest] = first.legs.front();
            const bool comes_back =
                glm::distance(first.path.at(begin).position, first.path.at(end).position) < 0.1f;
            lvl.sensors.push_back(
                {.volumes = std::move(g.volumes),
                 .what = comes_back ? sensor::effect::start : sensor::effect::start_once,
                 .machines = std::move(targets)});
        }
    }
    spdlog::debug("{} models wait for {} sensors and {} controls", lvl.machines.size(),
                  lvl.sensors.size(), lvl.controls.size());
}

/// @brief Finds the models that hang from joints, which is how the bridge is made.
static void add_hanging_models(const bsp::file& file, level& lvl)
{
    // The joints refer to the objects by name. There is also a scale from units to meters, which is
    // the same everywhere.
    std::map<std::string_view, std::uint32_t> models;
    for (const bsp::entity& ent : file.entities) {
        if (bsp::value(ent, "classname") != "PhysicsObject") {
            continue;
        }
        const auto number = [&](std::string_view key) {
            return bsp::numbers(ent, key).value_or(std::array{0.0f})[0];
        };
        const hanging_model hanging{.model = bsp::find_model(file, ent),
                                    .mass = number("mass"),
                                    .linear_damping = std::max(number("linearDamping"), 0.0f),
                                    .angular_damping = std::max(number("angularDamping"), 0.0f)};
        const std::string_view name = bsp::value(ent, "%name%");
        if (hanging.model == 0 || hanging.mass <= 0.0f ||
            std::ranges::contains(lvl.hanging_models, hanging.model, &hanging_model::model)) {
            spdlog::warn("{} has no mass, or no model of its own", name);
            continue;
        }
        models.emplace(name, hanging.model);
        lvl.hanging_models.push_back(hanging);
    }

    for (const bsp::entity& ent : file.entities) {
        if (bsp::value(ent, "classname") != "PhysicsJoint") {
            continue;
        }
        const auto position = bsp::vec3(ent, "Origin");
        const auto first = models.find(bsp::value(ent, "physicsObject1"));
        const std::string_view other = bsp::value(ent, "physicsObject2"); // None for the world
        const auto second = models.find(other);
        if (!position || first == models.end() || (!other.empty() && second == models.end())) {
            spdlog::warn("{} has nothing to hold together", bsp::value(ent, "%name%"));
            continue;
        }
        lvl.joints.push_back(
            {.position = *position,
             .models = {first->second, second != models.end() ? second->second : 0}});
    }
    spdlog::debug("{} models hang from {} joints", lvl.hanging_models.size(), lvl.joints.size());
}

export [[nodiscard]] level build_level(bsp::file file)
{
    level res{.movers = find_movers(file), .start = find_start(file)};
    add_triggers(file, res);
    add_hanging_models(file, res);
    res.planes = std::move(file.planes);
    res.nodes = std::move(file.nodes);
    res.leafs = std::move(file.leafs);
    res.leaf_sides = std::move(file.leaf_sides);
    res.models = std::move(file.models);
    return res;
}

} // namespace gdemo
