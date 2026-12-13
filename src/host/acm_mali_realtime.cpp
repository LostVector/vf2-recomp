#include "acm_mali_realtime.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(__linux__) && defined(__arm__) && defined(__ARM_PCS_VFP)
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "../machine/parallel.h"

namespace {
struct task_list {
    std::array<pid_t, 32> ids{};
    size_t size = 0;

    bool contains(pid_t tid) const {
        return std::find(ids.begin(), ids.begin() + size, tid) != ids.begin() + size;
    }
};

task_list process_tasks() {
    task_list tasks;
    DIR *dir = opendir("/proc/self/task");
    if (!dir) return {};
    while (const dirent *entry = readdir(dir)) {
        char *end;
        const long tid = std::strtol(entry->d_name, &end, 10);
        if (tid <= 0 || *end) continue;
        if (tasks.size == tasks.ids.size()) {
            closedir(dir);
            return {};
        }
        tasks.ids[tasks.size++] = static_cast<pid_t>(tid);
    }
    closedir(dir);
    return tasks;
}

pid_t added_task(const task_list &before, const task_list &after) {
    if (!before.size || after.size != before.size + 1) return 0;
    if (!std::all_of(before.ids.begin(), before.ids.begin() + before.size,
                     [&](pid_t tid) { return after.contains(tid); })) return 0;
    return *std::find_if(after.ids.begin(), after.ids.begin() + after.size,
                         [&](pid_t tid) { return !before.contains(tid); });
}

bool is_mali(const Dl_info &info) {
    constexpr const char *stock_mali = "/stock/usr/lib/libMali.so";
    return info.dli_fname && std::strcmp(info.dli_fname, stock_mali) == 0;
}

struct mali_discovery {
    pid_t worker = 0;
    pid_t timer = 0;
    const void *module = nullptr;
    bool ambiguous = false;
};

thread_local mali_discovery *discovery = nullptr;
thread_local unsigned simulation_broadcasts_remaining = 0;
std::atomic<bool> render_fifo = false;
bool affinity_control = false;
bool promote_pool = false;
pid_t renderer = 0;
mali_discovery mali_helpers;

bool record_mali_helpers(const mali_discovery &found, const task_list &before) {
    const auto after = process_tasks();
    if (found.ambiguous || !found.worker || !found.timer || found.worker == found.timer ||
        !before.size || after.size != before.size + 2 ||
        before.contains(found.worker) || before.contains(found.timer) ||
        !after.contains(found.worker) || !after.contains(found.timer) ||
        !std::all_of(before.ids.begin(), before.ids.begin() + before.size,
                     [&](pid_t tid) { return after.contains(tid); })) {
        std::fprintf(stderr, "Daytona Mali FIFO skipped: helper identity was ambiguous\n");
        return false;
    }
    mali_helpers = found;
    renderer = static_cast<pid_t>(syscall(SYS_gettid));
    return true;
}

bool set_mali_policy() {
    const std::array<pid_t, 3> tasks{mali_helpers.worker, mali_helpers.timer, renderer};
    const std::array<sched_param, 3> policy{{{2}, {2}, {1}}};
    for (pid_t tid : tasks) {
        sched_param prior{};
        if (sched_getscheduler(tid) != SCHED_OTHER || sched_getparam(tid, &prior) ||
            prior.sched_priority != 0) {
            std::fprintf(stderr, "Daytona Mali FIFO skipped: unexpected scheduler on TID %d\n", tid);
            return false;
        }
    }
    std::array<pthread_t, 2> pool{};
    if (promote_pool) {
        if (process_tasks().size != 8 || !row_pool::get().two_worker_handles(pool)) {
            std::fprintf(stderr, "Daytona RMP FIFO skipped: expected two existing pool workers\n");
            return false;
        }
        for (pthread_t worker : pool) {
            int current;
            sched_param prior{};
            if (pthread_getschedparam(worker, &current, &prior) ||
                current != SCHED_OTHER || prior.sched_priority != 0) {
                std::fprintf(stderr, "Daytona RMP FIFO skipped: unexpected pool scheduler\n");
                return false;
            }
        }
    }
    const sched_param normal{};
    size_t pool_changed = 0;
    auto restore_pool = [&] {
        while (pool_changed != 0) {
            const int result = pthread_setschedparam(pool[--pool_changed], SCHED_OTHER, &normal);
            if (result && result != ESRCH) {
                std::fprintf(stderr, "Daytona RMP FIFO pool rollback failed: %s\n", std::strerror(result));
                std::abort();
            }
        }
    };
    if (promote_pool) {
        const sched_param low{1};
        for (pthread_t worker : pool) {
            const int result = pthread_setschedparam(worker, SCHED_FIFO, &low);
            if (result) {
                restore_pool();
                std::fprintf(stderr, "Daytona RMP FIFO skipped: %s\n", std::strerror(result));
                return false;
            }
            ++pool_changed;
        }
    }
    for (size_t i = 0; i < tasks.size(); ++i) {
        if (!sched_setscheduler(tasks[i], SCHED_FIFO, &policy[i])) continue;
        const int reason = errno;
        bool restored = true;
        while (i != 0) {
            --i;
            if (sched_setscheduler(tasks[i], SCHED_OTHER, &normal) && errno != ESRCH) restored = false;
        }
        restore_pool();
        std::fprintf(stderr, "Daytona Mali FIFO %s: %s\n",
                     restored ? "skipped" : "rollback failed", std::strerror(reason));
        if (!restored) std::abort();
        return false;
    }
    std::fprintf(stderr, "Daytona Mali FIFO active: worker=%d timer=%d render=%d\n",
                 mali_helpers.worker, mali_helpers.timer, renderer);
    if (promote_pool) std::fprintf(stderr, "Daytona RMP FIFO active: two pool workers at FIFO 1\n");
    render_fifo.store(true, std::memory_order_relaxed);
    return true;
}

void apply_after_warmup() {
    const auto simulation = static_cast<pid_t>(syscall(SYS_gettid));
    cpu_set_t prior, allowed;
    CPU_ZERO(&allowed);
    for (int cpu = 1; cpu <= 3; ++cpu) CPU_SET(cpu, &allowed);
    if (sched_getaffinity(simulation, sizeof(prior), &prior)) {
        std::perror("Daytona simulation affinity readback");
        return;
    }
    CPU_AND(&allowed, &allowed, &prior);
    if (!CPU_COUNT(&allowed)) {
        std::fprintf(stderr, "Daytona Mali FIFO skipped: requested simulation masks do not overlap\n");
        return;
    }
    if (sched_setaffinity(simulation, sizeof(allowed), &allowed)) {
        std::perror("Daytona simulation affinity");
        return;
    }
    if (renderer && !set_mali_policy()) {
        if (sched_setaffinity(simulation, sizeof(prior), &prior)) {
            std::perror("Daytona simulation affinity rollback");
            std::abort();
        }
        return;
    }
    std::fprintf(stderr, "Daytona simulation affinity applied at broadcast 1024: tid=%d\n",
                 simulation);
}
}

