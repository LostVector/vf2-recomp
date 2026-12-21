#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <vector>

// The main loop owns the frame ring. Audio threads only take a lock when
// ALSA reports a discontinuity. File I/O happens when the frontend exits.
class acm_audio_telemetry {
public:
    using clock = std::chrono::steady_clock;
    enum activity : unsigned { upload = 1, preload = 2, readback = 4 };

    explicit acm_audio_telemetry(const char *path) : path_(path) { active_ = this; }
    ~acm_audio_telemetry()
    {
        if (path_) {
            collect(clock::now(), true);
            if (FILE *file = std::fopen(path_, "w")) {
                for (const auto &r : results_) {
                    std::fprintf(file,
                        "ACM_AUDIO %.6f frame=%u pcm_rc=%d queue_before=%u pcm_delay=%ld pcm_age_ms=%lld recover_rc=%d recovery_ms=%.3f sim_gap_ms=%.3f present_gap_ms=%.3f sim_work_ms=%.3f upload_path=%u preload=%u readback=%u complete=%u\n",
                        r.e.time * 1e-9, r.e.frame, r.e.code, r.e.queued, r.e.delay,
                        static_cast<long long>(r.e.delay_age), r.e.recovery_rc,
                        r.e.recovery * 1e-6, r.frame_gap * 1e-6, r.present_gap * 1e-6,
                        r.sim_work * 1e-6, !!(r.flags & upload), !!(r.flags & preload),
                        !!(r.flags & readback), r.complete);
                }
                std::fclose(file);
            }
        }
        active_ = nullptr;
    }

    void begin(unsigned frame, clock::time_point at)
    {
        if (!path_) return;
        frame_.store(frame, std::memory_order_relaxed);
        const auto timestamp = ns(at);
        current_ = {timestamp, previous_ ? timestamp - previous_ : 0, 0, 0, 0, 0};
        previous_ = timestamp;
    }

    void end(clock::time_point present, int64_t sim_work, unsigned flags)
    {
        if (!path_) return;
        if (present != clock::time_point{}) {
            current_.present = ns(present);
            if (previous_present_) current_.present_gap = current_.present - previous_present_;
            previous_present_ = current_.present;
        }
        current_.sim_work = sim_work;
        current_.flags = flags;
        frames_[index_++ % frames_.size()] = current_;
        if (pending_.load(std::memory_order_relaxed)) collect(clock::now(), false);
    }

    static unsigned current_frame()
    {
        return active_ ? active_->frame_.load(std::memory_order_relaxed) : 0;
    }

    static void record(clock::time_point start, clock::time_point finish, unsigned frame,
                       int code, unsigned queue, long delay, clock::time_point delay_at,
                       int recovery_rc)
    {
        auto *self = active_;
        if (!self || !self->path_) return;
        const auto at = ns(start);
        std::lock_guard guard(self->mutex_);
        self->events_.push_back({at, ns(finish)-at, delay_at == clock::time_point{} ? -1 :
                                 (at-ns(delay_at))/1000000,
                                 frame, code, queue, delay, recovery_rc});
        self->pending_.store(true, std::memory_order_relaxed);
    }

private:
    static constexpr int64_t second = 1000000000;
    struct sample {
        int64_t time = 0, gap = 0, present = 0, present_gap = 0, sim_work = 0;
        unsigned flags = 0;
    };
    struct event {
        int64_t time, recovery, delay_age;
        unsigned frame;
        int code;
        unsigned queued;
        long delay;
        int recovery_rc;
    };
    struct result {
        event e;
        int64_t frame_gap = 0, present_gap = 0, sim_work = 0;
        unsigned flags = 0, complete = 0;
    };

    static int64_t ns(clock::time_point at)
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(at.time_since_epoch()).count();
    }

    void collect(clock::time_point now, bool exiting)
    {
        const auto at = ns(now);
        std::lock_guard guard(mutex_);
        while (!events_.empty() && (exiting || at - events_.front().time >= second)) {
            result out{events_.front()};
            const auto low = out.e.time - second, high = out.e.time + second;
            out.complete = at >= high && index_ &&
                frames_[index_ < frames_.size() ? 0 : index_ % frames_.size()].time <= low;
            for (const auto &frame : frames_) {
                if (!frame.time) continue;
                if (frame.time >= low && frame.time - frame.gap <= high)
                    out.frame_gap = std::max(out.frame_gap, frame.gap);
                if (frame.present >= low && frame.present - frame.present_gap <= high)
                    out.present_gap = std::max(out.present_gap, frame.present_gap);
                if (frame.time >= low && frame.time <= high) {
                    out.sim_work = std::max(out.sim_work, frame.sim_work);
                    out.flags |= frame.flags;
                }
            }
            results_.push_back(out);
            events_.erase(events_.begin());
        }
        pending_.store(!events_.empty(), std::memory_order_relaxed);
    }

    inline static acm_audio_telemetry *active_ = nullptr;
    const char *path_;
    std::array<sample, 512> frames_{};
    sample current_{};
    size_t index_ = 0;
    int64_t previous_ = 0, previous_present_ = 0;
    std::atomic<unsigned> frame_{0};
    std::atomic<bool> pending_{false};
    std::mutex mutex_;
    std::vector<event> events_;
    std::vector<result> results_;
};
