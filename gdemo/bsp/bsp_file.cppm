// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <spdlog/spdlog.h>

export module gdemo:bsp_file;

import std;
import glm;
import :entity;
import :motion;

/// @brief The file format of Genesis3D levels (GBSP version 15).
/// @details A file is a sequence of chunks: type, element size and element count as 32-bit
/// little-endian integers, then the elements.
namespace gdemo::bsp
{

static_assert(std::endian::native == std::endian::little, "GBSP files are read in place");

enum class chunk_type : std::int32_t {
    header = 0,
    models = 1,
    nodes = 2,
    bnodes = 3,
    leafs = 4,
    clusters = 5,
    areas = 6,
    area_portals = 7,
    leaf_sides = 8,
    portals = 9,
    planes = 10,
    faces = 11,
    leaf_faces = 12,
    vert_index = 13,
    verts = 14,
    rgb_verts = 15,
    ent_data = 16,
    texinfo = 17,
    textures = 18,
    texture_data = 19,
    lightmap_data = 20,
    visdata = 21,
    sky_data = 22,
    palettes = 23,
    motions = 24,
    file_end = 0xffff,
};

[[nodiscard]] constexpr std::string_view name(chunk_type type) noexcept
{
    static constexpr std::array<std::string_view, 25> names{
        "header",        "models",   "nodes",        "bnodes",     "leafs",
        "clusters",      "areas",    "area_portals", "leaf_sides", "portals",
        "planes",        "faces",    "leaf_faces",   "vert_index", "verts",
        "rgb_verts",     "ent_data", "texinfo",      "textures",   "texture_data",
        "lightmap_data", "visdata",  "sky_data",     "palettes",   "motions",
    };
    const auto i = static_cast<std::size_t>(type);
    return i < names.size() ? names[i] : type == chunk_type::file_end ? "file_end" : "unknown";
}

struct header {
    static constexpr std::int32_t supported_version = 15;

    std::array<char, 8> tag; // "GBSP", padded
    std::int32_t version;
    std::array<std::uint16_t, 8> build_time; // SYSTEMTIME
};
static_assert(sizeof(header) == 28);

/// @brief A part of the level that moves as one. The first one is the world.
export struct model {
    std::array<std::int32_t, 2> root_node; // Of nodes and of bnodes
    glm::vec3 mins;
    glm::vec3 maxs;
    glm::vec3 origin; // What it turns about
    std::int32_t first_face;
    std::int32_t n_faces;
    std::int32_t first_leaf;
    std::int32_t n_leafs;
    std::int32_t first_cluster;
    std::int32_t n_clusters;
    std::array<std::int32_t, 2> areas;
    std::uint32_t motion; // A stale pointer
};
static_assert(sizeof(model) == 80);

export struct node {
    // In front of the plane and behind it. A negative one is the leaf `-child - 1`.
    std::array<std::int32_t, 2> children;
    std::int32_t n_faces;
    std::int32_t first_face;
    std::int32_t plane;
    glm::vec3 mins;
    glm::vec3 maxs;
};
static_assert(sizeof(node) == 44);

/// @brief A convex part of space.
export struct leaf {
    static constexpr std::int32_t solid = 1 << 0;
    static constexpr std::int32_t window = 1 << 1;
    static constexpr std::int32_t wavy = 1 << 4; // A liquid, whose faces sway
    static constexpr std::int32_t clip = 1 << 6; // Solid, but nothing is drawn

    std::int32_t contents; // Flags
    glm::vec3 mins;
    glm::vec3 maxs;
    std::int32_t first_face; // Into leaf_faces
    std::int32_t n_faces;
    std::int32_t first_portal;
    std::int32_t n_portals;
    std::int32_t cluster;
    std::int32_t area;
    std::int32_t first_side; // Into leaf_sides; -1 if there are none
    std::int32_t n_sides;

    /// @brief Whether nothing can get in. These are the only leafs with sides.
    [[nodiscard]] constexpr bool is_impassable() const noexcept
    {
        return (contents & (solid | window | clip)) != 0;
    }
};
static_assert(sizeof(leaf) == 60);

/// @brief One of the planes that enclose a leaf.
export struct leaf_side {
    std::int32_t plane;
    std::int32_t plane_side; // 1 if the plane faces the other way
};
static_assert(sizeof(leaf_side) == 8);

/// @brief The points p with dot(normal, p) == dist.
export struct plane {
    glm::vec3 normal;
    float dist;
    std::int32_t type; // 0 to 2 if the normal is the X, Y or Z axis
};
static_assert(sizeof(plane) == 20);

export struct face {
    static constexpr std::uint8_t no_style = 255;

