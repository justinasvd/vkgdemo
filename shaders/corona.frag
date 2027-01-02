// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450

layout(push_constant) uniform corona_constants
{
    float brightness;
};

layout(location = 0) in vec2 in_uv;
layout(location = 1) flat in vec3 in_color;

layout(location = 0) out vec4 out_color; // Added to the picture

void main()
{
    const float r = length(in_uv);
    const float edge = max(1.0 - r, 0.0);

    // Much brighter than white in the middle, which the bloom then spreads
    const float core = 6.0 * exp(-180.0 * r * r);
    const float halo = 0.22 * edge * edge * edge;
    // Six faint rays, like those of an aperture
    const float angle = atan(in_uv.y, in_uv.x);
    const float rays = 0.25 * pow(abs(cos(3.0 * angle + 0.4)), 24.0) * pow(edge, 4.0);

    out_color = vec4(in_color * (core + halo + rays) * brightness, 0.0);
}
