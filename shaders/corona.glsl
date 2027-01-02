// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

// Mirrors level_effects::corona
struct corona {
    vec3 position;
    uint model;
    vec3 color; // Linear
    float fade_time;
    float min_radius; // Up to min_distance
    float max_radius; // From max_distance on
    float min_distance;
    float max_distance;
    float max_visible_distance;
};

layout(set = 0, binding = 1, std430) readonly buffer corona_list
{
    corona coronas[];
};
