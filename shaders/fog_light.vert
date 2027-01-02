// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "frame.glsl"
#include "fog_light.glsl"

// From the eye, 1 along its view direction
layout(location = 0) noperspective out vec3 out_direction;
layout(location = 1) flat out uint out_index;

void main()
{
    const fog_light l = fog_lights[gl_VertexIndex / 6];
    const vec2 corner = square_corner(gl_VertexIndex);

    // A square around the sphere, or all of the screen from nearby
    const vec4 center = view_proj * vec4(l.position, 1.0);
    const float margin = 1.5; // Off the center of the screen, spheres look stretched
    vec2 place = corner;
    if (center.w > 2.0 * l.radius) {
        const vec2 half_size = margin * l.radius * view_scale();
        place = clamp((center.xy + corner * half_size) / center.w, -1.0, 1.0);
    } else if (center.w < -l.radius) {
        place = vec2(0.0); // Behind the viewer
    }

    const mat3 rows = transpose(mat3(view_proj));
    const vec2 scale = view_scale();
    out_direction = transpose(view_proj)[3].xyz + place.x * rows[0] / (scale.x * scale.x) +
                    place.y * rows[1] / (scale.y * scale.y);
    out_index = gl_VertexIndex / 6;
    gl_Position = vec4(place, 0.0, 1.0); // The fragment shader knows what hides it
}
