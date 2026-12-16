#pragma once

#include <algorithm>
#include <chrono>

class acm_frame_deadline {
public:
    using clock = std::chrono::steady_clock;
    using duration = std::chrono::nanoseconds;
    static constexpr duration period{17385257}; // 57.52 Hz
    static constexpr unsigned max_consecutive_skips = 3;

    bool skip(clock::time_point now, clock::time_point deadline, bool eligible)
    {
        if (eligible && consecutive < max_consecutive_skips &&
                now + render_cost + std::chrono::microseconds(500) > deadline) {
            ++consecutive;
            ++skipped;
            max_consecutive = std::max(max_consecutive, consecutive);
            return true;
        }
        consecutive = 0;
        return false;
    }

    void rendered(duration work)
    {
        // React immediately to a costly scene and discount an isolated
        // spike only after seeing cheaper frames.
        render_cost = std::max(work, render_cost + (work - render_cost) / 4);
    }

    void simulated(duration work, duration lag)
    {
        worst_sim = std::max(worst_sim, work);
        worst_lag = std::max(worst_lag, lag);
    }

    unsigned skipped = 0, max_consecutive = 0;
    duration worst_sim{}, worst_lag{};

    void reset_window()
    {
        skipped = max_consecutive = 0;
        worst_sim = worst_lag = duration::zero();
    }

private:
    unsigned consecutive = 0;
    duration render_cost{};
};
