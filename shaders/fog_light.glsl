// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

// Mirrors level_effects::fog_light
struct fog_light {
    vec3 position;
    float radius;
    vec3 color; // Linear
};

layout(set = 0, binding = 1, std430) readonly buffer fog_light_list
{
    fog_light fog_lights[];
};
