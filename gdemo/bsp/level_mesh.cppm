// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <spdlog/spdlog.h>

export module gdemo:level_mesh;

import std;
import glm;
import :bsp_file;
import :entity;
import :level_lights;

namespace gdemo
{

/// @brief How a texture moves over its surfaces. Lengths are in repetitions of the texture.
export struct texture_motion {
    // A wave along each axis displaces the other one. Its length is that of the texture.
    glm::vec2 sway{};       // Amplitude
    glm::vec2 sway_speed{}; // In radians per second
    glm::vec2 scroll{};     // Per second
    // The average of two copies, one of which scrolls horizontally, the other one vertically
    glm::vec2 flow{}; // Per second

    bool operator==(const texture_motion&) const = default;
};

/// @brief A level, ready to be drawn.
export struct level_mesh {
    struct vertex {
        glm::vec3 pos{};
        std::array<float, 2> uv;
        std::array<float, 2> light_uv;
        float light_step = 0.0f; // From the lightmap of one style to that of the next one, in u
        std::array<std::int16_t, 4> normal{}; // In snorm; zero if lights don't matter
        std::array<std::uint8_t, 4> color{255, 255, 255, 255};
        std::array<std::uint8_t, 4> ambient{255, 255, 255, 255}; // Color without the static lights
        std::array<std::uint8_t, 4> light_styles; // All no_style if there is no lightmap
        float wave = 0.0f;                        // 1 if it sways in a liquid, otherwise 0
        float glow = 0.0f; // How far white texels go beyond white, for what gives off light
    };

    /// @brief RGBA texels: for every layer all of its mip levels, tightly packed.
    /// @details Color is premultiplied by alpha, which is zero in holes.
    struct texture {
        std::string name;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t mip_levels = 1;
        std::uint32_t layers = 1;
        std::vector<std::byte> texels;
        bool repeat = true;
        texture_motion motion{};
    };

    struct batch {
        std::uint32_t model = 0; // Index of a bsp::model
        std::uint32_t texture = 0;
        std::uint32_t first_index = 0;
        std::uint32_t index_count = 0;
        glm::vec3 center{}; // Of the face while its model is at rest, for the translucent ones
        std::optional<std::uint32_t> mirror; // Index of the mirror that the face belongs to
        bool see_through = false;            // As opposed to one that is solid apart from holes
    };

    /// @brief A part of a batch that is either visible or not, as far as culling is concerned.
    struct face {
        std::uint32_t batch = 0; // Index into the opaque ones, followed by the translucent ones
        std::uint32_t first_index = 0;
        std::uint32_t index_count = 0;
        glm::vec3 normal{}; // While its model is at rest
    };

    /// @brief Mirror faces that share a reflection, because they lie in the same plane.
    struct mirror {
        std::uint32_t model = 0; // Index of a bsp::model
        glm::vec4 plane{};       // The dot product with (p, 1) is the distance of p in front of it
    };

    /// @brief What of a model blocks light.
    struct occluder {
        std::uint32_t model = 0; // Index of a bsp::model
        std::uint32_t first_index = 0;
        std::uint32_t index_count = 0;
    };

    // The vertices of every model are where they belong in the level while it is at rest
    std::vector<vertex> vertices;
    std::vector<std::uint32_t> indices;

    std::size_t model_count = 0;
    std::vector<batch> opaque;      // One for each texture of a model
    std::vector<batch> translucent; // One for each face, because these have to be sorted
    std::vector<mirror> mirrors;    // Their faces are among the translucent ones
    std::vector<face> faces;        // In the order of their batches

    std::vector<std::uint32_t> occluder_indices;
    std::vector<occluder> occluders; // At most one for each model

    std::vector<texture> textures;
    texture lightmap; // The second layer is without the static lights

