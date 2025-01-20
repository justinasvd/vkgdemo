// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:fixed_timestep;

import std;

namespace gdemo
{

/// @brief Splits frames of any length into steps of the same length, so that a simulation doesn't
/// depend on the frame rate.
export class fixed_timestep
{
public:
    using duration = std::chrono::nanoseconds;

    /// @param tick Length of a step, more than zero
    constexpr explicit fixed_timestep(duration tick) noexcept
        : tick_(tick)
    {
    }

    /// @brief Calls `step` with the length of a step, for each one that fits. The rest of the time
    /// is carried over.
    /// @return The part of a step that is carried over, from 0 up to but not including 1
    template <std::invocable<std::chrono::duration<float>> Step>
    float advance(duration elapsed, Step&& step)
    {
        pending_ += elapsed;
        while (pending_ >= tick_) {
            pending_ -= tick_;
            std::invoke(step, std::chrono::duration<float>{tick_});
        }
        return std::chrono::duration<float>{pending_} / std::chrono::duration<float>{tick_};
    }

private:
    duration tick_;
    duration pending_{0};
};

} // namespace gdemo
