// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "level.glsl"

layout(set = 0, binding = 7, std430) readonly buffer level_draws
{
    level_draw draws[];
};
layout(set = 0, binding = 8, std430) readonly buffer model_transforms
{
    mat4 transforms[];
};
layout(set = 0, binding = 9, std430) readonly buffer texture_shifts
{
    texture_shift shifts[];
};

layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec2 in_light_uv;
layout(location = 3) in float in_light_step;
layout(location = 4) in vec3 in_normal;
layout(location = 5) in vec4 in_color;
layout(location = 6) in vec3 in_ambient;
layout(location = 7) in uvec4 in_light_styles;
layout(location = 8) in float in_wave;
layout(location = 9) in float in_glow;

layout(location = 0) out vec2 out_uv;
layout(location = 1) out vec2 out_light_uv;
layout(location = 2) out vec4 out_color;
layout(location = 3) out vec3 out_view_dir;
layout(location = 4) flat out float out_light_step;
layout(location = 5) flat out uvec4 out_light_styles;
layout(location = 6) flat out float out_glow;
layout(location = 7) out vec3 out_normal;
layout(location = 8) flat out uint out_texture_index;
layout(location = 9) flat out uint out_kind;
layout(location = 10) flat out texture_shift out_shift; // Takes up four locations

// Liquids sway sideways. The phase depends on the position, so that vertices which almost coincide
// stay together.
vec3 wave()
{
    const vec3 extent = vec3(4.0, 0.0, 5.0);
    const float phase = dot(in_pos, vec3(0.011, 0.017, 0.013));
    return extent * sin(wave_phase + phase) * in_wave;
}

void main()
{
    const level_draw draw = draws[gl_InstanceIndex];
    const mat4 transform = transforms[draw.model];
    const vec3 pos = (transform * vec4(in_pos + wave(), 1.0)).xyz;
    gl_Position = view_proj * vec4(pos, 1.0);
    gl_ClipDistance[0] = dot(clip_plane, vec4(pos, 1.0));
    out_uv = in_uv;
    out_light_uv = in_light_uv;
    // The shadows need all the lights that it has lost
    out_color = light_mode == lights_shadowed ? vec4(in_ambient, in_color.a) : in_color;
    out_view_dir = pos - eye.xyz;
    out_light_step = in_light_step;
    out_light_styles = in_light_styles;
    out_glow = in_glow * surface_glow;
    out_normal = mat3(transform) * in_normal;
    out_texture_index = draw.texture_index;
    out_kind = draw.kind;
    out_shift = shifts[draw.texture_index];
}
