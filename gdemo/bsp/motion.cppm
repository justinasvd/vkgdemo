// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:motion;

import std;
import glm;
import :entity;
import :pose;

namespace gdemo::bsp
{

/// @brief The path of a model.
export struct motion {
    template <typename T> struct key {
        float time; // In seconds
        T value;
    };

    std::uint32_t model = 0; // Index of a bsp::model

    // At least one of each, in the order of time
    std::vector<key<glm::quat>> rotations;    // About the origin of the model
    std::vector<key<glm::vec3>> translations; // From where the model is at rest

    // Where the motion waits for a trigger before it goes on, in the order of time
    std::vector<float> stops;

    [[nodiscard]] float begin_time() const noexcept
    {
        return std::min(rotations.front().time, translations.front().time);
    }
    [[nodiscard]] float end_time() const noexcept
    {
        return std::max(rotations.back().time, translations.back().time);
    }

    /// @brief Samples the path once. Before and after it, the ends stay in place.
    [[nodiscard]] pose at(std::chrono::duration<double> time) const;

    /// @brief Samples the path as a loop, the last key of which is the first one again.
    [[nodiscard]] pose looped(std::chrono::duration<double> time) const;
};

/// @brief Goes through a text line by line.
class line_reader
{
public:
    explicit line_reader(std::string_view text) noexcept
        : rest_(text)
    {
    }

    /// @return Nothing at the end
    [[nodiscard]] std::optional<std::string_view> next() noexcept
    {
        if (rest_.empty()) {
            return std::nullopt;
        }
        const std::size_t end = std::min(rest_.find('\n'), rest_.size());
        const std::string_view line = rest_.substr(0, end);
        rest_.remove_prefix(std::min(end + 1, rest_.size()));
        return line;
    }

