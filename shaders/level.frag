// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#version 450
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_GOOGLE_include_directive : require
#include "level.glsl"
#include "srgb.glsl"
#include "surface.glsl"

layout(location = 0) out vec4 out_color; // Premultiplied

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
    const vec3 uv = vec3(st.xy * 0.5 + 0.5, st.z);
    return textureLod(albedo[nonuniformEXT(in_texture_index)], uv, 0.0).rgb;
}

// Makes what gives off light brighter than white. The textures end at white, so this stretches the
// bright texels the most, and leaves the dark ones, such as the crust on lava, as they are.
vec3 glowing(vec3 c)
{
    return c * (1.0 + in_glow * max(c.r, max(c.g, c.b)));
}

void main()
{
    if (in_kind == kind_sky) {
        out_color = vec4(glowing(to_linear(sample_sky(sky_rotation * in_view_dir))), 1.0);
        return;
    }

    vec4 tex = sample_albedo();
    if (in_kind == kind_opaque) {
        out_color = vec4(glowing(to_linear(tex.rgb * light())), 1.0);
        return;
    }

    if (tex.a < 1.0 / 255.0) {
        discard; // A hole, which must not end up in the depth buffer
    }
    const float alpha = tex.a * in_color.a;
    out_color = vec4(glowing(to_linear(tex.rgb / tex.a * light())) * alpha, alpha);
}
