// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#include "frame.glsl"

// Mirrors level_draw in level_geometry.cppm. The index of an instance tells which one it is.
struct level_draw {
    uint model;
    uint texture_index;
    uint kind; // One of the constants below
};

const uint kind_opaque = 0;
const uint kind_translucent = 1;
const uint kind_sky = 2;

// Mirrors the struct of the same name in level_geometry.cppm
struct texture_shift {
    vec2 sway;
    vec2 sway_phase;
    vec2 scroll;
    vec2 flow;
};
