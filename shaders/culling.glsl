// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

// Finds out which faces of the level a camera may see

#include "level.glsl"

// Mirrors gpu_face in level_geometry.cppm. Lengths are in the space of the model.
struct level_face {
    vec3 min;
    uint first_index;
    vec3 max;
    uint index_count;
    vec3 normal;
    float tilt; // How far the normals of the triangles may be off
    vec3 point; // On the plane, or a bit behind it if the face isn't quite flat
    uint draw;
};
// VkDrawIndexedIndirectCommand
struct draw_command {
    uint index_count;
    uint instance_count;
    uint first_index;
    int vertex_offset;
    uint draw;
};

// First the opaque ones, and then the translucent ones, in the order of their draws
layout(set = 0, binding = 1, std430) readonly buffer level_faces
{
    level_face faces[];
};
layout(set = 0, binding = 2, std430) readonly buffer level_draws
{
    level_draw draws[];
};
layout(set = 0, binding = 3, std430) readonly buffer model_transforms
{
    mat4 transforms[];
};
layout(set = 0, binding = 4, std430) readonly buffer level_indices
{
    uint indices[];
};
// The draw calls for opaque faces start out without any indices
layout(set = 0, binding = 5, std430) buffer draw_commands
{
    draw_command commands[];
};
// Every draw call has the same place in here as in `indices`
layout(set = 0, binding = 6, std430) writeonly buffer visible_indices
{
    uint out_indices[];
};
// Before the early pass, whether an opaque face was visible in the last frame. Before the late
// pass, whether the early pass has drawn it.
layout(set = 0, binding = 7, std430) buffer face_visibility
{
    uint visibility[];
};

// Mirrors culling_constants in level_view.cppm
layout(push_constant) uniform culling_constants
{
    vec4 area; // The part of the picture that matters, in normalized device coordinates
    uint opaque_face_count;
    uint opaque_draw_count;
    uint translucent_count; // In this frame
};

struct screen_box {
    vec3 min;
    vec3 max;
};

// Returns whether any of a face may be in view, apart from what is in front of it
bool is_in_view(level_face face, out screen_box box)
{
    const mat4 transform = transforms[draws[face.draw].model];

    const vec3 to_eye = eye.xyz - (transform * vec4(face.point, 1.0)).xyz;
    const float slack = 0.05 + face.tilt * (length(to_eye) + distance(face.min, face.max));
    if (dot(mat3(transform) * face.normal, to_eye) < -slack) {
        return false; // Turned away
    }

    box = screen_box(vec3(1.0), vec3(-1.0));
    bool is_cut = false; // By the near plane
    uint beyond = ~0u;   // A bit for each plane that has all of the corners behind it
    for (uint i = 0; i != 8; ++i) {
        const vec3 corner = mix(face.min, face.max, bvec3(i & 1, i & 2, i & 4));
        const vec4 world = transform * vec4(corner, 1.0);
        const vec4 p = view_proj * world;
        beyond &= uint(p.x < area.x * p.w) << 0 | uint(p.y < area.y * p.w) << 1 |
                  uint(p.x > area.z * p.w) << 2 | uint(p.y > area.w * p.w) << 3 |
                  uint(p.z < 0.0) << 4 | uint(p.z > p.w) << 5 |
                  uint(dot(clip_plane, world) < 0.0) << 6;
        if (p.z <= 0.0 || p.w <= 0.0) {
            is_cut = true;
            continue;
        }
        box.min = min(box.min, p.xyz / p.w);
        box.max = max(box.max, p.xyz / p.w);
    }
    if (is_cut) {
        box = screen_box(vec3(-1.0, -1.0, 0.0), vec3(1.0));
    }
    return beyond == 0;
}

// Adds the indices of an opaque face to its draw call
void draw(level_face face)
{
    const uint first = commands[face.draw].first_index +
                       atomicAdd(commands[face.draw].index_count, face.index_count);
    for (uint i = 0; i != face.index_count; ++i) {
        out_indices[first + i] = indices[face.first_index + i];
    }
}
