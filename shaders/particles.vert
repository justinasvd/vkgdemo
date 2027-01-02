// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "frame.glsl"
#include "particles.glsl"

layout(set = 0, binding = 1, std430) readonly buffer particle_list
{
    particle particles[];
};
layout(set = 0, binding = 2, std430) readonly buffer draw_order
{
    uvec2 order[];
};

layout(location = 0) out vec2 out_uv; // -1 to 1
layout(location = 1) flat out uint out_index;

void main()
{
    out_index = order[gl_VertexIndex / 6].y;
    const particle p = particles[out_index];

    const vec2 corner = square_corner(gl_VertexIndex);
    const float c = cos(p.angle);
    const float s = sin(p.angle);
    out_uv = mat2(c, -s, s, c) * corner; // Turns the picture

    gl_Position = view_proj * vec4(p.position, 1.0);
    gl_Position.xy += corner * p.size * view_scale();
}
