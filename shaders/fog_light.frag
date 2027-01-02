// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "frame.glsl"
#include "fog_light.glsl"

// A ball of glowing fog, which is the thickest in the middle.

layout(set = 0, binding = 2) uniform sampler2D depth;

layout(location = 0) noperspective in vec3 in_direction;
layout(location = 1) flat in uint in_index;

layout(location = 0) out vec4 out_color; // Added to the picture

// The integral of the thickness, (1 - (distance / radius)^2)^2, from the closest point to the
// middle
float fog_up_to(float t, float peak, float radius)
{
    const float s = t * t / (radius * radius);
    return t * (peak * peak - s * (2.0 / 3.0 * peak - s / 5.0));
}

void main()
{
    const fog_light l = fog_lights[in_index];
    const float stretch = length(in_direction);
    const vec3 direction = in_direction / stretch;

    // Where the view ray enters and leaves the ball, from its closest point to the middle
    const vec3 to_center = l.position - eye.xyz;
    const float closest = dot(to_center, direction);
    const float peak =
        1.0 - (dot(to_center, to_center) - closest * closest) / (l.radius * l.radius);
    if (peak <= 0.0) {
        discard;
    }
    const float half_length = l.radius * sqrt(peak);

    // The fog in a mirror starts behind its surface
    float first = 0.0;
    const float in_front = dot(clip_plane, vec4(eye.xyz, 1.0));
    if (in_front < 0.0) {
        const float approach = dot(clip_plane.xyz, direction);
        if (approach <= 0.0) {
            discard;
        }
        first = -in_front / approach;
    }
    const float last = view_depth(texelFetch(depth, ivec2(gl_FragCoord.xy), 0).r) * stretch;

    const float begin = max(first - closest, -half_length);
    const float end = min(last - closest, half_length);
    if (begin >= end) {
        discard;
    }
    const float amount =
        (fog_up_to(end, peak, l.radius) - fog_up_to(begin, peak, l.radius)) / l.radius;
    out_color = vec4(l.color * amount, 0.0);
}
