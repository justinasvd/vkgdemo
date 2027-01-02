// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

// Mirrors frame_uniforms in renderer.cppm

layout(set = 0, binding = 0, std140) uniform frame_uniforms
{
    mat4 view_proj;
    vec4 eye;
    mat3 sky_rotation;
    vec4 light_styles[3]; // Intensities of the 12 styles
    vec4 clip_plane;      // Hides what is behind it
    float wave_phase;
    float near_plane;
    float far_plane;
    float time_step; // In seconds since the last frame; huge if the picture is unrelated to it
    float time;      // In seconds
    uint light_mode; // One of the constants below
    float surface_glow; // How much of the extra light of glowing surfaces is shown
};

// Mirrors light_mode in scene_view.cppm
const uint lights_baked = 0;      // Everything comes from the lightmaps
const uint lights_unshadowed = 1; // The dynamic lights are added
const uint lights_shadowed = 2;   // The static ones are out of the lightmaps, and added as well

// The distance along the view direction, from a value in the depth buffer. It compares to
// gl_Position.w.
float view_depth(float depth)
{
    return near_plane * far_plane / (far_plane - depth * (far_plane - near_plane));
}

// Half the size of the screen, in world units, is the distance along the view direction divided by
// this.
vec2 view_scale()
{
    return vec2(length(vec3(view_proj[0].x, view_proj[1].x, view_proj[2].x)),
                length(vec3(view_proj[0].y, view_proj[1].y, view_proj[2].y)));
}

// The corners of a square, for six vertices
vec2 square_corner(int vertex)
{
    const vec2 corners[6] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
                                   vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
    return corners[vertex % 6];
}
