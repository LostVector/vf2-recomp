#pragma once

#include <algorithm>
#include <chrono>

class acm_frame_deadline {
public:
    using clock = std::chrono::steady_clock;
    using duration = std::chrono::nanoseconds;
    static constexpr duration period{17385257}; // 57.52 Hz
    static constexpr unsigned max_consecutive_skips = 3;

    bool skip(clock::time_point now, clock::time_point deadline, bool eligible, duration tick = period)
    {
        const bool behind = eligible && now >= deadline + tick;
        rebase = behind && consecutive == max_consecutive_skips;
        rebases += rebase;
        if (behind && !rebase) {
            ++consecutive;
            ++skipped;
            max_consecutive = std::max(max_consecutive, consecutive);
            return true;
        }
        consecutive = 0;
        return false;
    }

    bool stalled() const { return rebase; }

    void simulated(duration work, duration lag)
    {
        worst_sim = std::max(worst_sim, work);
        worst_lag = std::max(worst_lag, lag);
    }

    unsigned skipped = 0, max_consecutive = 0, rebases = 0;
    duration worst_sim{}, worst_lag{};

    void reset_window()
    {
        skipped = max_consecutive = rebases = 0;
        worst_sim = worst_lag = duration::zero();
    }

private:
    unsigned consecutive = 0;
    bool rebase = false;
};
