// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_GOOGLE_include_directive : require
#include "frame.glsl"
#include "bolt.glsl"

// Makes up the path of a bolt, and draws a ribbon along it that faces the viewer.

layout(set = 0, binding = 2) uniform sampler2D depth;

layout(location = 0) out float out_across; // From the middle of the ribbon, in world units
layout(location = 1) out float out_radius; // Of the bright core
layout(location = 2) out float out_strength;
layout(location = 3) out float out_along; // In world units
layout(location = 4) flat out uint out_index;

// Mirrored by bolts.cppm
const int trunk_segments = 48;
const int branch_segments = 12;

// Two random numbers from -1 to 1
vec2 random(uint seed, uint path, uint shape, uint i)
{
    // PCG3D by Mark Jarzynski and Marc Olano
    uvec3 v = uvec3(seed << 16 | path, shape, i) * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    return vec2(v.xy >> 8) / float(0x7fffff) - 1.0;
}

// How far a path is from the straight line at `t`, which is 0 to 1. It is 1 at most.
vec2 wander(bolt b, uint path, float t, int first_cells, int octaves)
{
    // The large bends drift, and the small ones are new with each strike
    const float drift = time * 2.5;
    const uint drift_step = uint(drift);

    vec2 sum = vec2(0.0);
    float scale = 0.5;
    int cells = first_cells;
    for (int octave = 0; octave != octaves; ++octave) {
        const float x = t * float(cells);
        const uint i = uint(min(int(x), cells - 1));
        const uint joint = uint(octave) << 8 | i;
        vec2 p;
        if (path == 0 && octave < 2) {
            p = mix(mix(random(b.seed, path, drift_step, joint),
                        random(b.seed, path, drift_step, joint + 1), x - float(i)),
                    mix(random(b.seed, path, drift_step + 1, joint),
                        random(b.seed, path, drift_step + 1, joint + 1), x - float(i)),
                    smoothstep(0.0, 1.0, fract(drift)));
        } else {
            p = mix(random(b.seed, path, b.strike, joint),
                    random(b.seed, path, b.strike, joint + 1), x - float(i));
        }
        sum += scale * p;
        scale *= 0.5;
        cells *= 2;
    }
    return sum;
}

// Two directions at right angles to `d`
mat2x3 normals(vec3 d)
{
    const vec3 a = normalize(cross(d, abs(d.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
    return mat2x3(a, cross(a, d));
}

vec3 trunk(bolt b, float t)
{
    const float held = sqrt(max(4.0 * t * (1.0 - t), 0.0)); // At both ends
    return mix(b.from, b.to, t) +
           normals(normalize(b.to - b.from)) * wander(b, 0, t, 3, 5) * b.stray * held;
}

vec3 branch(bolt b, uint path, float t)
{
    const vec2 place = random(b.seed, path, b.strike, 1000) * 0.5 + 0.5;
    const vec2 shape = random(b.seed, path, b.strike, 1001);

    // It leaves at one of the joints
    const float start = floor(mix(0.05, 0.85, place.x) * float(trunk_segments)) /
                        float(trunk_segments);
    // Bolts can be in glass tubes, and have to stay there
    const vec3 axis = normalize(b.to - b.from);
    const float angle = 6.28318530718 * place.y;
    const vec3 aside = normals(axis) * vec2(cos(angle), sin(angle)) * b.stray * 0.8;
    const vec3 reach = axis * b.stray * (1.1 + 0.9 * shape.x) + aside * (0.65 + 0.35 * shape.y);
    const float size = length(reach);
    const vec3 direction = reach / size;
    return trunk(b, start) +
           direction * size * t + normals(direction) * wander(b, path, t, 3, 3) * size * 0.35 *
                                      min(3.0 * t, 1.0);
}

vec3 path_point(bolt b, uint path, int joint)
{
    if (b.stray == 0.0) {
        return mix(b.from, b.to, float(joint));
    }
    return path == 0 ? trunk(b, float(joint) / float(trunk_segments))
                     : branch(b, path, float(joint) / float(branch_segments));
}

void main()
{
    const bolt b = bolts[gl_InstanceIndex];
    const vec2 corner = square_corner(gl_VertexIndex);

    int joint = gl_VertexIndex / 6;
    uint path = 0;
    int last = b.stray == 0.0 ? 1 : trunk_segments;
    if (joint >= trunk_segments) {
        joint -= trunk_segments;
        path = 1 + uint(joint / branch_segments);
        joint %= branch_segments;
        last = branch_segments;
    }
    joint += corner.x > 0.0 ? 1 : 0;

    // The ends of adjacent segments have to meet, so they share the direction between the two
    const vec3 position = path_point(b, path, joint);
    const vec3 before = path_point(b, path, max(joint - 1, 0));
    const vec3 after = path_point(b, path, min(joint + 1, last));
    const vec3 across = cross(after - before, position - eye.xyz);
    vec3 side = across / max(length(across), 1e-6);

    // Mirrors change which way a triangle turns
    const mat4 rows = transpose(view_proj);
    if (dot(cross(rows[0].xyz, rows[1].xyz), rows[3].xyz) > 0.0) {
        side = -side;
    }

    out_strength = b.brightness;
    out_radius = b.radius;
    if (path != 0) {
        // Not all of them are there all the time
        const float taper = 1.0 - float(joint) / float(last);
        out_strength *= random(b.seed, path, b.strike, 1002).x > -0.3 ? 0.5 * taper : 0.0;
        out_radius *= 0.6;
    }

    // From afar it would be thinner than a pixel. It gets dimmer instead.
    const float pixel = max((view_proj * vec4(position, 1.0)).w, near_plane) * 2.0 /
                        (view_scale().y * float(textureSize(depth, 0).y));
    const float min_radius = 0.6 * pixel;
    if (out_radius < min_radius) {
        out_strength *= out_radius / min_radius;
        out_radius = min_radius;
    }

    const float half_width = 3.0 * out_radius;
    out_across = corner.y * half_width;
    out_along = distance(b.from, position);
    out_index = gl_InstanceIndex;
    const vec3 place = position + side * out_across;
    gl_Position = view_proj * vec4(place, 1.0);
    gl_ClipDistance[0] = dot(clip_plane, vec4(place, 1.0));
    if (out_strength == 0.0) {
        gl_Position = vec4(0.0, 0.0, 0.0, 1.0); // Nothing to draw
    }
}
