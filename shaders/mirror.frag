// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "level.glsl"
#include "surface.glsl"

// The level from the mirrored camera, which has every point of the mirror at the same place on the
// screen
layout(set = 0, binding = 2) uniform sampler2D reflection;

layout(location = 0) out vec4 out_color;

vec3 to_srgb(vec3 c)
{
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055,
               greaterThan(c, vec3(0.0031308)));
}

void main()
{
    // Blended here, because on linear values even a faint texture would hide a dark reflection
    const vec4 tex = sample_albedo() * in_color.a;
    const vec3 behind = to_srgb(texelFetch(reflection, ivec2(gl_FragCoord.xy), 0).rgb);
    out_color = vec4(to_linear(tex.rgb * light() + behind * (1.0 - tex.a)), 1.0);
}
