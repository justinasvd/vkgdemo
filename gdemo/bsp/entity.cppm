// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:entity;

import std;

namespace gdemo::bsp
{

/// @brief What the level editor knows of a thing in the level, by property. Everything is a string.
export using entity = std::map<std::string, std::string, std::less<>>;

/// @return The value of a property; empty if the entity doesn't have it
export [[nodiscard]] std::string_view value(const entity& ent, std::string_view key) noexcept
{
    const auto it = ent.find(key);
    return it != ent.end() ? std::string_view{it->second} : std::string_view{};
}

/// @brief Parses a property that consists of numbers, with spaces or commas between them.
/// @return Nothing if there are fewer than N numbers, or if one of them isn't finite
export template <std::size_t N = 1>
[[nodiscard]] std::optional<std::array<float, N>> numbers(const entity& ent, std::string_view key)
{
    std::string_view rest = value(ent, key);
    std::array<float, N> res;
    for (float& number : res) {
        rest.remove_prefix(std::min(rest.find_first_not_of(" ,"), rest.size()));
        const auto [end, ec] = std::from_chars(rest.data(), rest.data() + rest.size(), number);
        if (ec != std::errc{} || !std::isfinite(number)) {
            return std::nullopt;
        }
        rest.remove_prefix(static_cast<std::size_t>(end - rest.data()));
    }
    return res;
}

/// @brief Compares names the way Genesis3D does, which ignores the case of ASCII letters.
export [[nodiscard]] constexpr bool same_name(std::string_view lhs, std::string_view rhs) noexcept
{
    const auto lower = [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    };
    return std::ranges::equal(lhs, rhs, {}, lower, lower);
}

} // namespace gdemo::bsp