    std::int32_t first_vert; // Into both vert_index and rgb_verts
    std::int32_t n_verts;
    std::int32_t plane;
    std::int32_t plane_side;
    std::int32_t texinfo;
    std::int32_t light_offset; // -1 if the face has no lightmap
    std::int32_t light_width;
    std::int32_t light_height;
    std::array<std::uint8_t, 4> light_styles;

    /// @brief The number of lightmaps, one per style.
    [[nodiscard]] constexpr std::size_t style_count() const noexcept
    {
        return static_cast<std::size_t>(std::ranges::find(light_styles, no_style) -
                                        light_styles.begin());
    }
};
static_assert(sizeof(face) == 36);

export enum class surface_flags : std::uint32_t {
    mirror = 1 << 0,
    full_bright = 1 << 1,
    sky = 1 << 2,
    light = 1 << 3, // Emits light
    translucent = 1 << 4,
    gouraud = 1 << 5,
    flat = 1 << 6,
    no_lightmap = 1 << 15,
};

export struct texinfo {
    std::array<glm::vec3, 2> axes;
    std::array<float, 2> shift;
    std::array<float, 2> draw_scale;
    std::uint32_t flags;
    float face_light; // How much it emits with surface_flags::light; 300 by default
    float reflective_scale;
    float alpha; // 0 to 255, for translucent surfaces and mirrors
    float mip_map_bias;
    std::int32_t texture;

    [[nodiscard]] constexpr bool has(surface_flags flag) const noexcept
    {
        return (flags & std::to_underlying(flag)) != 0;
    }
};
static_assert(sizeof(texinfo) == 64);

export struct texture {
    // Stored one after another
    static constexpr std::uint32_t mip_levels = 4;

    std::array<char, 32> raw_name;
    std::uint32_t flags;
    std::int32_t width;
    std::int32_t height;
    std::int32_t offset;
    std::int32_t palette;

    [[nodiscard]] constexpr std::string_view name() const noexcept
    {
        return {raw_name.begin(), std::ranges::find(raw_name, '\0')};
    }

    /// @brief Size of all the mip levels, at one byte per texel.
    [[nodiscard]] constexpr std::size_t texel_count() const noexcept
    {
        std::size_t n = 0;
        for (std::uint32_t mip = 0; mip != mip_levels; ++mip) {
            n += static_cast<std::size_t>(width >> mip) * static_cast<std::size_t>(height >> mip);
        }
        return n;
    }
};
static_assert(sizeof(texture) == 52);

export struct palette {
    // Palette entry for the holes in translucent surfaces
    static constexpr std::size_t transparent = 255;

    std::array<std::array<std::uint8_t, 3>, 256> rgb;
};
static_assert(sizeof(palette) == 768);

export struct sky {
    glm::vec3 axis;
    float degrees_per_minute;
    std::array<std::int32_t, 6> textures; // Top, bottom, left, right, front, back; or -1
    float draw_scale;
};
static_assert(sizeof(sky) == 44);

/// @brief The parts of a level that are needed to draw it, and to tell what is solid.
/// @details All references between them are valid, and the nodes of each model form a tree.
export struct file {
    std::vector<bsp::model> models; // At least one
    std::vector<bsp::node> nodes;
    std::vector<bsp::leaf> leafs;
    std::vector<std::int32_t> leaf_faces;
    std::vector<bsp::leaf_side> leaf_sides;
    std::vector<bsp::plane> planes;
    std::vector<face> faces;
    std::vector<std::int32_t> vert_index;
    std::vector<glm::vec3> verts;
    std::vector<glm::vec3> rgb_verts; // Vertex colors, 0 to 255
    std::vector<bsp::texinfo> texinfos;
    std::vector<bsp::texture> textures;
    std::vector<std::uint8_t> texture_data;
    std::vector<std::uint8_t> lightmap_data;
    std::vector<bsp::palette> palettes;
    std::vector<bsp::sky> skies; // At most one
    std::vector<entity> entities;
    std::vector<motion> motions; // At most one for each model
};

/// @brief A bounds-checked cursor.
class byte_reader
{
public:
    explicit byte_reader(std::span<const std::byte> data) noexcept
        : rest_(data)
    {
    }

