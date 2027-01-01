// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:level_shaders;

import std;

/// @brief The SPIR-V of the shaders.
namespace gdemo::shaders
{

// SPIR-V is a stream of 32-bit words
alignas(std::uint32_t) inline constexpr unsigned char bloom_down_frag_code[] = {
#embed <bloom_down.frag.spv>
};
alignas(std::uint32_t) inline constexpr unsigned char bloom_up_frag_code[] = {
#embed <bloom_up.frag.spv>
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
alignas(std::uint32_t) inline constexpr unsigned char tonemap_frag_code[] = {
#embed <tonemap.frag.spv>
};

[[nodiscard]] inline std::span<const std::byte> bloom_down_frag() noexcept
{
    return std::as_bytes(std::span{bloom_down_frag_code});
}
[[nodiscard]] inline std::span<const std::byte> bloom_up_frag() noexcept
{
    return std::as_bytes(std::span{bloom_up_frag_code});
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
[[nodiscard]] inline std::span<const std::byte> tonemap_frag() noexcept
{
    return std::as_bytes(std::span{tonemap_frag_code});
}

} // namespace gdemo::shaders