// These executable symbols interpose libMali's calls during eglInitialize.
extern "C" int pthread_create(pthread_t *thread, const pthread_attr_t *attributes,
                              void *(*entry)(void *), void *arg) noexcept {
    static const auto create = reinterpret_cast<decltype(&pthread_create)>(
        dlsym(RTLD_NEXT, "pthread_create"));
    if (!create) return ENOSYS;
    if (render_fifo.load(std::memory_order_relaxed) && syscall(SYS_gettid) == renderer) {
        int inherit = PTHREAD_INHERIT_SCHED;
        if ((!attributes || !pthread_attr_getinheritsched(attributes, &inherit)) &&
            inherit == PTHREAD_INHERIT_SCHED)
            std::fprintf(stderr, "Daytona Mali FIFO: thread created with inherited policy after warmup\n");
    }
    if (!discovery) return create(thread, attributes, entry, arg);
    Dl_info caller{}, worker{};
    const auto address = reinterpret_cast<uintptr_t>(entry) & ~uintptr_t{1};
    dladdr(__builtin_return_address(0), &caller);
    dladdr(reinterpret_cast<void *>(address), &worker);
    if (!is_mali(caller)) return create(thread, attributes, entry, arg);
    // This offset is arch_worker_thread in the stocked ARM Mali library.
    if (caller.dli_fbase != worker.dli_fbase ||
        address - reinterpret_cast<uintptr_t>(worker.dli_fbase) != 0xa3624 ||
        discovery->worker || discovery->timer) {
        discovery->ambiguous = true;
        return create(thread, attributes, entry, arg);
    }
    const auto before = process_tasks();
    const int result = create(thread, attributes, entry, arg);
    const int saved_errno = errno;
    if (!result) discovery->worker = added_task(before, process_tasks());
    discovery->module = caller.dli_fbase;
    errno = saved_errno;
    return result;
}

