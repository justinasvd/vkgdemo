// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

// What the fragment shaders of the level share

#include "lights.glsl"

layout(set = 0, binding = 1) uniform sampler2DArray lightmaps;
layout(set = 0, binding = 6) uniform sampler2DArray albedo[];

layout(location = 0) in vec2 in_uv;
layout(location = 1) in vec2 in_light_uv;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec3 in_view_dir;
layout(location = 4) flat in float in_light_step;
layout(location = 5) flat in uvec4 in_light_styles;
layout(location = 6) flat in float in_glow;
layout(location = 7) in vec3 in_normal; // Zero if lights don't matter
layout(location = 8) flat in uint in_texture_index;
layout(location = 9) flat in uint in_kind;
layout(location = 10) flat in texture_shift in_shift;

const uint no_style = 255;

// Returns what the level compiler has found
vec3 baked_light()
{
    if (in_light_styles[0] == no_style) {
        return in_color.rgb;
    }
    // The second one is without the static lights
    const float layer = light_mode == lights_shadowed ? 1.0 : 0.0;
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 4 && in_light_styles[i] != no_style; ++i) {
        const uint style = in_light_styles[i];
        const vec2 uv = in_light_uv + vec2(float(i) * in_light_step, 0.0);
        sum += textureLod(lightmaps, vec3(uv, layer), 0.0).rgb * light_styles[style / 4][style % 4];
    }
    return sum;
}

// The level was lit for a display without color management, so the math is done on sRGB values, and
// only the result is made linear. Several lights together can be brighter than 1.
vec3 light()
{
    vec3 sum = baked_light();
    if (in_normal != vec3(0.0)) {
        sum += direct_light(eye.xyz + in_view_dir, normalize(in_normal));
    }
    return sum;
}

vec4 sample_albedo()
{
    const float two_pi = 6.28318530718;
    vec2 uv = in_uv + in_shift.scroll;
    uv.x -= in_shift.sway.x * cos(two_pi * uv.y + in_shift.sway_phase.x);
    uv.y -= in_shift.sway.y * cos(two_pi * uv.x + in_shift.sway_phase.y);
    // Pixels of several draw calls may be shaded together
    const uint i = in_texture_index;
    const vec2 flow = in_shift.flow;
    if (flow == vec2(0.0)) {
        return texture(albedo[nonuniformEXT(i)], vec3(uv, 0.0));
    }
    return 0.5 * (texture(albedo[nonuniformEXT(i)], vec3(uv.x + flow.x, uv.y, 0.0)) +
                  texture(albedo[nonuniformEXT(i)], vec3(uv.x, uv.y + flow.y, 0.0)));
}
