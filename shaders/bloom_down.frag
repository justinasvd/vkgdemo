// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450

// Halves the size of an image. This is the filter from "Next Generation Post Processing in Call of
// Duty: Advanced Warfare" by Jorge Jimenez, which doesn't flicker when small highlights move.

layout(set = 0, binding = 0) uniform sampler2D source;

layout(push_constant) uniform bloom_constants
{
    uint is_first;
};

layout(location = 0) in vec2 in_uv;

layout(location = 0) out vec4 out_color;

vec3 tap(float x, float y)
{
    return textureLod(source, in_uv + vec2(x, y) / vec2(textureSize(source, 0)), 0.0).rgb;
}

// Averages a box of four samples. In the first pass, bright ones count less, or else single pixels
// at the edges of highlights would turn into blinking blobs.
vec4 box(vec3 a, vec3 b, vec3 c, vec3 d)
{
    const vec3 average = (a + b + c + d) * 0.25;
    const float luminance = dot(average, vec3(0.2126, 0.7152, 0.0722));
    return vec4(average, 1.0) * (is_first != 0 ? 1.0 / (1.0 + luminance) : 1.0);
}

void main()
{
    const vec3 a = tap(-2.0, -2.0), b = tap(0.0, -2.0), c = tap(2.0, -2.0);
    const vec3 d = tap(-2.0, 0.0), e = tap(0.0, 0.0), f = tap(2.0, 0.0);
    const vec3 g = tap(-2.0, 2.0), h = tap(0.0, 2.0), i = tap(2.0, 2.0);
    const vec3 j = tap(-1.0, -1.0), k = tap(1.0, -1.0), l = tap(-1.0, 1.0), m = tap(1.0, 1.0);

    const vec4 sum = 0.5 * box(j, k, l, m) + 0.125 * (box(a, b, d, e) + box(b, c, e, f) +
                                                      box(d, e, g, h) + box(e, f, h, i));
    out_color = vec4(sum.rgb / sum.a, 1.0);
}