    [[nodiscard]] std::span<const std::byte> take(std::uint64_t n, std::string_view what)
    {
        if (n > rest_.size()) {
            throw std::runtime_error{std::format("Unexpected end of file in {}", what)};
        }
        const auto res = rest_.first(static_cast<std::size_t>(n));
        rest_ = rest_.subspan(res.size());
        return res;
    }

    [[nodiscard]] std::int32_t take_int(std::string_view what)
    {
        std::int32_t value;
        std::memcpy(&value, take(sizeof(value), what).data(), sizeof(value));
        return value;
    }

    /// @brief Reads an integer that can't be negative.
    [[nodiscard]] std::uint32_t take_count(std::string_view what)
    {
        const std::int32_t value = take_int(what);
        if (value < 0) {
            throw std::runtime_error{std::format("Negative size in {}", what)};
        }
        return static_cast<std::uint32_t>(value);
    }

    /// @brief Reads a string after its length, which includes the terminator.
    [[nodiscard]] std::string take_string(std::string_view what)
    {
        const auto bytes = take(take_count(what), what);
        const std::string_view str{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
        return std::string{str.substr(0, str.find('\0'))};
    }

private:
    std::span<const std::byte> rest_;
};

struct chunk {
    chunk_type type;
    std::uint32_t size;  // Of each element
    std::uint32_t count; // Of elements

