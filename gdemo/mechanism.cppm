// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:mechanism;

import std;

namespace gdemo
{

/// @brief A point on the time line of a motion.
export using motion_time = std::chrono::duration<double>;

/// @brief A part of a motion that is gone through without a stop.
export struct motion_leg {
    motion_time begin{0};
    motion_time end{0};  // Comes before `begin` if this part is played backward
    motion_time rest{0}; // How long something automatic waits before it goes on from `end`
};

/// @brief Runs through the legs of a motion, one each time that it is told to, and then starts
/// over.
/// @details It knows nothing of the motion itself, only when to be where on its time line.
export class mechanism
{
public:
    /// @param legs At least one
    constexpr explicit mechanism(std::vector<motion_leg> legs)
        : legs_(std::move(legs))
        , now_(legs_.at(0).begin)
    {
    }

    [[nodiscard]] constexpr motion_time now() const noexcept { return now_; }
    [[nodiscard]] constexpr bool is_moving() const noexcept { return state_ != state::resting; }

    /// @brief Whether it is at rest where it was in the beginning.
    [[nodiscard]] constexpr bool is_home() const noexcept { return !is_moving() && leg_ == 0; }

    /// @brief Starts the next leg.
    /// @return Whether it was at rest. Otherwise nothing changes.
    constexpr bool start() noexcept
    {
        if (is_moving()) {
            return false;
        }
        now_ = legs_[leg_].begin; // It may have rested at another point with the same pose
        state_ = state::moving;
        return true;
    }

    /// @brief Works as an automatic door with two legs, which open and close it.
    /// @param is_wanted_open Whether someone is there
    /// @param dt The time since the last call
    constexpr void attend(bool is_wanted_open, motion_time dt) noexcept
    {
        const bool is_closing = leg_ != 0;
        if (is_moving()) {
            if (is_closing && is_wanted_open) {
                state_ = state::turned_back;
            }
        } else if (!is_closing) {
            if (is_wanted_open) {
                start();
            }
        } else if (is_wanted_open) {
            rested_ = motion_time{0};
        } else if (rested_ += dt; rested_ >= legs_[leg_ - 1].rest) {
            start();
        }
    }

    /// @brief Goes back the way that it came, unless it is at rest. Doing this twice changes
    /// nothing.
    constexpr void reverse() noexcept
    {
        if (is_moving()) {
            state_ = state_ == state::moving ? state::turned_back : state::moving;
        }
    }

    /// @return Where advance() gets to
    [[nodiscard]] constexpr motion_time next(motion_time dt) const noexcept
    {
        if (!is_moving()) {
            return now_;
        }
        const motion_time to = goal();
        return to > now_ ? std::min(now_ + dt, to) : std::max(now_ - dt, to);
    }

    constexpr void advance(motion_time dt) noexcept
    {
        now_ = next(dt);
        if (is_moving() && now_ == goal()) {
            if (state_ == state::moving) {
                leg_ = (leg_ + 1) % legs_.size();
            }
            state_ = state::resting;
            rested_ = motion_time{0};
        }
    }

private:
    enum class state : std::uint8_t { resting, moving, turned_back };

    [[nodiscard]] constexpr motion_time goal() const noexcept
    {
        return state_ == state::moving ? legs_[leg_].end : legs_[leg_].begin;
    }

    std::vector<motion_leg> legs_;
    std::size_t leg_ = 0; // The current one, or the next one while at rest
    motion_time now_;
    motion_time rested_{0};
    state state_ = state::resting;
};

} // namespace gdemo
