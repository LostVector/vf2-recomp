#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop;
static void finish(int signal_number) { stop = signal_number; }

static int64_t monotonic_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int alive(pid_t pid) {
    char path[64], line[512];
    snprintf(path, sizeof path, "/proc/%ld/stat", (long)pid);
    FILE *file = fopen(path, "r");
    if (!file) return 0;
    char *end = fgets(line, sizeof line, file) ? strrchr(line, ')') : NULL;
    fclose(file);
    return end && end[1] == ' ' && end[2] != 'Z' && end[2] != 'X';
}

static volatile uint32_t *map(uint32_t address, int writable) {
    int fd = open("/dev/mem", (writable ? O_RDWR : O_RDONLY) | O_SYNC | O_CLOEXEC);
    if (fd < 0) return MAP_FAILED;
    void *region = mmap(NULL, 4096, PROT_READ | (writable ? PROT_WRITE : 0), MAP_SHARED, fd, address);
    close(fd);
    return region;
}

static int stock(volatile uint32_t *mbus) {
    for (unsigned word = 0x10 / 4; word <= 0x8c / 4; ++word)
        if (mbus[word] != 0) return 0;
    return mbus[0x90 / 4] == 0x400 && mbus[0x94 / 4] == 0xffff &&
           mbus[0x98 / 4] == 0 && mbus[0x9c / 4] == 0;
}

int main(int argc, char **argv) {
    int verify = argc == 2 && !strcmp(argv[1], "verify");
    int session = argc == 5 && !strcmp(argv[1], "on-session");
    if (!verify && (argc != 5 || (!session && strcmp(argv[1], "on") && strcmp(argv[1], "off")))) return 2;
    int trial = session || (!verify && !strcmp(argv[1], "on"));
    struct sigaction action = { .sa_handler = finish };
    sigemptyset(&action.sa_mask);
    sigaction(SIGHUP, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGQUIT, &action, NULL);
    volatile uint32_t *mbus = map(0x01c62000, trial);
    if (mbus == MAP_FAILED) return 3;
    volatile uint32_t *priority = mbus + 0x98 / 4;
    if (!stock(mbus)) {
        printf("VERIFY FAIL mapr=%08x\n", *priority);
        return 4;
    }
    if (verify) {
        printf("VERIFY PASS mapr=%08x\n", *priority);
        return 0;
    }
    pid_t pid = strtol(argv[2], NULL, 10);
    volatile uint32_t *display = map(0x01c0c000, 0);
    struct stat lease;
    if (display == MAP_FAILED || stat(argv[3], &lease) || pid <= 1 || !alive(pid) || stop)
        return 5;
    if (!freopen(argv[4], "w", stdout)) return 6;
    setvbuf(stdout, NULL, _IONBF, 0);
    uint32_t saved = *priority;
    printf("SAVE %08x\n", saved);
    if (fflush(stdout) || fdatasync(fileno(stdout)) || stop || saved != 0 || !alive(pid)) return 7;
    uint32_t expected = saved | (unsigned)trial;
    int64_t start = monotonic_ms(), refreshed = start;
    if (trial) *priority = expected;
    __sync_synchronize();
    printf("APPLY %08x\n", *priority);
    unsigned samples = 0, bit31 = 0;
    uint32_t debug_or = 0;
    const char *reason = "MAPR changed";
    while (*priority == expected) {
        if (stop) { reason = "signal"; break; }
        if (!alive(pid)) { reason = "game exited"; break; }
        int64_t now = monotonic_ms();
        struct stat changed;
        if (!stat(argv[3], &changed) &&
            (changed.st_mtim.tv_sec != lease.st_mtim.tv_sec ||
             changed.st_mtim.tv_nsec != lease.st_mtim.tv_nsec)) {
            lease = changed;
            refreshed = now;
        }
        if (now - refreshed > 30000 || (!session && now - start > 210000)) { reason = "lease expired"; break; }
        uint32_t debug = display[0xfc / 4];
        debug_or |= debug;
        bit31 += debug >> 31;
        samples++;
        struct timespec interval = {0, 100000000};
        nanosleep(&interval, NULL);
    }
    uint32_t current = *priority;
    if (trial && ((current ^ saved) & 1)) *priority = (current & ~1u) | (saved & 1u);
    __sync_synchronize();
    int restored = *priority == saved && stock(mbus);
    printf("TCON samples=%u debug_or=%08x bit31_samples=%u\n", samples, debug_or, bit31);
    printf("RESTORE %08x saved=%08x reason=%s\n", *priority, saved, reason);
    printf("VERIFY %s\n", restored ? "PASS" : "FAIL");
    return restored && !strcmp(reason, "game exited") ? 0 : 8;
}
