// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:frame_rate;

import std;
import :stage_time;

namespace gdemo
{

/// @brief Averages the time between frames, and the GPU time of their stages, over periods that are
/// long enough to read the result.
export class frame_rate
{
public:
    using duration = std::chrono::duration<double>;

    /// @param stages Of any recent frame; times of the same name are added up. May be empty.
    void add_frame(duration since_last, std::span<const stage_time> stages)
    {
        elapsed_ += since_last;
        ++frames_;
        for (const auto& [stage, time] : stages) {
            auto it = std::ranges::find(stage_sums_, stage, &stage_time::stage);
            if (it == stage_sums_.end()) {
                it = stage_sums_.insert(it, {stage, duration::zero()});
            }
            it->time += time;
        }
        timed_frames_ += stages.empty() ? 0 : 1;

        if (elapsed_ >= period) {
            frame_time_ = std::exchange(elapsed_, duration::zero()) / std::exchange(frames_, 0);
            stage_times_ = std::exchange(stage_sums_, {});
            for (stage_time& s : stage_times_) {
                s.time /= timed_frames_;
            }
            timed_frames_ = 0;
        }
    }

    /// @brief The average of the last full period, or nothing during the first one.
    [[nodiscard]] constexpr std::optional<duration> frame_time() const noexcept
    {
        return frame_time_;
    }

    /// @brief The averages of the last full period, in the order in which the stages run.
    /// @return Nothing during the first period, or if the GPU can't tell the time
    [[nodiscard]] std::span<const stage_time> stage_times() const noexcept { return stage_times_; }

private:
    static constexpr duration period{0.5};

    duration elapsed_{0.0};
    int frames_ = 0;
    std::optional<duration> frame_time_;

    std::vector<stage_time> stage_sums_;
    int timed_frames_ = 0;
    std::vector<stage_time> stage_times_;
};

} // namespace gdemo
