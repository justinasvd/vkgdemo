// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "frame.glsl"
#include "bolt.glsl"

layout(set = 0, binding = 2) uniform sampler2D depth;

layout(location = 0) in float in_across;
layout(location = 1) in float in_radius;
layout(location = 2) in float in_strength;
layout(location = 3) in float in_along;
layout(location = 4) flat in uint in_index;

layout(location = 0) out vec4 out_color; // Added to the picture

void main()
{
    const bolt b = bolts[in_index];
    const float r = abs(in_across) / in_radius; // Up to 3

    // So hot that the middle is white, whatever the color. Bloom makes the glow around it.
    const float core = exp(-2.5 * r * r);
    const float edge = max(1.0 - r / 3.0, 0.0);
    vec3 color = core * mix(b.color, vec3(1.0), 0.5) * 14.0 + edge * edge * edge * b.color * 1.5;
    if (b.stray == 0.0) {
        // A beam is only visible because of the dust that drifts through it
        const float dust = sin(in_along * 0.11 + time * 1.7) * sin(in_along * 0.043 - time * 1.1);
        color = (core * mix(b.color, vec3(1.0), 0.06) * 6.0 + edge * edge * edge * b.color) *
                (1.0 + 0.25 * dust);
    }

    // It goes into walls softly
    const float softness = 4.0;
    const float in_front =
        view_depth(texelFetch(depth, ivec2(gl_FragCoord.xy), 0).r) - 1.0 / gl_FragCoord.w;
    out_color = vec4(color * in_strength * clamp(in_front / softness + 0.5, 0.0, 1.0), 0.0);
}
