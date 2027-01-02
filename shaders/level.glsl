// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#include "frame.glsl"

// Mirrors draw_constants in renderer.cppm

layout(push_constant) uniform draw_constants
{
    mat4 transform;
    // Of the texture
    vec2 sway;
    vec2 sway_phase;
    vec2 scroll;
    vec2 flow;
    uint kind;
};

const uint kind_opaque = 0;
const uint kind_translucent = 1;
const uint kind_sky = 2;