    // Its layers are in the order of bsp::sky::textures
    std::optional<std::uint32_t> sky_texture;
    glm::vec3 sky_axis{0.0f, 1.0f, 0.0f};
    float sky_degrees_per_minute = 0.0f;
};

/// @brief Appends all the mip levels as premultiplied RGBA.
static void append_texels(const bsp::file& file, const bsp::texture& tex,
                          std::vector<std::byte>& out)
{
    const auto& rgb = file.palettes[tex.palette].rgb;
    const auto texels = std::span{file.texture_data}.subspan(tex.offset, tex.texel_count());

    out.reserve(out.size() + texels.size() * 4);
    for (const std::uint8_t index : texels) {
        const bool hole = index == bsp::palette::transparent;
        for (const std::uint8_t channel : rgb[index]) {
            out.push_back(std::byte{hole ? std::uint8_t{0} : channel});
        }
        out.push_back(std::byte{hole ? std::uint8_t{0} : std::uint8_t{255}});
    }
}

[[nodiscard]] static std::array<std::uint8_t, 3> to_unorm8(glm::vec3 color) noexcept
{
    const auto channel = [](float c) {
        return static_cast<std::uint8_t>(std::clamp(c, 0.0f, 255.0f));
    };
    return {channel(color.x), channel(color.y), channel(color.z)};
}

/// @return What is left of `color` once `light`, in units of 1 / 255, is gone
[[nodiscard]] static std::array<std::uint8_t, 3> without(std::array<std::uint8_t, 3> color,
                                                         glm::vec3 light) noexcept
{
    return to_unorm8(glm::vec3{color[0], color[1], color[2]} - light);
}

/// @brief Packs the lightmaps of all the faces into one texture.
class lightmap_atlas
{
public:
    explicit lightmap_atlas(const bsp::file& file)
        : origins_(file.faces.size())
    {
        // Shelves of decreasing height. Maps are at most 17 texels high, so little is wasted.
        std::vector<std::size_t> order;
        for (const auto [i, fc] : std::views::enumerate(file.faces)) {
            if (fc.light_offset >= 0) {
                order.push_back(i);
            }
        }
        std::ranges::stable_sort(order, std::greater{},
                                 [&](std::size_t i) { return file.faces[i].light_height; });

        std::uint32_t x = 0;
        std::uint32_t y = 0;
        std::uint32_t shelf = 0;
        for (const std::size_t i : order) {
            const bsp::face& fc = file.faces[i];
            const auto w = static_cast<std::uint32_t>(fc.light_width * fc.style_count());
            if (x + w > width) {
                x = 0;
                y += std::exchange(shelf, 0);
            }
            origins_[i] = {x, y};
            x += w;
            shelf = std::max(shelf, static_cast<std::uint32_t>(fc.light_height));
        }
        height_ = std::max(y + shelf, 1u);
        if (height_ > max_height) {
            throw std::runtime_error{"The level has too many lightmaps"};
        }

        texels_.resize(std::size_t{width} * height_ * 4 * layers);
        for (const std::size_t i : order) {
            copy(file, i);
        }
    }

    /// @brief Where a position is in the first lightmap of a face, in texels.
    [[nodiscard]] std::array<float, 2> uv(std::size_t face, float s, float t) const noexcept
    {
        const auto [x, y] = origins_[face];
        return {(static_cast<float>(x) + s + 0.5f) / width,
                (static_cast<float>(y) + t + 0.5f) / static_cast<float>(height_)};
    }

    /// @brief Takes the light that the static lights have contributed out of the second layer.
    /// @param light_at Called with the position of a texel in the lightmap, and a light style.
    /// Returns the light in units of 1 / 255.
    void take_out(const bsp::file& file, std::size_t face,
                  std::invocable<float, float, std::uint32_t> auto light_at)
    {
        const bsp::face& fc = file.faces[face];
        const auto [x0, y0] = origins_[face];
        for (std::size_t style = 0; style != fc.style_count(); ++style) {
            for (std::int32_t t = 0; t != fc.light_height; ++t) {
                for (std::int32_t s = 0; s != fc.light_width; ++s) {
                    const std::size_t x = x0 + style * fc.light_width + s;
                    std::byte* texel = &texels_[((height_ + y0 + t) * width + x) * 4];
                    const auto rest = without(std::array{std::to_integer<std::uint8_t>(texel[0]),
                                                         std::to_integer<std::uint8_t>(texel[1]),
                                                         std::to_integer<std::uint8_t>(texel[2])},
                                              light_at(static_cast<float>(s), static_cast<float>(t),
                                                       fc.light_styles[style]));
                    std::ranges::copy(std::as_bytes(std::span{rest}), texel);
                }
            }
        }
    }

