// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "level.glsl"

layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec2 in_light_uv;
layout(location = 3) in float in_light_step;
layout(location = 4) in vec4 in_color;
layout(location = 5) in uvec4 in_light_styles;

layout(location = 0) out vec2 out_uv;
layout(location = 1) out vec2 out_light_uv;
layout(location = 2) out vec4 out_color;
layout(location = 3) out vec3 out_view_dir;
layout(location = 4) flat out float out_light_step;
layout(location = 5) flat out uvec4 out_light_styles;

void main()
{
    const vec3 pos = (transform * vec4(in_pos, 1.0)).xyz;
    gl_Position = view_proj * vec4(pos, 1.0);
    out_uv = in_uv;
    out_light_uv = in_light_uv;
    out_color = in_color;
    out_view_dir = pos - eye.xyz;
    out_light_step = in_light_step;
    out_light_styles = in_light_styles;
}
