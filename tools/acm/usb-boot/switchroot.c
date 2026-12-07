// Minimal static switch_root for the VF2 USB bridge init.
//
// busybox switch_root (1.30) refuses when the current root is not a ramfs or
// tmpfs, and the bridge init's root is an overlayfs over the stick's squashfs.
// This helper does the same job with the kernel calls only: make the prepared
// directory the root, try to move that mount over "/", then chroot and exec
// the stock init. If MS_MOVE is unavailable the chroot still gives a working
// stock root; the old root simply stays mounted out of sight.
//
// On failure it prints the reason and returns non-zero, so the init can fall
// back to the unmodified nandd root instead of leaving the unit without PID 1.

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/mount.h>

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: switchroot NEW_ROOT NEW_INIT [ARGS...]\n");
        return 2;
    }
    if (chdir(argv[1]) != 0) {
        fprintf(stderr, "switchroot: chdir %s: %s\n", argv[1], strerror(errno));
        return 1;
    }
    if (mount(".", "/", NULL, MS_MOVE, NULL) != 0)
        fprintf(stderr, "switchroot: move %s over /: %s (using chroot)\n",
                argv[1], strerror(errno));
    if (chroot(".") != 0) {
        fprintf(stderr, "switchroot: chroot: %s\n", strerror(errno));
        return 1;
    }
    if (chdir("/") != 0) {
        fprintf(stderr, "switchroot: chdir /: %s\n", strerror(errno));
        return 1;
    }
    execv(argv[2], &argv[2]);
    fprintf(stderr, "switchroot: exec %s: %s\n", argv[2], strerror(errno));
    return 1;
}
