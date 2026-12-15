#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>

namespace {
thread_local bool simulation_creation = false;

cpu_set_t simulation_cpus() {
    cpu_set_t mask;
    CPU_ZERO(&mask);
    CPU_SET(1, &mask);
    CPU_SET(2, &mask);
    CPU_SET(3, &mask);
    return mask;
}
}

extern "C" void vf2_mark_simulation_thread_creation(int active) {
    if (!active && simulation_creation) {
        std::fputs("VF2 simulation affinity: no simulation thread was created\n", stderr);
        std::abort();
    }
    simulation_creation = active != 0;
}

extern "C" int pthread_create(pthread_t *thread, const pthread_attr_t *attributes,
                              void *(*entry)(void *), void *argument) noexcept {
    static const auto create = reinterpret_cast<decltype(&pthread_create)>(
        dlsym(RTLD_NEXT, "pthread_create"));
    if (!create) return ENOSYS;
    if (!simulation_creation) return create(thread, attributes, entry, argument);
    simulation_creation = false;

    // The frontend's std::thread uses default pthread attributes. Set only
    // the affinity so the kernel applies it before the new thread runs.
    if (attributes) {
        std::fputs("VF2 simulation affinity: unexpected thread attributes\n", stderr);
        return EINVAL;
    }
    pthread_attr_t configured;
    int status = pthread_attr_init(&configured);
    if (status) return status;

    const auto allowed = simulation_cpus();
    status = pthread_attr_setaffinity_np(&configured, sizeof allowed, &allowed);
    if (!status) status = create(thread, &configured, entry, argument);
    pthread_attr_destroy(&configured);
    if (status) return status;

    cpu_set_t actual;
    if (pthread_getaffinity_np(*thread, sizeof actual, &actual) || !CPU_EQUAL(&allowed, &actual)) {
        std::fputs("VF2 simulation affinity: creation mask verification failed\n", stderr);
        std::abort();
    }
    std::fputs("VF2 simulation affinity: creation mask 0xe\n", stderr);
    return 0;
}