    template <typename T>
        requires std::is_trivially_copyable_v<T>
    void read(std::span<const std::byte> data, std::vector<T>& out) const
    {
        if (!out.empty()) {
            throw std::runtime_error{std::format("Duplicate {} chunk", name(type))};
        }
        if (size != sizeof(T)) {
            throw std::runtime_error{std::format("Elements of {} have size {}, expected {}",
                                                 name(type), size, sizeof(T))};
        }
        out.resize(count);
        std::ranges::copy(data, std::as_writable_bytes(std::span{out}).begin());
    }
};

[[nodiscard]] static std::vector<entity> parse_entities(std::span<const std::byte> data)
{
    static constexpr std::string_view what = "ent_data";

    byte_reader in{data};
    std::vector<entity> entities;
    for (std::uint32_t n = in.take_count(what); n != 0; --n) {
        entity& ent = entities.emplace_back();
        for (std::uint32_t pairs = in.take_count(what); pairs != 0; --pairs) {
            std::string key = in.take_string(what);
            ent.insert_or_assign(std::move(key), in.take_string(what));
        }
    }
    return entities;
}

/// @brief Checks that the nodes of the models are trees, which share nothing. Otherwise walking
/// them might never end.
static void validate_trees(const file& f)
{
    std::vector<bool> node_seen(f.nodes.size());
    std::vector<bool> leaf_seen(f.leafs.size());
    const auto visit = [](std::vector<bool>& seen, std::int64_t i, std::string_view what) {
        if (std::cmp_greater_equal(i, seen.size()) || seen[i]) {
            throw std::runtime_error{std::format("Malformed tree at {} #{}", what, i)};
        }
        seen[i] = true;
    };

    std::vector<std::int32_t> pending;
    for (const model& mdl : f.models) {
        pending.push_back(mdl.root_node[0]);
        while (!pending.empty()) {
            const std::int32_t i = pending.back();
            pending.pop_back();
            if (i < 0) {
                visit(leaf_seen, -(std::int64_t{i} + 1), "leaf");
            } else {
                visit(node_seen, i, "node");
                pending.append_range(f.nodes[i].children);
            }
        }
    }
}

/// @brief Checks everything that is used as an index or a size later on.
static void validate(const file& f)
{
    const auto check = [](bool ok, std::string_view what, std::size_t index) {
        if (!ok) {
            throw std::runtime_error{std::format("Malformed {} #{}", what, index)};
        }
    };
    // Whether [first, first + count) lies within a container
    const auto in_range = [](std::int64_t first, std::int64_t count, std::size_t size) {
        return first >= 0 && count >= 0 && std::cmp_less_equal(first + count, size);
    };

    for (const auto [i, v] : std::views::enumerate(f.vert_index)) {
        check(in_range(v, 1, f.verts.size()), "vertex index", i);
    }
    for (const auto [i, tex] : std::views::enumerate(f.textures)) {
        static constexpr std::int32_t max_size = 4096; // What every Vulkan device supports
        static constexpr std::int32_t min_size = 1 << (texture::mip_levels - 1);
        check(tex.width >= min_size && tex.width <= max_size && tex.height >= min_size &&
                  tex.height <= max_size && in_range(tex.palette, 1, f.palettes.size()) &&
                  in_range(tex.offset, static_cast<std::int64_t>(tex.texel_count()),
                           f.texture_data.size()),
              "texture", i);
    }
    for (const auto [i, ti] : std::views::enumerate(f.texinfos)) {
        check(in_range(ti.texture, 1, f.textures.size()) &&
                  std::ranges::none_of(ti.draw_scale, [](float s) { return s == 0.0f; }),
              "texinfo", i);
    }
    for (const auto [i, fc] : std::views::enumerate(f.faces)) {
        check(in_range(fc.first_vert, fc.n_verts, f.vert_index.size()) &&
                  in_range(fc.first_vert, fc.n_verts, f.rgb_verts.size()) &&
                  in_range(fc.plane, 1, f.planes.size()) &&
                  in_range(fc.texinfo, 1, f.texinfos.size()),
              "face", i);
        if (fc.light_offset < 0) {
            continue;
        }

        // A lightmap starts with a byte that tells whether it is in color. All the known ones are.
        static constexpr std::int32_t max_size = 256;
        check(fc.light_width > 0 && fc.light_width <= max_size && fc.light_height > 0 &&
                  fc.light_height <= max_size && fc.style_count() != 0 &&
                  in_range(fc.light_offset,
                           1 + 3ll * fc.light_width * fc.light_height *
                                   static_cast<std::int64_t>(fc.style_count()),
                           f.lightmap_data.size()) &&
                  f.lightmap_data[fc.light_offset] == 1,
              "lightmap of face", i);
    }
    check(!f.models.empty(), "model", 0);
    for (const auto [i, mdl] : std::views::enumerate(f.models)) {
        check(in_range(mdl.first_face, mdl.n_faces, f.faces.size()) &&
                  in_range(mdl.first_leaf, mdl.n_leafs, f.leafs.size()),
              "model", i);
    }
    for (const auto [i, nd] : std::views::enumerate(f.nodes)) {
        check(in_range(nd.plane, 1, f.planes.size()) &&
                  in_range(nd.first_face, nd.n_faces, f.faces.size()),
              "node", i);
    }
    for (const auto [i, lf] : std::views::enumerate(f.leafs)) {
        check((lf.n_sides == 0 || in_range(lf.first_side, lf.n_sides, f.leaf_sides.size())) &&
                  (lf.n_faces == 0 || in_range(lf.first_face, lf.n_faces, f.leaf_faces.size())),
              "leaf", i);
    }
    for (const auto [i, fc] : std::views::enumerate(f.leaf_faces)) {
        check(in_range(fc, 1, f.faces.size()), "leaf face", i);
    }
    for (const auto [i, side] : std::views::enumerate(f.leaf_sides)) {
        check(in_range(side.plane, 1, f.planes.size()), "leaf side", i);
    }
    validate_trees(f);
    check(f.skies.size() <= 1, "sky", 1);
    for (const sky& s : f.skies) {
        for (const auto [i, tex] : std::views::enumerate(s.textures)) {
            check(tex == -1 || in_range(tex, 1, f.textures.size()), "sky texture", i);
        }
    }
}

[[nodiscard]] static file parse(std::span<const std::byte> data)
{
    byte_reader in{data};
    const auto next_chunk = [&in] {
        const auto type = static_cast<chunk_type>(in.take_int("chunk header"));
        const std::uint32_t size = in.take_count("chunk header");
        return chunk{type, size, in.take_count("chunk header")};
    };

    std::vector<header> headers;
    const chunk first = next_chunk();
    if (first.type != chunk_type::header || first.size != sizeof(header) || first.count != 1) {
        throw std::runtime_error{"Not a Genesis3D level"};
    }
    first.read(in.take(sizeof(header), "header"), headers);
    if (std::string_view{headers.front().tag.data(), 4} != "GBSP") {
        throw std::runtime_error{"Not a Genesis3D level"};
    }
    if (headers.front().version != header::supported_version) {
        throw std::runtime_error{std::format("Unsupported GBSP version {}, expected {}",
                                             headers.front().version, header::supported_version)};
    }

    file f;
    for (chunk c = next_chunk(); c.type != chunk_type::file_end; c = next_chunk()) {
        const auto bytes = in.take(std::uint64_t{c.size} * c.count, name(c.type));
        spdlog::trace("   - {}: {}", name(c.type), c.count);

        switch (c.type) {
        case chunk_type::models:
            c.read(bytes, f.models);
            break;
        case chunk_type::nodes:
            c.read(bytes, f.nodes);
            break;
        case chunk_type::leafs:
            c.read(bytes, f.leafs);
            break;
        case chunk_type::leaf_faces:
            c.read(bytes, f.leaf_faces);
            break;
        case chunk_type::leaf_sides:
            c.read(bytes, f.leaf_sides);
            break;
        case chunk_type::planes:
            c.read(bytes, f.planes);
            break;
        case chunk_type::faces:
            c.read(bytes, f.faces);
            break;
        case chunk_type::vert_index:
            c.read(bytes, f.vert_index);
            break;
        case chunk_type::verts:
            c.read(bytes, f.verts);
            break;
        case chunk_type::rgb_verts:
            c.read(bytes, f.rgb_verts);
            break;
        case chunk_type::texinfo:
            c.read(bytes, f.texinfos);
            break;
        case chunk_type::textures:
            c.read(bytes, f.textures);
            break;
        case chunk_type::texture_data:
            c.read(bytes, f.texture_data);
            break;
        case chunk_type::lightmap_data:
            c.read(bytes, f.lightmap_data);
            break;
        case chunk_type::palettes:
            c.read(bytes, f.palettes);
            break;
        case chunk_type::sky_data:
            c.read(bytes, f.skies);
            break;
        case chunk_type::ent_data:
            f.entities = parse_entities(bytes);
            break;
        case chunk_type::motions:
            // A level without them is as good, apart from standing still
            try {
                f.motions =
                    parse_motions({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
            } catch (const std::runtime_error& e) {
                spdlog::warn("Nothing is going to move: {}", e.what());
            }
            break;
        default: // Visibility data isn't used
            break;
        }
    }
    validate(f);
    return f;
}

/// @return The index of the model that `ent` is attached to, or that of the world
export [[nodiscard]] std::uint32_t find_model(const file& f, const entity& ent)
{
    const std::string_view name = value(ent, "Model");
    if (name.empty()) {
        return 0;
    }
    for (const entity& candidate : f.entities) {
        if (value(candidate, "classname") == "%Model%" &&
            same_name(value(candidate, "%name%"), name)) {
            const float index = numbers(candidate, "Model").value_or(std::array{0.0f})[0];
            if (index >= 0.0f && index < static_cast<float>(f.models.size())) {
                return static_cast<std::uint32_t>(index);
            }
        }
    }
    spdlog::warn("{} belongs to the model '{}', which the level doesn't have", value(ent, "%name%"),
                 name);
    return 0;
}

/// @exception std::runtime_error With the path and the reason
[[nodiscard]] static std::vector<std::byte> read_file(const std::filesystem::path& path)
{
    std::ifstream in{path, std::ios_base::binary | std::ios_base::ate};
    if (!in) {
        throw std::runtime_error{std::format("{}: Could not open the file", path.string())};
    }
    // The size comes from the open file, because the path may lead to another one by now
    const std::streamoff size = in.tellg();
    std::error_code ec;
    if (size < 0 || !std::filesystem::is_regular_file(path, ec)) {
        throw std::runtime_error{std::format("{}: Not a regular file", path.string())};
    }
    std::vector<std::byte> data(static_cast<std::size_t>(size));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(data.data()), size)) {
        throw std::runtime_error{std::format("{}: Could not read the file", path.string())};
    }
    return data;
}

/// @exception std::runtime_error The file can't be read, or isn't a well-formed level
export [[nodiscard]] file load(const std::filesystem::path& path)
{
    spdlog::trace("Loading {}", path.string());
    const auto data = read_file(path);
    try {
        return parse(data);
    } catch (const std::runtime_error& e) {
        throw std::runtime_error{std::format("{}: {}", path.string(), e.what())};
    }
}

} // namespace gdemo::bsp
