// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "srgb.glsl"

// Adds the bloom, and fits the result into what a display can show.

layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D bloom;

layout(push_constant) uniform tonemap_constants
{
    float exposure;
    float bloom_share;
};

layout(location = 0) in vec2 in_uv;

layout(location = 0) out vec4 out_color; // Linear; the swapchain encodes it

// Leaves everything below the knee alone, so that the textures look as they were painted, and
// squeezes the rest in below 1. Each channel on its own, which turns bright red into orange and then
// yellow, like hot things are.
vec3 tone_map(vec3 c)
{
    const float knee = 0.76;
    const float room = 1.0 - knee;
    return mix(c, 1.0 - room * room / (max(c, knee) + room - knee), greaterThan(c, vec3(knee)));
}

// Interleaved gradient noise by Jorge Jimenez, 0 to 1
float noise(vec2 pixel)
{
    return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

void main()
{
    vec3 color = texelFetch(scene, ivec2(gl_FragCoord.xy), 0).rgb;
    if (bloom_share > 0.0) { // Otherwise there is no bloom image
        color = mix(color, textureLod(bloom, in_uv, 0.0).rgb, bloom_share);
    }
    color = tone_map(color * exposure);

    // The glow is smoother than 8 bits can show. Noise hides the steps.
    const float dither = (noise(gl_FragCoord.xy) - 0.5) / 255.0;
    out_color = vec4(to_linear(max(to_srgb(color) + dither, 0.0)), 1.0);
}
