// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

// What a particle looks like in this frame
struct particle {
    vec3 position;
    float size; // Half of its width
    vec3 color; // Linear
    float opacity;
    float angle; // On the screen
    float age;   // 0 to 1
    float seed;  // 0 to 1, different for each
    uint look;
};

// Mirrors particle_look in level_effects.cppm
const uint look_smoke = 0;
const uint look_flame = 1;
const uint look_glow = 2;
const uint look_bubble = 3;
