#pragma once

#include <cstdlib>

#if defined(__linux__) && defined(__arm__) && !defined(MODEL2_ORIGINAL)
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <new>
#include <pthread.h>
#include <sched.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>

namespace vf2_mali {
struct thread_start {
    void *(*routine)(void *);
    void *argument;
    std::atomic<unsigned> owners{2};
    std::atomic<pid_t> tid{0};

    void release()
    {
        if (owners.fetch_sub(1, std::memory_order_acq_rel) == 1)
            delete this;
    }
};

inline std::vector<pid_t> process_threads()
{
    std::vector<pid_t> tids;
    DIR *tasks = opendir("/proc/self/task");
    if (!tasks)
        return tids;
    while (const dirent *entry = readdir(tasks)) {
        char *end;
        const long tid = std::strtol(entry->d_name, &end, 10);
        if (tid > 0 && *end == '\0')
            tids.push_back(static_cast<pid_t>(tid));
    }
    closedir(tasks);
    return tids;
}

inline bool is_mali_start(void *(*routine)(void *))
{
    Dl_info info{};
    if (!dladdr(reinterpret_cast<void *>(routine), &info) || !info.dli_fname)
        return false;
    const char *slash = std::strrchr(info.dli_fname, '/');
    return std::strcmp(slash ? slash + 1 : info.dli_fname, "libMali.so") == 0;
}

inline void *observe_start(void *argument)
{
    auto *start = static_cast<thread_start *>(argument);
    const auto routine = start->routine;
    void *original_argument = start->argument;
    start->tid.store(static_cast<pid_t>(syscall(SYS_gettid)), std::memory_order_release);
    start->release();
    return routine(original_argument);
}

struct capture {
    std::array<thread_start *, 8> starts{};
    size_t count = 0;
    bool overflow = false;

    ~capture()
    {
        for (size_t i = 0; i < count; ++i)
            starts[i]->release();
    }
};

inline thread_local capture *egl_starts = nullptr;

template<class Open>
bool initialize(Open open)
{
    static const bool promote = [] {
        const char *value = std::getenv("VF2_MALI_WORKER_FIFO6");
        return value && std::strcmp(value, "1") == 0;
    }();
    if (!promote)
        return open();

    const auto before = process_threads();
    if (before.empty())
        return open();

    capture starts;
    egl_starts = &starts;
    const bool opened = open();
    egl_starts = nullptr;
    if (!opened || starts.overflow)
        return opened;

    const auto after = process_threads();
    pid_t worker = 0;
    for (size_t i = 0; i < starts.count; ++i) {
        const pid_t tid = starts.starts[i]->tid.load(std::memory_order_acquire);
        if (!tid || std::find(before.begin(), before.end(), tid) != before.end() ||
            std::find(after.begin(), after.end(), tid) == after.end())
            continue;
        if (worker)
            return opened;
        worker = tid;
    }
    if (worker) {
        const sched_param priority{6};
        if (sched_setscheduler(worker, SCHED_FIFO, &priority) == 0)
            std::fprintf(stderr, "VF2_MALI_WORKER tid=%d policy=SCHED_FIFO priority=6\n", worker);
        else
            std::fprintf(stderr, "VF2_MALI_WORKER tid=%d scheduler_error=%d\n", worker, errno);
    }
    return opened;
}
} // namespace vf2_mali

// EGL calls the exported entry point. All other pthread creation passes through.
extern "C" __attribute__((visibility("default")))
int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*routine)(void *), void *argument) noexcept
{
    static const auto real = reinterpret_cast<decltype(&pthread_create)>(
        dlsym(RTLD_NEXT, "pthread_create"));
    if (!real)
        return EAGAIN;

    auto *capture = vf2_mali::egl_starts;
    if (!capture || !vf2_mali::is_mali_start(routine))
        return real(thread, attr, routine, argument);

    if (capture->count == capture->starts.size()) {
        capture->overflow = true;
        return real(thread, attr, routine, argument);
    }
    auto *start = new(std::nothrow) vf2_mali::thread_start{routine, argument};
    if (!start) {
        capture->overflow = true;
        return real(thread, attr, routine, argument);
    }
    const int result = real(thread, attr, vf2_mali::observe_start, start);
    if (result)
        delete start;
    else
        capture->starts[capture->count++] = start;
    return result;
}
#else
namespace vf2_mali {
template<class Open>
bool initialize(Open open) { return open(); }
}
#endif
