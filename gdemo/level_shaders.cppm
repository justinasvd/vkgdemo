// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:level_shaders;

import std;

/// @brief The SPIR-V of the shaders.
namespace gdemo::shaders
{

// clang-format off: it would put a space into the names of the files, which are then not found

// SPIR-V is a stream of 32-bit words
alignas(std::uint32_t) inline constexpr unsigned char bloom_down_frag_code[] = {
#embed <bloom_down.frag.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char bloom_up_frag_code[] = {
#embed <bloom_up.frag.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char bolt_frag_code[] = {
#embed <bolt.frag.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char bolt_vert_code[] = {
#embed <bolt.vert.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char corona_comp_code[] = {
#embed <corona.comp.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char corona_frag_code[] = {
#embed <corona.frag.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char corona_vert_code[] = {
#embed <corona.vert.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char cull_early_comp_code[] = {
#embed <cull_early.comp.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char cull_late_comp_code[] = {
#embed <cull_late.comp.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char depth_pyramid_comp_code[] = {
#embed <depth_pyramid.comp.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char fog_light_frag_code[] = {
#embed <fog_light.frag.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char fog_light_vert_code[] = {
#embed <fog_light.vert.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char fullscreen_vert_code[] = {
#embed <fullscreen.vert.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char level_vert_code[] = {
#embed <level.vert.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char level_frag_code[] = {
#embed <level.frag.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char mirror_frag_code[] = {
#embed <mirror.frag.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char particle_sort_comp_code[] = {
#embed <particle_sort.comp.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char particles_comp_code[] = {
#embed <particles.comp.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char particles_frag_code[] = {
#embed <particles.frag.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char particles_vert_code[] = {
#embed <particles.vert.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char shadow_vert_code[] = {
#embed <shadow.vert.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char tonemap_frag_code[] = {
#embed <tonemap.frag.spv>
};

// clang-format on

[[nodiscard]] inline std::span<const std::byte> bloom_down_frag() noexcept
{
    return std::as_bytes(std::span{bloom_down_frag_code});
}
[[nodiscard]] inline std::span<const std::byte> bloom_up_frag() noexcept
{
    return std::as_bytes(std::span{bloom_up_frag_code});
}
[[nodiscard]] inline std::span<const std::byte> bolt_frag() noexcept
{
    return std::as_bytes(std::span{bolt_frag_code});
}
[[nodiscard]] inline std::span<const std::byte> bolt_vert() noexcept
{
    return std::as_bytes(std::span{bolt_vert_code});
}
[[nodiscard]] inline std::span<const std::byte> corona_comp() noexcept
{
    return std::as_bytes(std::span{corona_comp_code});
}
[[nodiscard]] inline std::span<const std::byte> corona_frag() noexcept
{
    return std::as_bytes(std::span{corona_frag_code});
}
[[nodiscard]] inline std::span<const std::byte> corona_vert() noexcept
{
    return std::as_bytes(std::span{corona_vert_code});
}
[[nodiscard]] inline std::span<const std::byte> cull_early_comp() noexcept
{
    return std::as_bytes(std::span{cull_early_comp_code});
}
[[nodiscard]] inline std::span<const std::byte> cull_late_comp() noexcept
{
    return std::as_bytes(std::span{cull_late_comp_code});
}
[[nodiscard]] inline std::span<const std::byte> depth_pyramid_comp() noexcept
{
    return std::as_bytes(std::span{depth_pyramid_comp_code});
}
[[nodiscard]] inline std::span<const std::byte> fog_light_frag() noexcept
{
    return std::as_bytes(std::span{fog_light_frag_code});
}
[[nodiscard]] inline std::span<const std::byte> fog_light_vert() noexcept
{
    return std::as_bytes(std::span{fog_light_vert_code});
}
[[nodiscard]] inline std::span<const std::byte> fullscreen_vert() noexcept
{
    return std::as_bytes(std::span{fullscreen_vert_code});
}
[[nodiscard]] inline std::span<const std::byte> level_vert() noexcept
{
    return std::as_bytes(std::span{level_vert_code});
}
[[nodiscard]] inline std::span<const std::byte> level_frag() noexcept
{
    return std::as_bytes(std::span{level_frag_code});
}
[[nodiscard]] inline std::span<const std::byte> mirror_frag() noexcept
{
    return std::as_bytes(std::span{mirror_frag_code});
}
[[nodiscard]] inline std::span<const std::byte> particle_sort_comp() noexcept
{
    return std::as_bytes(std::span{particle_sort_comp_code});
}
[[nodiscard]] inline std::span<const std::byte> particles_comp() noexcept
{
    return std::as_bytes(std::span{particles_comp_code});
}
[[nodiscard]] inline std::span<const std::byte> particles_frag() noexcept
{
    return std::as_bytes(std::span{particles_frag_code});
}
[[nodiscard]] inline std::span<const std::byte> particles_vert() noexcept
{
    return std::as_bytes(std::span{particles_vert_code});
}
[[nodiscard]] inline std::span<const std::byte> shadow_vert() noexcept
{
    return std::as_bytes(std::span{shadow_vert_code});
}
[[nodiscard]] inline std::span<const std::byte> tonemap_frag() noexcept
{
    return std::as_bytes(std::span{tonemap_frag_code});
}

} // namespace gdemo::shaders