    [[nodiscard]] level_mesh::texture release() &&
    {
        return {.name = "lightmaps",
                .width = width,
                .height = height_,
                .layers = layers,
                .texels = std::move(texels_),
                .repeat = false};
    }

    static constexpr std::uint32_t width = 1024;

private:
    // What every Vulkan device supports
    static constexpr std::uint32_t max_height = 4096;

    static constexpr std::uint32_t layers = 2;

    /// @brief Copies the maps of a face next to each other, in the order of its styles, to both
    /// layers.
    void copy(const bsp::file& file, std::size_t i)
    {
        const bsp::face& fc = file.faces[i];
        const auto [x0, y0] = origins_[i];
        const auto w = static_cast<std::size_t>(fc.light_width);
        const auto h = static_cast<std::size_t>(fc.light_height);

        // Skip the byte that tells whether the map is in color
        const std::uint8_t* src = file.lightmap_data.data() + fc.light_offset + 1;
        for (std::size_t style = 0; style != fc.style_count(); ++style) {
            for (std::size_t y = 0; y != h; ++y) {
                const std::size_t first = ((y0 + y) * width + x0 + style * w) * 4;
                std::byte* dst = &texels_[first];
                for (std::size_t x = 0; x != w; ++x) {
                    *dst++ = std::byte{*src++};
                    *dst++ = std::byte{*src++};
                    *dst++ = std::byte{*src++};
                    *dst++ = std::byte{255};
                }
                std::copy_n(&texels_[first], w * 4,
                            &texels_[first + std::size_t{width} * height_ * 4]);
            }
        }
    }

