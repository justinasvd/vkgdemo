// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:frame_rate;

import std;

namespace gdemo
{

/// @brief Averages the time between frames, over periods that are long enough to read the result.
export class frame_rate
{
public:
    using duration = std::chrono::duration<double>;

    constexpr void add_frame(duration since_last) noexcept
    {
        elapsed_ += since_last;
        ++frames_;
        if (elapsed_ >= period) {
            frame_time_ = std::exchange(elapsed_, duration::zero()) / std::exchange(frames_, 0);
        }
    }

    /// @brief The average of the last full period, or nothing during the first one.
    [[nodiscard]] constexpr std::optional<duration> frame_time() const noexcept
    {
        return frame_time_;
    }

private:
    static constexpr duration period{0.5};

    duration elapsed_{0.0};
    int frames_ = 0;
    std::optional<duration> frame_time_;
};

} // namespace gdemo
