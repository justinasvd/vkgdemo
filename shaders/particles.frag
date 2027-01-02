// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "frame.glsl"
#include "particles.glsl"

layout(set = 0, binding = 1, std430) readonly buffer particle_list
{
    particle particles[];
};
layout(set = 0, binding = 3) uniform sampler2DArray noise; // Two independent channels
layout(set = 0, binding = 4) uniform sampler2D depth;

layout(location = 0) in vec2 in_uv;
layout(location = 1) flat in uint in_index;

layout(location = 0) out vec4 out_color; // Premultiplied. What only shines has no alpha.

vec4 smoke(particle p, float r)
{
    const vec2 uv = in_uv * 0.22 + p.seed * vec2(7.3, 3.1);
    const float n = texture(noise, vec3(uv + 0.06 * p.age, 0.0)).r;
    // The edge frays, and holes open with age
    const float density = smoothstep(0.0, 0.9, (1.0 - r * r) * 1.3 + (n - 0.5) * 1.6 - 0.5 * p.age);
    const float alpha = density * p.opacity * 0.3 * (1.0 - smoothstep(0.5, 1.0, r));
    return vec4(p.color * (0.6 + 0.8 * n), 1.0) * alpha;
}

vec4 flame(particle p)
{
    const vec2 uv = in_uv * vec2(0.3, 0.2) + p.seed * vec2(5.7, 9.1);
    const vec2 n = texture(noise, vec3(uv + vec2(0.0, 0.9 * p.age), 0.0)).rg - 0.5;
    // Narrow at the top, which is at -1, and torn by the noise
    vec2 q = in_uv + vec2(0.9, 0.5) * n * (1.0 - in_uv.y) * 0.8;
    q.x *= 1.5 - 0.5 * in_uv.y;
    const float body = smoothstep(1.0, 0.1, length(q) + 0.5 * n.y);
    const float edge = 1.0 - smoothstep(0.75, 1.0, length(in_uv));
    const float heat = body * edge * p.opacity;
    // From red through orange to a yellow that is too bright for the display
    const vec3 ramp = vec3(1.0, 0.1 + 0.55 * heat, 0.015 + 0.22 * heat * heat);
    return vec4(p.color * ramp * heat * (0.5 + 3.5 * heat), 0.25 * heat);
}

vec4 glow(particle p, float r)
{
    const float edge = max(1.0 - r, 0.0);
    return vec4(p.color * (4.0 * exp(-60.0 * r * r) + 0.2 * edge * edge * edge) * p.opacity, 0.0);
}

vec4 bubble(particle p, float r)
{
    const float inside = 1.0 - smoothstep(0.92, 1.0, r);
    const float rim = pow(min(r, 1.0), 5.0);
    const float highlight = exp(-40.0 * dot(in_uv + 0.42, in_uv + 0.42)) +
                            0.3 * exp(-30.0 * dot(in_uv - 0.5, in_uv - 0.5));
    // Thin films split the light into colors
    const vec3 film = 0.75 + 0.25 * cos(6.0 * (r + in_uv.y * 0.3 + p.seed) + vec3(0.0, 2.1, 4.2));
    const float alpha = 0.03 + 0.35 * rim;
    return vec4(p.color * (film * alpha * 0.8 + 1.5 * highlight), alpha) * inside * p.opacity;
}

void main()
{
    const float r = length(in_uv);
    if (r >= 1.0) {
        discard;
    }
    const particle p = particles[in_index];

    // Fades out where it meets the level, instead of showing a straight cut
    const float behind =
        view_depth(texelFetch(depth, ivec2(gl_FragCoord.xy), 0).r) - 1.0 / gl_FragCoord.w;
    const float fade = clamp(behind / (p.look == look_bubble ? 1.0 : 0.6 * p.size), 0.0, 1.0);
    if (fade == 0.0) {
        discard;
    }

    vec4 color;
    switch (p.look) {
    case look_smoke:
        color = smoke(p, r);
        break;
    case look_flame:
        color = flame(p);
        break;
    case look_bubble:
        color = bubble(p, r);
        break;
    default:
        color = glow(p, r);
        break;
    }
    out_color = color * fade;
}
