// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "frame.glsl"
#include "corona.glsl"

layout(set = 0, binding = 2, std430) readonly buffer corona_visibility
{
    float visibility[];
};

layout(location = 0) out vec2 out_uv; // -1 to 1
layout(location = 1) flat out vec3 out_color;
layout(location = 2) flat out uint out_look;

void main()
{
    const int i = gl_VertexIndex / 6;
    const corona c = coronas[i];

    // The level has the scale of a bitmap. Judging by a video of the original, that of the sun was
    // larger.
    const float half_bitmap = c.look == look_sun ? 96.0 : 32.0;

    // Glare happens in the eye, so the picture of it hardly shrinks with the distance
    const float radius =
        half_bitmap * mix(c.min_radius, c.max_radius,
                          clamp((distance(c.position, eye.xyz) - c.min_distance) /
                                    max(c.max_distance - c.min_distance, 1.0),
                                0.0, 1.0));
    out_uv = square_corner(gl_VertexIndex);
    out_color = c.color * visibility[i];
    out_look = c.look;

    gl_Position = view_proj * vec4(c.position, 1.0);
    gl_Position.xy += out_uv * radius * view_scale();
    gl_Position.z = 0.0; // What hides the light is known already
    if (visibility[i] == 0.0) {
        gl_Position = vec4(0.0, 0.0, 0.0, 1.0); // Nothing to draw
    }
}
