// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

// Replaces the fragment shader of the Vulkan backend of Dear ImGui, so the interface is given.
// ImGui picks its colors in sRGB, but the swapchain expects linear ones, and encodes them itself.

#version 450

layout(set = 0, binding = 0) uniform texture2D image;
layout(set = 1, binding = 0) uniform sampler image_sampler;

layout(location = 0) in struct {
    vec4 color;
    vec2 uv;
} vertex;

layout(location = 0) out vec4 out_color;

vec3 to_linear(vec3 srgb)
{
    return mix(pow((srgb + 0.055) / 1.055, vec3(2.4)), srgb / 12.92,
               lessThanEqual(srgb, vec3(0.04045)));
}

void main()
{
    out_color = vec4(to_linear(vertex.color.rgb), vertex.color.a) *
                texture(sampler2D(image, image_sampler), vertex.uv);
}
