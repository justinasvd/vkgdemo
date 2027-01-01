// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:level_solids;

import std;
import glm;
import :bsp_file;
import :level;

namespace gdemo
{

/// @brief The corners of a convex solid, in no particular order.
export using convex_solid = std::vector<glm::vec3>;

/// @brief The points p with dot(normal, p) <= dist.
struct half_space {
    glm::dvec3 normal;
    double dist;

    [[nodiscard]] double distance(const glm::dvec3& p) const noexcept
    {
        return glm::dot(normal, p) - dist;
    }
};

// In units of the level
static constexpr double on_plane = 0.01;

/// @brief Cuts off the part of a convex polygon that is outside of a half-space.
static void clip(std::vector<glm::dvec3>& polygon, const half_space& by)
{
    std::vector<glm::dvec3> res;
    res.reserve(polygon.size() + 1);
    for (std::size_t i = 0; i != polygon.size(); ++i) {
        const glm::dvec3& a = polygon[i];
        const glm::dvec3& b = polygon[(i + 1) % polygon.size()];
        const double da = by.distance(a);
        const double db = by.distance(b);
        if (da <= on_plane) {
            res.push_back(a);
        }
        if ((da > on_plane && db < -on_plane) || (da < -on_plane && db > on_plane)) {
            res.push_back(glm::mix(a, b, da / (da - db)));
        }
    }
    polygon = std::move(res);
}

/// @brief A square in the boundary of a half-space, which is larger than any level.
[[nodiscard]] static std::vector<glm::dvec3> boundary(const half_space& of)
{
    static constexpr double size = 1 << 17;

    const glm::dvec3 a = glm::abs(of.normal);
    const glm::dvec3 least = a.x <= a.y && a.x <= a.z ? glm::dvec3{1.0, 0.0, 0.0}
                             : a.y <= a.z             ? glm::dvec3{0.0, 1.0, 0.0}
                                                      : glm::dvec3{0.0, 0.0, 1.0};
    const glm::dvec3 u = glm::normalize(glm::cross(of.normal, least)) * size;
    const glm::dvec3 v = glm::cross(of.normal, u);
    const glm::dvec3 center = of.normal * of.dist;
    return {center + u + v, center - u + v, center - u - v, center + u - v};
}

/// @return The corners, or nothing if there is no space in between
[[nodiscard]] static convex_solid intersect(std::span<const half_space> sides)
{
    convex_solid corners;
    for (const auto [i, side] : std::views::enumerate(sides)) {
        std::vector<glm::dvec3> polygon = boundary(side);
        for (const auto [j, other] : std::views::enumerate(sides)) {
            if (i != j) {
                clip(polygon, other);
            }
        }
        for (const glm::dvec3& p : polygon) {
            const glm::vec3 corner{p};
            const auto is_same = [&](const glm::vec3& c) {
                return glm::distance(c, corner) < 2.0f * static_cast<float>(on_plane);
            };
            if (std::ranges::none_of(corners, is_same)) {
                corners.push_back(corner);
            }
        }
    }
    return corners;
}

/// @brief What can't be passed in a part of the level, where it is while at rest.
/// @details This comes from the leafs and not from the faces, because some solids are invisible,
/// and some faces, such as those of water, can be passed.
export [[nodiscard]] std::vector<convex_solid> build_solids(const level& lvl,
                                                            const bsp::model& mdl)
{
    // The outermost leafs have no end, so give them one
    static constexpr double margin = 64.0;
    std::array<half_space, 6> bounds;
    for (int axis = 0; axis != 3; ++axis) {
        glm::dvec3 normal{0.0};
        normal[axis] = 1.0;
        bounds[axis] = {normal, mdl.maxs[axis] + margin};
        bounds[axis + 3] = {-normal, margin - mdl.mins[axis]};
    }

    std::vector<convex_solid> solids;
    std::vector<half_space> sides;
    for (const bsp::leaf& lf : std::span{lvl.leafs}.subspan(mdl.first_leaf, mdl.n_leafs)) {
        if (!lf.is_impassable() || lf.n_sides == 0) {
            continue;
        }
        sides.assign_range(bounds);
        for (const bsp::leaf_side& side :
             std::span{lvl.leaf_sides}.subspan(lf.first_side, lf.n_sides)) {
            const bsp::plane& pl = lvl.planes[side.plane];
            const double sign = side.plane_side != 0 ? -1.0 : 1.0;
            sides.push_back({glm::dvec3{pl.normal} * sign, pl.dist * sign});
        }
        if (convex_solid solid = intersect(sides); solid.size() >= 4) {
            solids.push_back(std::move(solid));
        }
    }
    return solids;
}

} // namespace gdemo
