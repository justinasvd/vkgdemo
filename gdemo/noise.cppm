// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:noise;

import std;

namespace gdemo
{

/// @brief Value noise of several octaves, which repeats at the edges.
/// @param size Width and height in texels, a power of two and at least 64
/// @return Texels with two independent channels of 8 bits, 127.5 on average
export [[nodiscard]] std::vector<std::byte> cloud_noise(std::uint32_t size)
{
    static constexpr std::uint32_t octaves = 5;
    static constexpr std::uint32_t first_period = 4; // Cells across the image

    const auto hash = [](std::uint32_t x, std::uint32_t y, std::uint32_t seed) {
        std::uint32_t h = x * 0x8da6b343u ^ y * 0xd8163841u ^ seed * 0xcb1ab31fu;
        h = (h ^ h >> 15) * 0x2c1b3c6du;
        h = (h ^ h >> 12) * 0x297a2d39u;
        return static_cast<float>((h ^ h >> 15) >> 8) / 16777215.0f;
    };
    const auto smooth = [](float t) { return t * t * (3.0f - 2.0f * t); };

    std::vector<std::byte> texels;
    texels.reserve(std::size_t{size} * size * 2);
    for (std::uint32_t y = 0; y != size; ++y) {
        for (std::uint32_t x = 0; x != size; ++x) {
            for (std::uint32_t channel = 0; channel != 2; ++channel) {
                float sum = 0.0f;
                float weight = 1.0f;
                float total = 0.0f;
                for (std::uint32_t octave = 0; octave != octaves; ++octave) {
                    const std::uint32_t period = first_period << octave;
                    const std::uint32_t cell = size / period;
                    const std::uint32_t seed = 2 * octave + channel;
                    const std::uint32_t x0 = x / cell;
                    const std::uint32_t y0 = y / cell;
                    const std::uint32_t x1 = (x0 + 1) % period;
                    const std::uint32_t y1 = (y0 + 1) % period;
                    const float s =
                        smooth(static_cast<float>(x % cell) / static_cast<float>(cell));
                    const float t =
                        smooth(static_cast<float>(y % cell) / static_cast<float>(cell));
                    sum += weight * std::lerp(std::lerp(hash(x0, y0, seed), hash(x1, y0, seed), s),
                                              std::lerp(hash(x0, y1, seed), hash(x1, y1, seed), s),
                                              t);
                    total += std::exchange(weight, 0.5f * weight);
                }
                // Octaves average out, so this makes up for some of the lost contrast
                const float value = std::clamp(0.5f + 1.5f * (sum / total - 0.5f), 0.0f, 1.0f);
                texels.push_back(static_cast<std::byte>(std::lround(255.0f * value)));
            }
        }
    }
    return texels;
}

} // namespace gdemo
