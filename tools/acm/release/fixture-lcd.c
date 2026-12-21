/* Redirect only the guardian's three MMIO pages to the test image. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#if defined(LCD_FIXTURE_NO_FORK)
pid_t fork(void)
{
    fputs("Fixture rejected a late fork from VF2\n", stderr);
    errno = ENOMEM;
    return -1;
}
#elif defined(LCD_FIXTURE_INIT)
int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    const uint32_t memory[3][1024] = {
        { [0x14/4]=0x3327, [0x18/4]=0x80009, [0x1c/4]=0x033e0320, [0x2e0/4]=806 },
        { [0]=0x80000000, [0x40/4]=0x81000000, [0x44/4]=0xf0000004, [0x48/4]=0x01df031f },
        { [0x10/4]=0x92006200, [0x40/4]=0x90c0042c, [0x118/4]=0x84000000, [0x168/4]=0x84008001 },
    };
    FILE *out = fopen(argv[1], "wb");
    if (!out) return 1;
    const int written = fwrite(memory, sizeof(memory), 1, out) == 1;
    return fclose(out) != 0 || !written;
}
#else
int __real_open(const char *, int, ...);
void *__real_mmap(void *, size_t, int, int, int, off_t);

int __wrap_open(const char *path, int flags, ...)
{
    if (!strcmp(path, "/dev/mem"))
        return __real_open(getenv("LCD_FIXTURE_MMIO"), flags);
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        int mode = va_arg(args, int);
        va_end(args);
        return __real_open(path, flags, mode);
    }
    return __real_open(path, flags);
}

void *__wrap_mmap(void *addr, size_t n, int prot, int flags, int fd, off_t offset)
{
    switch (offset) {
    case 0x01ca0000: offset = 0; break;
    case 0x01c0c000: offset = 4096; break;
    case 0x01c20000: offset = 8192; break;
    }
    return __real_mmap(addr, n, prot, flags, fd, offset);
}
#endif
