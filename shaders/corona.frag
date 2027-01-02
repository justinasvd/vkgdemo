// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "corona.glsl"

layout(push_constant) uniform corona_constants
{
    float brightness;
};

layout(location = 0) in vec2 in_uv;
layout(location = 1) flat in vec3 in_color;
layout(location = 2) flat in uint in_look;

layout(location = 0) out vec4 out_color; // Added to the picture

// The shapes are matched to a video of the original. They go from the middle, r = 0, to the edge,
// r = 1.

// A point with hardly any halo
float lamp(float r)
{
    const float core = 6.0 * exp(-2200.0 * r * r); // Far brighter than white, so it looks white
    const float halo = 0.2 * exp(-150.0 * r * r);
    return core + halo;
}

// A white disc in a wide glow, which breaks up into rays
float sun(float r)
{
    const float angle = atan(in_uv.y, in_uv.x);
    // Whole numbers, or else there is a seam where the angle wraps around
    const float rays = 0.5 + 0.5 * cos(9.0 * angle + 2.0 * sin(5.0 * angle));
    const float disc = 1.5 * exp(-30.0 * r * r);
    const float glow = 0.9 * exp(-5.0 * r * r) * mix(0.75, 1.1, rays);
    return disc + glow;
}

void main()
{
    const float r = length(in_uv);
    const float edge = max(1.0 - r, 0.0);
    const float amount = in_look == look_sun ? sun(r) : lamp(r);
    out_color = vec4(in_color * amount * edge * brightness, 0.0);
}
