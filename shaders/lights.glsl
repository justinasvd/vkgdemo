// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

// The lights of the level, for shaders that include frame.glsl

// Mirrors gpu_light in lighting.cppm
struct light_source {
    vec3 position;
    float reach;
    vec3 color; // For math on sRGB values
    uint style; // no_light_style if it doesn't have one
    vec3 direction; // Of a spotlight
    float cos_cone; // -1 for all around
    vec2 shadow_origin; // In texels. The sides are in two rows of three.
    float shadow_size;  // Of one side
    float shadow_reach; // The farthest depth
};
layout(set = 0, binding = 3, std430) readonly buffer light_list
{
    light_source lights[];
};

// Mirrors grid_header in lighting.cppm
layout(set = 0, binding = 4, std430) readonly buffer light_grid
{
    vec3 grid_origin;
    float cell_size;
    uvec3 grid_size;
    // For each cell, where its list starts, and how long it is in the upper 8 bits. Then come the
    // lists, with indices into `lights`.
    uint grid[];
};

layout(set = 0, binding = 5) uniform sampler2DShadow shadow_maps;

const uint no_light_style = ~0u;

// Returns how much of the light gets through to a point, 0 to 1
float unshadowed_share(light_source l, vec3 point, vec3 normal)
{
    // Mirrors shadow_maps
    const float border = 3.0;
    const float reach_per_near_plane = 64.0;

    vec3 v = point - l.position;
    const vec3 a = abs(v);
    const float half_size = 0.5 * l.shadow_size - border;
    const float texel_size = max(a.x, max(a.y, a.z)) / half_size;

    // Filtering reaches the texels next to the point, and a slanted surface has another depth
    // there. So move away from it, the more the flatter the light falls in.
    const float facing = dot(v, normal) / length(v);
    v += normal * (0.3 + texel_size * 2.5 * sqrt(max(1.0 - facing * facing, 0.0)));

    // Right, down and forward for the side that the point is on
    const vec3 b = abs(v);
    vec2 side;
    if (b.x >= b.y && b.x >= b.z) {
        v = v.yzx;
        side.x = 0.0;
    } else if (b.y >= b.z) {
        v = v.zxy;
        side.x = 1.0;
    } else {
        side.x = 2.0;
    }
    side.y = v.z < 0.0 ? 1.0 : 0.0;
    if (v.z < 0.0) {
        v.xy = v.yx;
    }

    const float depth = abs(v.z);
    const float far = l.shadow_reach;
    const float near = far / reach_per_near_plane;
    const float z = far / (far - near) * (1.0 - near / max(depth, near));
    const vec2 texel = l.shadow_origin + (side + 0.5) * l.shadow_size + v.xy / depth * half_size;

    // Each of them is the average of four comparisons
    const vec2 to_uv = 1.0 / vec2(textureSize(shadow_maps, 0));
    return 0.25 * (textureLod(shadow_maps, vec3((texel + vec2(-0.75, -0.25)) * to_uv, z), 0.0) +
                   textureLod(shadow_maps, vec3((texel + vec2(0.25, -0.75)) * to_uv, z), 0.0) +
                   textureLod(shadow_maps, vec3((texel + vec2(0.75, 0.25)) * to_uv, z), 0.0) +
                   textureLod(shadow_maps, vec3((texel + vec2(-0.25, 0.75)) * to_uv, z), 0.0));
}

// Returns the light that arrives at a surface directly. Several lights together can be brighter
// than 1.
vec3 direct_light(vec3 point, vec3 normal)
{
    const ivec3 cell = ivec3(floor((point - grid_origin) / cell_size));
    if (light_mode == lights_baked || any(lessThan(cell, ivec3(0))) ||
        any(greaterThanEqual(cell, ivec3(grid_size)))) {
        return vec3(0.0);
    }
    const uint entry = grid[(cell.z * grid_size.y + cell.y) * grid_size.x + cell.x];
    const uint first = entry & 0xffffffu;
    const uint count = entry >> 24;

    vec3 sum = vec3(0.0);
    for (uint i = first; i != first + count; ++i) {
        const light_source l = lights[grid[i]];
        const bool is_dynamic = l.style == no_light_style;
        if (light_mode == lights_unshadowed && !is_dynamic) {
            continue;
        }

        // Mirrors light::falloff, but for the softer edge of spotlights
        const vec3 to_light = l.position - point;
        const float distance = length(to_light);
        const float facing = dot(to_light, normal) / distance;
        if (distance >= l.reach || facing <= 0.0) {
            continue;
        }
        float strength = (l.reach - distance) / 255.0 * facing;
        if (l.cos_cone > -1.0) {
            strength *= smoothstep(l.cos_cone - 0.03, l.cos_cone + 0.03,
                                   -dot(to_light, l.direction) / distance);
        }
        if (!is_dynamic) {
            strength *= light_styles[l.style / 4][l.style % 4];
        }
        if (strength > 0.0 && light_mode == lights_shadowed) {
            strength *= unshadowed_share(l, point, normal);
        }
        sum += strength * l.color;
    }
    return sum;
}
