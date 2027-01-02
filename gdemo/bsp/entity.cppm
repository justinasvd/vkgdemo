// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:entity;

import std;
import glm;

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

/// @brief Parses numbers with spaces or commas between them.
/// @return Nothing if `text` starts with fewer than N numbers, or if one of them isn't finite
export template <std::size_t N>
[[nodiscard]] std::optional<std::array<float, N>> parse_numbers(std::string_view text)
{
    std::string_view rest = text;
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

/// @brief Parses a property that consists of numbers.
/// @return Like parse_numbers()
export template <std::size_t N = 1>
[[nodiscard]] std::optional<std::array<float, N>> numbers(const entity& ent, std::string_view key)
{
    return parse_numbers<N>(value(ent, key));
}

/// @overload
export [[nodiscard]] std::optional<glm::vec3> vec3(const entity& ent, std::string_view key)
{
    return numbers<3>(ent, key).transform(
        [](const auto& v) { return glm::vec3{v[0], v[1], v[2]}; });
}

/// @return How long a fountain of particles works once it has been triggered, in seconds, or
/// nothing if it always does
export [[nodiscard]] std::optional<float> burst_length(const entity& spout)
{
    const float length = numbers(spout, "TotalLife").value_or(std::array{0.0f})[0];
    return length > 0.0f ? std::optional{length} : std::nullopt;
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
