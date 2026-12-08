/*
 * evlog - log every input event from every /dev/input/event* device.
 *
 * Diagnostic helper for the AC Mini power switch. Two modes:
 *
 *   evlog        every event, one line each (diagnostics)
 *   evlog -p     only KEY_POWER, as "power code=116 value=N" (the resident
 *                supervisor's power watcher; evdev delivers to every reader,
 *                so this does not steal events from the menu or the frontend)
 *
 * Output is one line per event, flushed immediately:
 *
 *   [   12.345678] event1 "gpio-keys-polled" type=1 code=116 value=0
 *
 * Build statically for the console:
 *   arm-linux-gnueabihf-gcc -O2 -static -mcpu=cortex-a7 evlog.c -o evlog
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define MAX_DEV 64

struct dev {
    int fd;
    char node[64];
    char name[128];
};

static struct dev devs[MAX_DEV];
static int ndev;
static int power_only;

static double monotonic(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void add_dev(const char *node)
{
    int i;
    for (i = 0; i < ndev; i++)
        if (strcmp(devs[i].node, node) == 0)
            return;
    if (ndev >= MAX_DEV)
        return;

    int fd = open(node, O_RDONLY | O_NONBLOCK);
    if (fd < 0)
        return;

    struct dev *d = &devs[ndev];
    d->fd = fd;
    snprintf(d->node, sizeof(d->node), "%s", node);
    d->name[0] = '\0';
    if (ioctl(fd, EVIOCGNAME(sizeof(d->name) - 1), d->name) < 0)
        snprintf(d->name, sizeof(d->name), "?");
    ndev++;

    if (!power_only) {
        fprintf(stdout, "[%12.6f] %s \"%s\" opened\n",
                monotonic(), d->node, d->name);
        fflush(stdout);
    }
}

static void scan(void)
{
    glob_t g;
    if (glob("/dev/input/event*", 0, NULL, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc; i++)
            add_dev(g.gl_pathv[i]);
        globfree(&g);
    }
}

int main(int argc, char **argv)
{
    struct pollfd pfd[MAX_DEV];

    if (argc > 1 && strcmp(argv[1], "-p") == 0)
        power_only = 1;

    setvbuf(stdout, NULL, _IOLBF, 0);
    scan();
    if (ndev == 0 && !power_only)
        fprintf(stdout, "[%12.6f] no input devices yet\n", monotonic());

    for (;;) {
        int n = 0;
        for (int i = 0; i < ndev; i++) {
            pfd[n].fd = devs[i].fd;
            pfd[n].events = POLLIN;
            pfd[n].revents = 0;
            n++;
        }

        int ready = poll(pfd, n, 1000);
        if (ready < 0 && errno != EINTR)
            break;

        for (int i = 0; i < ndev; i++) {
            if (!(pfd[i].revents & (POLLIN | POLLERR | POLLHUP)))
                continue;
            struct input_event ev;
            while (read(devs[i].fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
                if (power_only) {
                    if (ev.type == EV_KEY && ev.code == KEY_POWER)
                        fprintf(stdout, "power code=%u value=%d\n",
                                ev.code, ev.value);
                } else {
                    fprintf(stdout,
                            "[%12.6f] %s \"%s\" type=%u code=%u value=%d\n",
                            monotonic(), devs[i].node, devs[i].name,
                            ev.type, ev.code, ev.value);
                }
            }
        }
        fflush(stdout);

        /* Pick up devices that appeared after the first scan. */
        scan();
    }

    return 0;
}
