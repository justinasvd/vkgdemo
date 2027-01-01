// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450

// Doubles the size of a blurred image, and blends it with the sharper one of that size.

layout(set = 0, binding = 0) uniform sampler2D source;

layout(location = 0) in vec2 in_uv;

layout(location = 0) out vec4 out_color;

// The share of the blurred image. More makes the glow wider.
const float spread = 0.85;

void main()
{
    // A 3x3 tent, which hides the texels of the small image
    const vec2 texel = 1.0 / vec2(textureSize(source, 0));
    vec3 sum = vec3(0.0);
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            const float weight = float((2 - abs(x)) * (2 - abs(y)));
            sum += weight * textureLod(source, in_uv + vec2(x, y) * texel, 0.0).rgb;
        }
    }
    out_color = vec4(sum / 16.0, spread);
}
