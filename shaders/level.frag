// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "level.glsl"

layout(set = 0, binding = 1) uniform sampler2DArray lightmaps;
layout(set = 1, binding = 0) uniform sampler2DArray albedo;

layout(location = 0) in vec2 in_uv;
layout(location = 1) in vec2 in_light_uv;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec3 in_view_dir;
layout(location = 4) flat in float in_light_step;
layout(location = 5) flat in uvec4 in_light_styles;

layout(location = 0) out vec4 out_color; // Premultiplied

const uint no_style = 255;

// The level was lit for a display without color management, so the math is done on sRGB values, and
// only the result is made linear.
vec3 to_linear(vec3 c)
{
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), greaterThan(c, vec3(0.04045)));
}

// Samples like a cube map. The layers are top, bottom, left, right, front and back.
vec3 sample_sky(vec3 d)
{
    const vec3 a = abs(d);
    vec3 st;
    if (a.y >= a.x && a.y >= a.z) {
        st = d.y > 0.0 ? vec3(vec2(d.x, -d.z) / a.y, 0.0) : vec3(vec2(d.x, d.z) / a.y, 1.0);
    } else if (a.x >= a.z) {
        st = d.x < 0.0 ? vec3(vec2(-d.z, -d.y) / a.x, 2.0) : vec3(vec2(d.z, -d.y) / a.x, 3.0);
    } else {
        st = d.z < 0.0 ? vec3(vec2(d.x, -d.y) / a.z, 4.0) : vec3(vec2(-d.x, -d.y) / a.z, 5.0);
    }
    // Derivatives are wrong where two sides meet
    return textureLod(albedo, vec3(st.xy * 0.5 + 0.5, st.z), 0.0).rgb;
}

vec3 light()
{
    if (in_light_styles[0] == no_style) {
        return in_color.rgb;
    }
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 4 && in_light_styles[i] != no_style; ++i) {
        const uint style = in_light_styles[i];
        const vec2 uv = in_light_uv + vec2(float(i) * in_light_step, 0.0);
        sum += textureLod(lightmaps, vec3(uv, 0.0), 0.0).rgb * light_styles[style / 4][style % 4];
    }
    return min(sum, vec3(1.0));
}

vec4 sample_albedo()
{
    const float two_pi = 6.28318530718;
    vec2 uv = in_uv + scroll;
    uv.x -= sway.x * cos(two_pi * uv.y + sway_phase.x);
    uv.y -= sway.y * cos(two_pi * uv.x + sway_phase.y);
    if (flow == vec2(0.0)) {
        return texture(albedo, vec3(uv, 0.0));
    }
    return 0.5 * (texture(albedo, vec3(uv.x + flow.x, uv.y, 0.0)) +
                  texture(albedo, vec3(uv.x, uv.y + flow.y, 0.0)));
}

void main()
{
    if (kind == kind_sky) {
        out_color = vec4(to_linear(sample_sky(sky_rotation * in_view_dir)), 1.0);
        return;
    }

    vec4 tex = sample_albedo();
    if (kind == kind_opaque) {
        out_color = vec4(to_linear(tex.rgb * light()), 1.0);
        return;
    }

    if (tex.a < 1.0 / 255.0) {
        discard; // A hole, which must not end up in the depth buffer
    }
    const float alpha = tex.a * in_color.a;
    out_color = vec4(to_linear(tex.rgb / tex.a * light()) * alpha, alpha);
}