    /// @brief Reads a line that has to start with N numbers.
    template <std::size_t N> [[nodiscard]] std::array<float, N> numbers()
    {
        const auto res = next().and_then(parse_numbers<N>);
        if (!res) {
            throw std::runtime_error{"Malformed keys of a motion"};
        }
        return *res;
    }

private:
    std::string_view rest_;
};

/// @param count_line What follows "Keys": their number, the kind of interpolation, and flags
template <typename T>
[[nodiscard]] static std::vector<motion::key<T>> parse_keys(line_reader& in,
                                                            std::string_view count_line)
{
    static constexpr auto size = static_cast<std::size_t>(T::length());
    static constexpr float max_count = 1 << 16;

    // All the known motions are smooth, so the kind of interpolation is ignored
    const auto counts = parse_numbers<3>(count_line);
    if (!counts || (*counts)[0] < 1.0f || (*counts)[0] > max_count) {
        throw std::runtime_error{"Malformed number of keys in a motion"};
    }
    const auto count = static_cast<std::size_t>((*counts)[0]);

    // Either every key has a time, or there is a line with the first one and the step
    std::optional<std::array<float, 2>> steps;
    if ((*counts)[2] == 2.0f) {
        steps = in.numbers<2>();
    }

    std::vector<motion::key<T>> keys;
    for (std::size_t i = 0; i != count; ++i) {
        std::array<float, size + 1> v;
        if (steps) {
            v[0] = (*steps)[0] + static_cast<float>(i) * (*steps)[1];
            std::ranges::copy(in.numbers<size>(), v.begin() + 1);
        } else {
            v = in.numbers<size + 1>();
        }
        if (!keys.empty() && v[0] <= keys.back().time) {
            throw std::runtime_error{"The keys of a motion are out of order"};
        }
        if constexpr (std::same_as<T, glm::quat>) {
            keys.push_back({v[0], glm::normalize(glm::quat{v[1], v[2], v[3], v[4]})}); // W first
        } else {
            keys.push_back({v[0], T{v[1], v[2], v[3]}});
        }
    }
    return keys;
}

/// @brief Reads the events of a motion, each of which has a line with its time, and one that tells
/// what happens. The others are sounds.
/// @param count_line What follows "TimeKeys": the number of events
[[nodiscard]] static std::vector<float> parse_stops(line_reader& in, std::string_view count_line)
{
    static constexpr float max_count = 1 << 16;
    const auto count = parse_numbers<1>(count_line);
    if (!count || (*count)[0] < 0.0f || (*count)[0] > max_count) {
        throw std::runtime_error{"Malformed number of events in a motion"};
    }
    std::vector<float> stops;
    for (auto i = static_cast<std::size_t>((*count)[0]); i != 0; --i) {
        const float time = in.numbers<1>()[0];
        if (in.next().value_or("").starts_with("SUBM")) { // The next part is a motion of its own
            stops.push_back(time);
        }
    }
    std::ranges::sort(stops);
    return stops;
}

/// @brief Parses the chunk with the motions, which is a text.
/// @exception std::runtime_error It is malformed
[[nodiscard]] std::vector<motion> parse_motions(std::string_view text)
{
    // What follows a word at the start of a line
    const auto after = [](std::string_view line, std::string_view word) {
        return line.starts_with(word) ? std::optional{line.substr(word.size())} : std::nullopt;
    };

    line_reader in{text};
    std::vector<motion> motions;
    bool is_rotation = false;
    while (const auto line = in.next()) {
        if (const auto model = after(*line, "ModelNum ")) {
            const auto index = parse_numbers<1>(*model);
            if (!index || (*index)[0] < 0.0f || (*index)[0] > 65535.0f) {
                throw std::runtime_error{"Malformed model of a motion"};
            }
            motions.push_back({.model = static_cast<std::uint32_t>((*index)[0])});
        } else if (after(*line, "Rotation ")) {
            is_rotation = true;
        } else if (after(*line, "Translation ")) {
            is_rotation = false;
        } else if (const auto keys = after(*line, "Keys "); keys && !motions.empty()) {
            if (is_rotation) {
                motions.back().rotations = parse_keys<glm::quat>(in, *keys);
            } else {
                motions.back().translations = parse_keys<glm::vec3>(in, *keys);
            }
        } else if (const auto events = after(*line, "TimeKeys "); events && !motions.empty()) {
            motions.back().stops = parse_stops(in, *events);
        } // The rest is names
    }

    for (motion& m : motions) {
        if (m.rotations.empty()) {
            m.rotations.push_back({0.0f, glm::identity<glm::quat>()});
        }
        // A full turn may end slightly off, which would show as a twitch in every round
        const glm::quat& first = m.rotations.front().value;
        if (glm::quat& last = m.rotations.back().value; std::abs(glm::dot(first, last)) > 0.9999f) {
            last = first;
        }
        if (m.translations.empty()) {
            m.translations.push_back({0.0f, glm::vec3{0.0f}});
        }
    }
    return motions;
}

/// @brief Whether a path ends where it begins, so that it can go on smoothly.
[[nodiscard]] static bool is_loop(std::span<const motion::key<glm::vec3>> keys) noexcept
{
    return glm::distance(keys.front().value, keys.back().value) < 0.01f;
}
[[nodiscard]] static bool is_loop(std::span<const motion::key<glm::quat>> keys) noexcept
{
    return keys.front().value == keys.back().value; // See parse_motions()
}

/// @brief Four successive keys, and the times in between. The ends of a path that isn't a loop are
/// there twice, so that it starts and stops gently.
template <typename T> struct spline_segment {
    std::array<T, 4> values;
    std::array<float, 3> steps;
    float t; // How far it is from the second key, 0, to the third one, 1
};

/// @param keys At least two
template <typename T>
[[nodiscard]] static spline_segment<T> find_segment(std::span<const motion::key<T>> keys,
                                                    float time)
{
    const std::size_t steps = keys.size() - 1;
    const auto step = [&](std::size_t i) { return keys[i + 1].time - keys[i].time; };

    const auto inner = keys.subspan(1, steps - 1);
    const auto i = static_cast<std::size_t>(
        std::ranges::upper_bound(inner, time, {}, &motion::key<T>::time) - inner.begin());
    spline_segment<T> res{
        .values = {keys[i].value, keys[i].value, keys[i + 1].value, keys[i + 1].value},
        .steps = {step(i), step(i), step(i)},
        .t = std::clamp((time - keys[i].time) / step(i), 0.0f, 1.0f)};
    const bool loops = is_loop(keys); // Then the first and the last key are the same one
    if (loops || i != 0) {
        const std::size_t before = (i + steps - 1) % steps;
        res.values[0] = keys[before].value;
        res.steps[0] = step(before);
    }
    if (loops || i + 1 != steps) {
        const std::size_t after = (i + 1) % steps;
        res.values[3] = keys[after + 1].value;
        res.steps[2] = step(after);
    }
    return res;
}

/// @brief A cubic Hermite spline. The tangents are parallel to the chord between the neighbors.
[[nodiscard]] static glm::vec3 interpolate(const spline_segment<glm::vec3>& s) noexcept
{
    const auto& [p0, p1, p2, p3] = s.values;
    const auto [h0, h1, h2] = s.steps;
    const glm::vec3 m1 = (p2 - p0) * (h1 / (h0 + h1));
    const glm::vec3 m2 = (p3 - p1) * (h1 / (h1 + h2));
    const float t = s.t;
    const float u = 1.0f - t;
    return u * u * ((1.0f + 2.0f * t) * p1 + t * m1) + t * t * ((1.0f + 2.0f * u) * p2 - u * m2);
}

/// @brief Shoemake's spherical quadrangle interpolation.
[[nodiscard]] static glm::quat interpolate(const spline_segment<glm::quat>& s) noexcept
{
    // q and -q are the same rotation, so take the closest ones
    const auto closest = [](const glm::quat& q, const glm::quat& to) {
        return glm::dot(q, to) < 0.0f ? -q : q;
    };
    const glm::quat q1 = s.values[1];
    const glm::quat q0 = closest(s.values[0], q1);
    const glm::quat q2 = closest(s.values[2], q1);
    const glm::quat q3 = closest(s.values[3], q2);

    // The control point of a key, which keeps the speed continuous there
    const auto control = [](const glm::quat& before, const glm::quat& q, const glm::quat& after) {
        const glm::quat back = glm::conjugate(q);
        const auto to_vector = [](const glm::quat& r) { return glm::angle(r) * glm::axis(r); };
        const glm::vec3 v = (to_vector(back * before) + to_vector(back * after)) / -4.0f;
        const float angle = glm::length(v);
        return angle > 0.0f ? q * glm::angleAxis(angle, v / angle) : q;
    };
    // Unlike slerp(), mix() doesn't change signs
    return glm::normalize(glm::mix(glm::mix(q1, q2, s.t),
                                   glm::mix(control(q0, q1, q2), control(q1, q2, q3), s.t),
                                   2.0f * s.t * (1.0f - s.t)));
}

template <typename T>
[[nodiscard]] static T sample(std::span<const motion::key<T>> keys, float time)
{
    return keys.size() < 2 ? keys.front().value : interpolate(find_segment(keys, time));
}

pose motion::at(std::chrono::duration<double> time) const
{
    const auto t = static_cast<float>(time.count());
    return {.position = sample(std::span{translations}, t),
            .orientation = sample(std::span{rotations}, t)};
}

pose motion::looped(std::chrono::duration<double> time) const
{
    const double begin = begin_time();
    const double length = end_time() - begin;
    return at(std::chrono::duration<double>{length > 0.0 ? begin + std::fmod(time.count(), length)
                                                         : begin});
}

} // namespace gdemo::bsp
