// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450

// Draws one side of a shadow map. Only the depth counts, so there is no fragment shader.

layout(push_constant) uniform shadow_constants
{
    mat4 transform;
};

layout(location = 0) in vec3 in_pos;

void main()
{
    gl_Position = transform * vec4(in_pos, 1.0);
}
