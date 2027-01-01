// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

// Mirrors frame_uniforms and draw_constants in renderer.cppm

layout(set = 0, binding = 0, std140) uniform frame_uniforms
{
    mat4 view_proj;
    vec4 eye;
    mat3 sky_rotation;
    vec4 light_styles[3]; // Intensities of the 12 styles
    vec4 clip_plane;      // Hides what is behind it
    float wave_phase;
};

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