extern "C" int timer_create(clockid_t clock, struct sigevent *event, timer_t *timer) noexcept {
    static const auto create = reinterpret_cast<decltype(&timer_create)>(
        dlsym(RTLD_NEXT, "timer_create"));
    if (!create) {
        errno = ENOSYS;
        return -1;
    }
    if (!discovery) return create(clock, event, timer);
    Dl_info caller{};
    dladdr(__builtin_return_address(0), &caller);
    if (!is_mali(caller)) return create(clock, event, timer);
    if (!event || event->sigev_notify != SIGEV_THREAD || !discovery->worker ||
        discovery->timer || caller.dli_fbase != discovery->module) {
        discovery->ambiguous = true;
        return create(clock, event, timer);
    }
    const auto before = process_tasks();
    const int result = create(clock, event, timer);
    const int saved_errno = errno;
    if (!result) discovery->timer = added_task(before, process_tasks());
    errno = saved_errno;
    return result;
}

extern "C" int pthread_cond_broadcast(pthread_cond_t *condition) noexcept {
    static const auto broadcast = reinterpret_cast<decltype(&pthread_cond_broadcast)>(
        dlsym(RTLD_NEXT, "pthread_cond_broadcast"));
    if (!broadcast) return ENOSYS;
    if (simulation_broadcasts_remaining && --simulation_broadcasts_remaining == 0)
        apply_after_warmup();
    return broadcast(condition);
}
#endif

EGLBoolean acm_initialize_egl(EGLDisplay display, EGLint *major, EGLint *minor) {
    const char *rmp = std::getenv("DAYTONA_RMP_FIFO");
    const bool rmp_enabled = rmp && std::strcmp(rmp, "1") == 0;
#if defined(__linux__) && defined(__arm__) && defined(__ARM_PCS_VFP)
    promote_pool = rmp_enabled;
    const char *control = std::getenv("DAYTONA_SIM_CPU_0E");
    affinity_control = control && std::strcmp(control, "1") == 0;
#endif
    const char *enabled = std::getenv("DAYTONA_MALI_FIFO");
    if (!rmp_enabled && (!enabled || std::strcmp(enabled, "1") != 0))
        return eglInitialize(display, major, minor);
#if defined(__linux__) && defined(__arm__) && defined(__ARM_PCS_VFP)
    const auto before = process_tasks();
    mali_discovery found;
    discovery = &found;
    const EGLBoolean initialized = eglInitialize(display, major, minor);
    discovery = nullptr;
    if (initialized) record_mali_helpers(found, before);
    return initialized;
#else
    std::fprintf(stderr, "Daytona Mali FIFO skipped: unsupported platform\n");
    return eglInitialize(display, major, minor);
#endif
}

void acm_register_simulation_thread() {
#if defined(__linux__) && defined(__arm__) && defined(__ARM_PCS_VFP)
    if (affinity_control || renderer) simulation_broadcasts_remaining = 1024;
#endif
}
