// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

// Mirrors level_effects::bolt
struct bolt {
    vec3 from;
    float stray; // How far it may get from the straight line; 0 for a laser beam
    vec3 to;
    float radius;
    vec3 color; // Linear
    uint seed;
    uint strike; // Each one takes another path
    float brightness;
};

layout(set = 0, binding = 1, std430) readonly buffer bolt_list
{
    bolt bolts[];
};