    std::vector<std::array<std::uint32_t, 2>> origins_;
    std::uint32_t height_ = 0;
    std::vector<std::byte> texels_;
};

/// @brief Fits a lightmap to the extent of its face along a texture axis.
/// @return The coordinate of its first texel, in lightmap texels
[[nodiscard]] static float lightmap_origin(float min, float max, std::int32_t size) noexcept
{
    // Texels are 16 units apart, and the first and the last one enclose the face
    const float lo = std::floor(min / 16.0f);
    const float hi = std::ceil(max / 16.0f);

    // The level compiler may have rounded an end that lies on a texel the other way
    const bool missing = static_cast<std::int32_t>(hi - lo) + 1 < size;
    return missing && min / 16.0f - lo < hi - max / 16.0f ? lo - 1.0f : lo;
}

/// @return The motion of each texture of the file
[[nodiscard]] static std::vector<texture_motion> find_motions(const bsp::file& file)
{
    std::vector<texture_motion> motions(file.textures.size());

    // Entities give lengths in texels
    const auto animate = [&](const bsp::entity& ent, std::string_view name_key, auto set) {
        const std::string_view name = bsp::value(ent, name_key);
        const auto it = std::ranges::find_if(file.textures, [name](const bsp::texture& tex) {
            return bsp::same_name(tex.name(), name);
        });
        if (it == file.textures.end()) {
            spdlog::warn("{} moves the texture '{}', which the level doesn't have",
                         bsp::value(ent, "%name%"), name);
            return;
        }
        set(motions[it - file.textures.begin()],
            glm::vec2{static_cast<float>(it->width), static_cast<float>(it->height)});
    };

    for (const bsp::entity& ent : file.entities) {
        const auto number = [&ent](std::string_view key) {
            return bsp::numbers(ent, key).value_or(std::array{0.0f})[0];
        };
        const std::string_view type = bsp::value(ent, "classname");
        if (type == "EM_Chaos") {
            animate(ent, "AttachBmp", [&](texture_motion& motion, glm::vec2 size) {
                // The entity has the distance between the extremes
                motion.sway = glm::vec2{number("MaxXSway"), number("MaxYSway")} * 0.5f / size;
                motion.sway_speed = {number("XStep"), number("YStep")};
            });
        } else if (type == "EM_Scroll") {
            animate(ent, "TextureName", [&](texture_motion& motion, glm::vec2 size) {
                motion.scroll = glm::vec2{number("XScroll"), number("YScroll")} / size;
            });
        } else if (type == "EM_Procedural" && bsp::value(ent, "ProceduralName") == "flow") {
            animate(ent, "TextureName", [&](texture_motion& motion, glm::vec2 size) {
                const auto speed =
                    bsp::numbers<2>(ent, "Parameters").value_or(std::array{0.0f, 0.0f});
                motion.flow = glm::vec2{speed[0], speed[1]} / size;
            });
        }
    }
    return motions;
}

/// @brief Finds the vertices that sway with a liquid.
/// @return For each vertex of the file, whether it does
[[nodiscard]] static std::vector<bool> find_wavy_vertices(const bsp::file& file)
{
    std::vector<bool> wavy_faces(file.faces.size());
    for (const bsp::leaf& lf : file.leafs) {
        if ((lf.contents & bsp::leaf::wavy) != 0 && lf.n_faces != 0) {
            for (const std::int32_t i :
                 std::span{file.leaf_faces}.subspan(lf.first_face, lf.n_faces)) {
                wavy_faces[i] = true;
            }
        }
    }

    // A vertex that also belongs to a wall outside of the liquid has to stay, or a gap opens. The
    // surface of the liquid may move, although its upper side isn't in a wavy leaf.
    std::vector<bool> wavy(file.verts.size());
    std::vector<bool> fixed(file.verts.size());
    for (const auto [i, fc] : std::views::enumerate(file.faces)) {
        if (!wavy_faces[i] && file.texinfos[fc.texinfo].has(bsp::surface_flags::translucent)) {
            continue;
        }
        auto& mark = wavy_faces[i] ? wavy : fixed;
        for (const std::int32_t v : std::span{file.vert_index}.subspan(fc.first_vert, fc.n_verts)) {
            mark[v] = true;
        }
    }
    for (std::size_t i = 0; i != wavy.size(); ++i) {
        wavy[i] = wavy[i] && !fixed[i];
    }
    return wavy;
}

/// @return The direction that a face faces
[[nodiscard]] static glm::vec3 normal_of(const bsp::file& file, const bsp::face& fc) noexcept
{
    const glm::vec3 normal = file.planes[fc.plane].normal;
    return fc.plane_side != 0 ? -normal : normal;
}

/// @brief Finds the normals that make faces with surface_flags::gouraud look round.
/// @return One for each element of bsp::file::vert_index; zero for those of other faces
[[nodiscard]] static std::vector<glm::vec3> find_smooth_normals(const bsp::file& file)
{
    std::vector<std::vector<glm::vec3>> around(file.verts.size());
    const auto for_each_vertex = [&file](auto fn) {
        for (const bsp::face& fc : file.faces) {
            if (!file.texinfos[fc.texinfo].has(bsp::surface_flags::gouraud)) {
                continue;
            }
            const glm::vec3 normal = normal_of(file, fc);
            for (std::int32_t i = fc.first_vert; i != fc.first_vert + fc.n_verts; ++i) {
                fn(i, normal);
            }
        }
    };
    for_each_vertex(
        [&](std::int32_t i, glm::vec3 normal) { around[file.vert_index[i]].push_back(normal); });

    std::vector<glm::vec3> normals(file.vert_index.size(), glm::vec3{0.0f});
    for_each_vertex([&](std::int32_t i, glm::vec3 normal) {
        // The other side of a thin sheet doesn't count
        for (const glm::vec3 n : around[file.vert_index[i]]) {
            if (glm::dot(n, normal) > 0.0f) {
                normals[i] += n;
            }
        }
        normals[i] = glm::normalize(normals[i]);
    });
    return normals;
}

/// @brief Where the level compiler may have sampled the light for a point of a face.
/// @param vertices Of the face, which is convex
/// @return The closest point that is a little inside of the face, and in front of it
[[nodiscard]] static glm::vec3 light_sample(glm::vec3 point, glm::vec3 normal,
                                            std::span<const glm::vec3> vertices,
                                            glm::vec3 center) noexcept
{
    static constexpr float margin = 1.0f;
    // A second round makes up for what the later edges do to the earlier ones
    for (int round = 0; round != 2; ++round) {
        for (std::size_t i = 0; i != vertices.size(); ++i) {
            const glm::vec3 begin = vertices[i];
            const glm::vec3 edge = vertices[(i + 1) % vertices.size()] - begin;
            const float length = glm::length(edge);
            if (length < 0.001f) {
                continue;
            }
            glm::vec3 inwards = glm::cross(normal, edge) / length;
            float room = glm::dot(center - begin, inwards);
            if (room < 0.0f) {
                inwards = -inwards;
                room = -room;
            }
            const float distance = glm::dot(point - begin, inwards);
            point += std::max(std::min(margin, 0.5f * room) - distance, 0.0f) * inwards;
        }
    }
    return point + margin * normal;
}

[[nodiscard]] static std::array<std::int16_t, 4> to_snorm16(glm::vec3 v) noexcept
{
    const auto channel = [](float c) {
        return static_cast<std::int16_t>(std::lround(std::clamp(c, -1.0f, 1.0f) * 32767.0f));
    };
    return {channel(v.x), channel(v.y), channel(v.z), 0};
}

/// @return The index of the mirror that a face belongs to. It is added if it isn't there yet.
[[nodiscard]] static std::uint32_t use_mirror(std::vector<level_mesh::mirror>& mirrors,
                                              const bsp::file& file, const bsp::face& fc,
                                              std::uint32_t model)
{
    const bsp::plane& plane = file.planes[fc.plane];
    const glm::vec4 front{plane.normal, -plane.dist};
    const level_mesh::mirror mirror{.model = model, .plane = fc.plane_side != 0 ? -front : front};

    const auto it = std::ranges::find_if(mirrors, [&](const level_mesh::mirror& m) {
        return m.model == mirror.model && m.plane == mirror.plane;
    });
    if (it != mirrors.end()) {
        return static_cast<std::uint32_t>(it - mirrors.begin());
    }
    mirrors.push_back(mirror);
    return static_cast<std::uint32_t>(mirrors.size() - 1);
}

/// @return How bright a surface is beyond its texture
[[nodiscard]] static float glow_of(const bsp::texinfo& ti) noexcept
{
    using enum bsp::surface_flags;

    // The level says how much light its lamps and lava emit, 300 at most. The scale is a matter of
    // taste.
    static constexpr float per_face_light = 1.0f / 50.0f;
    // Of what is lit by nothing, and so has to shine by itself, such as screens
    static constexpr float unlit = 1.0f;
    static constexpr float skies = 1.0f;

    if (ti.has(sky)) {
        return skies;
    }
    if (ti.has(mirror)) {
        return 0.0f;
    }
    if (ti.has(light)) {
        return std::clamp(ti.face_light, 0.0f, 300.0f) * per_face_light;
    }
    return ti.has(full_bright) ? unlit : 0.0f;
}

export [[nodiscard]] level_mesh build_level_mesh(const bsp::file& file, const level_lights& lights)
{
    using enum bsp::surface_flags;

    level_mesh mesh;
    mesh.model_count = file.models.size();

    // The six sides make up one texture
    if (!file.skies.empty()) {
        const bsp::sky& sky = file.skies.front();
        if (sky.axis != glm::vec3{0.0f}) {
            mesh.sky_axis = glm::normalize(sky.axis);
        }
        mesh.sky_degrees_per_minute = sky.degrees_per_minute;

        if (!std::ranges::contains(sky.textures, -1)) {
            const bsp::texture& top = file.textures[sky.textures.front()];
            level_mesh::texture tex{.name = "sky",
                                    .width = static_cast<std::uint32_t>(top.width),
                                    .height = static_cast<std::uint32_t>(top.height),
                                    .mip_levels = bsp::texture::mip_levels,
                                    .layers = static_cast<std::uint32_t>(sky.textures.size()),
                                    .repeat = false};
            for (const std::int32_t i : sky.textures) {
                const bsp::texture& side = file.textures[i];
                if (side.width != top.width || side.height != top.height) {
                    throw std::runtime_error{"The sides of the sky differ in size"};
                }
                append_texels(file, side, tex.texels);
            }
            mesh.sky_texture = 0;
            mesh.textures.push_back(std::move(tex));
        }
    }

    const std::vector<texture_motion> motions = find_motions(file);
    const std::vector<bool> wavy_vertices = find_wavy_vertices(file);
    const std::vector<glm::vec3> smooth_normals = find_smooth_normals(file);

    // Add textures when the first face needs them
    std::vector<std::optional<std::uint32_t>> texture_map(file.textures.size());
    const auto use_texture = [&](std::int32_t index) {
        auto& slot = texture_map[index];
        if (!slot) {
            const bsp::texture& src = file.textures[index];
            slot = static_cast<std::uint32_t>(mesh.textures.size());
            auto& tex = mesh.textures.emplace_back(
                level_mesh::texture{.name = std::string{src.name()},
                                    .width = static_cast<std::uint32_t>(src.width),
                                    .height = static_cast<std::uint32_t>(src.height),
                                    .mip_levels = bsp::texture::mip_levels,
                                    .motion = motions[index]});
            append_texels(file, src, tex.texels);
        }
        return *slot;
    };

    lightmap_atlas atlas{file};
    std::vector<std::uint32_t> model_of_face(file.faces.size());
    for (const auto [i, mdl] : std::views::enumerate(file.models)) {
        std::ranges::fill(std::span{model_of_face}.subspan(mdl.first_face, mdl.n_faces),
                          static_cast<std::uint32_t>(i));
    }

    struct opaque_batch {
        std::vector<std::uint32_t> indices;
        std::vector<level_mesh::face> faces;
    };
    std::map<std::pair<std::uint32_t, std::uint32_t>, opaque_batch> opaque; // By model and texture
    std::vector<std::uint32_t> translucent_indices;
    std::vector<level_mesh::face> translucent_faces;
    std::map<std::uint32_t, std::vector<std::uint32_t>> occluders; // By model

    std::vector<glm::vec3> positions; // Of the vertices of one face
    mesh.vertices.reserve(file.vert_index.size());
    for (const auto [face_index, fc] : std::views::enumerate(file.faces)) {
        const bsp::texinfo& ti = file.texinfos[fc.texinfo];
        const bool is_sky = ti.has(sky);
        const bool is_mirror = ti.has(mirror) && !is_sky;
        if (fc.n_verts < 3 || (is_sky && !mesh.sky_texture)) {
            continue;
        }

        positions.assign_range(
            std::span{file.vert_index}.subspan(fc.first_vert, fc.n_verts) |
            std::views::transform([&](std::int32_t i) { return file.verts[i]; }));
        const auto extent = [&](int axis) {
            return std::ranges::minmax(positions | std::views::transform([&](glm::vec3 v) {
                                           return glm::dot(v, ti.axes[axis]);
                                       }));
        };
        const std::array extents{extent(0), extent(1)};
        const bsp::texture& tex = file.textures[ti.texture];
        const std::array size{static_cast<float>(tex.width), static_cast<float>(tex.height)};

        // Take off whole repetitions, because small coordinates are more precise
        const auto coord = [&](float distance, int axis) {
            return (distance / ti.draw_scale[axis] + ti.shift[axis]) / size[axis];
        };
        const std::array offset{std::floor(coord(extents[0].min, 0)),
                                std::floor(coord(extents[1].min, 1))};

        const bool has_lightmap = fc.light_offset >= 0;
        const std::array light_size{fc.light_width, fc.light_height};
        const std::array light_origin{
            lightmap_origin(extents[0].min, extents[0].max, light_size[0]),
            lightmap_origin(extents[1].min, extents[1].max, light_size[1])};
        const auto light_coord = [&](float distance, int axis) {
            return std::clamp(distance / 16.0f - light_origin[axis], 0.0f,
                              static_cast<float>(light_size[axis] - 1));
        };

        const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
        const float glow = glow_of(ti);
        const bool has_vertex_light =
            !has_lightmap && !ti.has(full_bright) && (ti.has(gouraud) || ti.has(flat));
        const glm::vec3 normal = normal_of(file, fc);
        const glm::vec3 center = std::ranges::fold_left(positions, glm::vec3{0.0f}, std::plus{}) /
                                 static_cast<float>(fc.n_verts);

        if (has_lightmap) {
            // The point of the face at a distance along each of the axes
            const glm::vec3 to_s = glm::cross(ti.axes[1], normal);
            const glm::vec3 to_t = glm::cross(normal, ti.axes[0]);
            const glm::vec3 to_normal = glm::cross(ti.axes[0], ti.axes[1]);
            const float volume = glm::dot(to_normal, normal);
            const float depth = glm::dot(positions.front(), normal);
            if (std::abs(volume) > 1e-6f) {
                atlas.take_out(file, face_index, [&](float s, float t, std::uint32_t style) {
                    const glm::vec3 point =
                        (16.0f * (s + light_origin[0]) * to_s +
                         16.0f * (t + light_origin[1]) * to_t + depth * to_normal) /
                        volume;
                    return 255.0f *
                           baked_light(file, lights.baked, style < light_style_count ? style : 0,
                                       light_sample(point, normal, positions, center), normal);
                });
            }
        }

        for (const auto [i, pos] : std::views::enumerate(positions)) {
            const std::array distance{glm::dot(pos, ti.axes[0]), glm::dot(pos, ti.axes[1])};
            auto& v = mesh.vertices.emplace_back(level_mesh::vertex{
                .pos = pos,
                .uv = {coord(distance[0], 0) - offset[0], coord(distance[1], 1) - offset[1]},
                .light_uv = {},
                .normal = to_snorm16(has_lightmap || has_vertex_light ? normal : glm::vec3{0.0f}),
                .light_styles = {bsp::face::no_style, bsp::face::no_style, bsp::face::no_style,
                                 bsp::face::no_style},
                .wave = wavy_vertices[file.vert_index[fc.first_vert + i]] ? 1.0f : 0.0f,
                .glow = glow,
            });
            if (has_lightmap) {
                v.light_uv =
                    atlas.uv(face_index, light_coord(distance[0], 0), light_coord(distance[1], 1));
                v.light_step = static_cast<float>(fc.light_width) / lightmap_atlas::width;
                v.light_styles = fc.light_styles;
                for (std::uint8_t& style : v.light_styles) {
                    if (style != bsp::face::no_style && style >= light_style_count) {
                        style = 0;
                    }
                }
            } else if (has_vertex_light) {
                const std::array color = to_unorm8(file.rgb_verts[fc.first_vert + i]);
                const glm::vec3 smooth = smooth_normals[fc.first_vert + i];
                const glm::vec3 n = ti.has(gouraud) ? smooth : normal;
                const glm::vec3 static_light =
                    255.0f * baked_light(file, lights.baked, 0,
                                         light_sample(pos, normal, positions, center), n);
                v.normal = to_snorm16(n);
                std::ranges::copy(color, v.color.begin());
                std::ranges::copy(without(color, static_light), v.ambient.begin());
            }
            if (ti.has(translucent) || is_mirror) {
                v.color[3] = static_cast<std::uint8_t>(std::clamp(ti.alpha, 0.0f, 255.0f));
            }
        }

        const std::uint32_t texture = is_sky ? *mesh.sky_texture : use_texture(ti.texture);
        const bool blend = (ti.has(translucent) && !is_sky) || is_mirror;
        const std::uint32_t model = model_of_face[face_index];
        auto& indices = blend ? translucent_indices : opaque[{model, texture}].indices;
        level_mesh::face face{.first_index = static_cast<std::uint32_t>(indices.size()),
                              .index_count = static_cast<std::uint32_t>(fc.n_verts - 2) * 3,
                              .normal = normal};
        if (blend) {
            face.batch = static_cast<std::uint32_t>(mesh.translucent.size());
            translucent_faces.push_back(face);
            mesh.translucent.push_back({
                .model = model,
                .texture = texture,
                .first_index = face.first_index,
                .index_count = face.index_count,
                .center = center,
                .mirror = is_mirror ? std::optional{use_mirror(mesh.mirrors, file, fc, model)}
                                    : std::nullopt,
                .see_through = mesh.vertices.back().color[3] != 255,
            });
        } else {
            opaque[{model, texture}].faces.push_back(face);
        }
        // A face with nothing solid behind it is the surface of a liquid, or some other thin sheet.
        // The level compiler let the light through as well.
        const bool blocks_light =
            !blend && !is_sky && is_solid(file, model, center - 0.5f * normal);
        for (std::uint32_t i = 2; std::cmp_less(i, fc.n_verts); ++i) {
            const std::array triangle{base, base + i - 1, base + i};
            indices.append_range(triangle);
            if (blocks_light) {
                occluders[model].append_range(triangle);
            }
        }
    }

    for (const auto& [key, batch] : opaque) {
        const auto& [model, texture] = key;
        for (level_mesh::face face : batch.faces) {
            face.batch = static_cast<std::uint32_t>(mesh.opaque.size());
            face.first_index += static_cast<std::uint32_t>(mesh.indices.size());
            mesh.faces.push_back(face);
        }
        mesh.opaque.push_back({
            .model = model,
            .texture = texture,
            .first_index = static_cast<std::uint32_t>(mesh.indices.size()),
            .index_count = static_cast<std::uint32_t>(batch.indices.size()),
        });
        mesh.indices.append_range(batch.indices);
    }
    for (const auto& [model, indices] : occluders) {
        mesh.occluders.push_back({
            .model = model,
            .first_index = static_cast<std::uint32_t>(mesh.occluder_indices.size()),
            .index_count = static_cast<std::uint32_t>(indices.size()),
        });
        mesh.occluder_indices.append_range(indices);
    }
    for (level_mesh::batch& b : mesh.translucent) {
        b.first_index += static_cast<std::uint32_t>(mesh.indices.size());
    }
    for (level_mesh::face face : translucent_faces) {
        face.batch += static_cast<std::uint32_t>(mesh.opaque.size());
        face.first_index += static_cast<std::uint32_t>(mesh.indices.size());
        mesh.faces.push_back(face);
    }
    mesh.indices.append_range(translucent_indices);
    if (mesh.indices.empty()) {
        throw std::runtime_error{"The level has nothing to draw"};
    }

    mesh.lightmap = std::move(atlas).release();
    spdlog::debug("Level: {} triangles, {} textures, {} translucent faces, {}x{} lightmap",
                  mesh.indices.size() / 3, mesh.textures.size(), mesh.translucent.size(),
                  mesh.lightmap.width, mesh.lightmap.height);
    return mesh;
}

} // namespace gdemo
