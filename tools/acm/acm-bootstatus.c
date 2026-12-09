/*
 * bootstatus - show the nandc boot decision on the LCD.
 *
 * The nandc init starts this once, before it polls for /dev/sda1, and kills it
 * just before switch_root.  The init writes a two-word state file
 * ("wait 5", "disk 29", "usb 0", ...); this process polls it and redraws when
 * the phase or the countdown second changes.
 *
 * Everything here is best effort: a missing framebuffer, a failed mode set or
 * a bad state file only means nothing is drawn.  The tool never writes outside
 * /dev/fb0, never calls the init, and exits after 45 s if it is not killed.
 *
 * The ARM build is freestanding (raw syscalls, -nostdlib) so it fits in the
 * 40 KiB of free space in the 8 MiB nandc FAT image.  A host build with
 * -DBOOTSTATUS_HOST_TEST renders the same screens to a PPM for inspection.
 *
 * The 8x8 font is public domain; see acm-bootstatus-font.h.
 *
 * Build:
 *   arm-linux-gnueabihf-gcc -Os -marm -ffreestanding -fno-builtin \
 *       -fno-stack-protector -nostdlib -static -Wl,--gc-sections -s \
 *       -mcpu=cortex-a7 acm-bootstatus.c -lgcc -o bootstatus
 */
#include "acm-bootstatus-font.h"

#include <linux/fb.h>

#define SCREEN_W 480
#define SCREEN_H 800

#define BG     0x0a0e14u
#define FG     0xffffffu
#define DIM    0x8a94a6u
#define LINE   0x2a3342u
#define GREEN  0x46d17au
#define AMBER  0xffb547u
#define ACCENT   0x2f81f7u
#define BARBG    0x1a2230u

typedef unsigned int u32;
typedef unsigned char u8;

static unsigned char *fb;
static unsigned fb_len;
static unsigned fb_stride;
static int fb_w = SCREEN_W;
static int fb_h = SCREEN_H;
static int fb_yoff;
static int swap_rb;

static unsigned s_len(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

static int s_eq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static unsigned u_dec(int v, char *out)
{
    char tmp[12];
    unsigned n = 0, i;

    if (v <= 0) {
        out[0] = '0';
        return 1;
    }
    while (v > 0) {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    for (i = 0; i < n; i++)
        out[i] = tmp[n - 1 - i];
    return n;
}

static u32 native_color(u32 c)
{
    if (!swap_rb)
        return c;
    return ((c & 0x0000ffu) << 16) | (c & 0x00ff00u) | ((c >> 16) & 0xffu);
}

static void put_px(int x, int y, u32 color)
{
    unsigned off;

    if (x < 0 || x >= fb_w || y < 0 || y >= fb_h)
        return;
    off = (unsigned)(fb_yoff + y) * fb_stride + (unsigned)x * 4u;
    if (off + 4u > fb_len)
        return;
    *(u32 *)(fb + off) = native_color(color);
}

static void fill_rect(int x, int y, int w, int h, u32 color)
{
    int yy, xx;

    for (yy = 0; yy < h; yy++)
        for (xx = 0; xx < w; xx++)
            put_px(x + xx, y + yy, color);
}

static void clear_screen(u32 color)
{
    u32 v = native_color(color);
    int y, x;

    for (y = 0; y < fb_h; y++) {
        unsigned off = (unsigned)(fb_yoff + y) * fb_stride;
        u32 *row;

        if (off + (unsigned)fb_w * 4u > fb_len)
            break;
        row = (u32 *)(fb + off);
        for (x = 0; x < fb_w; x++)
            row[x] = v;
    }
}

static void draw_glyph(int x, int y, int scale, unsigned char c, u32 color)
{
    const unsigned char *g;
    int col, row, sx, sy;

    if (c < 32 || c > 127)
        c = '?';
    g = bootstatus_font8x8[c];
    for (row = 0; row < 8; row++) {
        unsigned char bits = g[row];
        for (col = 0; col < 8; col++) {
            if (!(bits & (1u << col)))
                continue;
            for (sy = 0; sy < scale; sy++)
                for (sx = 0; sx < scale; sx++)
                    put_px(x + col * scale + sx, y + row * scale + sy, color);
        }
    }
}

static void draw_text(int x, int y, int scale, const char *s, u32 color)
{
    while (*s) {
        draw_glyph(x, y, scale, (unsigned char)*s, color);
        x += 8 * scale;
        s++;
    }
}

static void draw_center(int y, int scale, const char *s, u32 color)
{
    int w = (int)s_len(s) * 8 * scale;
    int x = (fb_w - w) / 2;

    if (x < 0)
        x = 0;
    draw_text(x, y, scale, s, color);
}

static void draw_bar(int remain, int total)
{
    const int x = 60, y = 500, w = SCREEN_W - 120, h = 8;
    int done = total - remain;
    int fill;

    if (done < 0)
        done = 0;
    if (done > total)
        done = total;
    fill = w * done / (total ? total : 1);
    fill_rect(x, y, w, h, BARBG);
    if (fill > 0)
        fill_rect(x, y, fill, h, ACCENT);
}

static void draw_screen(const char *phase, int deadline, int up)
{
    int wait = s_eq(phase, "wait");
    int disk = s_eq(phase, "disk");
    int usb = s_eq(phase, "usb");
    int stock = s_eq(phase, "stock");
    int stock_disk = s_eq(phase, "stock-disk");
    int total = wait ? 5 : 30;
    int remain = deadline - up;
    char num[12];
    unsigned n;

    if (remain < 0)
        remain = 0;

    clear_screen(BG);
    fill_rect(0, 0, fb_w, 6, ACCENT);
    draw_center(44, 3, "ASTER CITY MINI", FG);
    draw_center(88, 2, "BOOT STATUS", DIM);
    fill_rect(60, 126, fb_w - 120, 2, LINE);

    if (wait || disk) {
        if (remain > total)
            remain = total;
        draw_center(178, 2, disk ? "USB STICK: FOUND" : "USB STICK: NOT FOUND",
                    disk ? GREEN : AMBER);
        draw_center(246, 2, disk ? "WAITING FOR THE USB DISK"
                                 : "STARTING STOCK SYSTEM IN", DIM);
        n = u_dec(remain, num);
        num[n] = 0;
        draw_center(290, 8, num, FG);
        draw_center(382, 2, remain == 1 ? "SECOND" : "SECONDS", DIM);
        draw_bar(remain, total);
        draw_center(560, 2, disk ? "USB DISK NOT READY"
                                 : "NO USB STICK INSERTED", DIM);
    } else if (usb) {
        draw_center(178, 2, "USB STICK: FOUND", GREEN);
        draw_center(280, 2, "STARTING", DIM);
        draw_center(326, 3, "VF2 MENU", FG);
        draw_center(392, 2, "FROM USB", DIM);
        draw_center(560, 2, "DO NOT REMOVE THE STICK", DIM);
    } else if (stock || stock_disk) {
        draw_center(178, 2, stock_disk ? "USB STICK: FOUND" : "USB STICK: NOT FOUND",
                    stock_disk ? AMBER : DIM);
        draw_center(280, 2, "STARTING", DIM);
        draw_center(326, 4, "STOCK SYSTEM", FG);
        if (stock_disk)
            draw_center(560, 2, "USB DISK WAS NOT READY", AMBER);
    } else {
        draw_center(178, 2, "BOOT DECISION", DIM);
        draw_center(300, 3, "PLEASE WAIT", FG);
    }
    draw_center(700, 2, "PLEASE WAIT", DIM);
}

#ifdef BOOTSTATUS_HOST_TEST

#include <stdio.h>
#include <stdlib.h>

static void write_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    int i;

    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
    for (i = 0; i < SCREEN_W * SCREEN_H; i++) {
        u32 c = ((u32 *)fb)[i];
        unsigned char rgb[3] = {(unsigned char)(c >> 16),
                                (unsigned char)(c >> 8),
                                (unsigned char)c};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    if (argc == 6 && s_eq(argv[1], "--host-render")) {
        int deadline = atoi(argv[3]);
        int remain = atoi(argv[4]);
        int up = deadline - remain + 0;

        fb_len = (unsigned)SCREEN_W * SCREEN_H * 4u;
        fb = calloc(1, fb_len);
        fb_stride = SCREEN_W * 4;
        fb_w = SCREEN_W;
        fb_h = SCREEN_H;
        fb_yoff = 0;
        if (!fb)
            return 1;
        draw_screen(argv[2], deadline, up);
        write_ppm(argv[5]);
        free(fb);
        fb = 0;
        return 0;
    }
    return 2;
}

#else

#define SYS_read 3
#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
#define SYS_ioctl 54
#define SYS_nanosleep 162
#define SYS_mmap2 192
#define SYS_exit_group 248

#define O_RDONLY 0
#define O_RDWR 2
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1

struct kernel_timespec {
    long tv_sec;
    long tv_nsec;
};

static int sys_call(int n, int a, int b, int c, int d, int e, int f)
{
    register int r0 __asm__("r0") = a;
    register int r1 __asm__("r1") = b;
    register int r2 __asm__("r2") = c;
    register int r3 __asm__("r3") = d;
    register int r4 __asm__("r4") = e;
    register int r5 __asm__("r5") = f;
    register int r7 __asm__("r7") = n;

    __asm__ volatile("svc 0"
                     : "+r"(r0)
                     : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5),
                       "r"(r7)
                     : "memory");
    return r0;
}

static int k_open(const char *path, int flags)
{
    return sys_call(SYS_open, (int)path, flags, 0, 0, 0, 0);
}

static int k_close(int fd)
{
    return sys_call(SYS_close, fd, 0, 0, 0, 0, 0);
}

static int k_read(int fd, void *buf, int n)
{
    return sys_call(SYS_read, fd, (int)buf, n, 0, 0, 0);
}

static int k_ioctl(int fd, unsigned request, void *arg)
{
    return sys_call(SYS_ioctl, fd, (int)request, (int)arg, 0, 0, 0);
}

static void *k_mmap2(int fd, unsigned len)
{
    return (void *)sys_call(SYS_mmap2, 0, (int)len, PROT_READ | PROT_WRITE,
                            MAP_SHARED, fd, 0);
}

static void k_sleep_ms(int ms)
{
    struct kernel_timespec ts;

    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    {
        register int r0 __asm__("r0") = (int)&ts;
        register int r1 __asm__("r1") = 0;
        register int r7 __asm__("r7") = SYS_nanosleep;
        __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r7) : "memory");
    }
}

static int read_file(const char *path, char *buf, int cap)
{
    int fd = k_open(path, O_RDONLY);
    int n;

    if (fd < 0)
        return -1;
    n = k_read(fd, buf, cap - 1);
    k_close(fd);
    if (n < 0)
        return -1;
    buf[n] = 0;
    return n;
}

static int uptime_floor(void)
{
    char buf[64];
    int n, i = 0, v = 0;

    n = read_file("/proc/uptime", buf, (int)sizeof buf);
    if (n <= 0)
        return -1;
    while (i < n && buf[i] >= '0' && buf[i] <= '9') {
        v = v * 10 + (buf[i] - '0');
        i++;
    }
    return v;
}

static int parse_state(const char *buf, char *phase, int plen, int *deadline)
{
    int i = 0, p = 0, d = 0, neg = 0, got = 0;

    while (buf[i] == ' ' || buf[i] == '\t')
        i++;
    while (buf[i] && buf[i] != ' ' && buf[i] != '\t' && buf[i] != '\n') {
        if (p + 1 < plen)
            phase[p++] = buf[i];
        i++;
    }
    phase[p] = 0;
    while (buf[i] == ' ' || buf[i] == '\t')
        i++;
    if (buf[i] == '-') {
        neg = 1;
        i++;
    }
    while (buf[i] >= '0' && buf[i] <= '9') {
        d = d * 10 + (buf[i] - '0');
        i++;
        got = 1;
    }
    if (!got)
        return 0;
    *deadline = neg ? -d : d;
    return p > 0;
}

static int fb_open(void)
{
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    int fd = k_open("/dev/fb0", O_RDWR);

    if (fd < 0)
        return 0;
    if (k_ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0)
        goto fail;

    if (var.xres != SCREEN_W || var.yres != SCREEN_H ||
        var.bits_per_pixel != 32 || var.yres_virtual < SCREEN_H) {
        var.xres = SCREEN_W;
        var.yres = SCREEN_H;
        var.xres_virtual = SCREEN_W;
        var.yres_virtual = SCREEN_H * 2;
        var.xoffset = 0;
        var.yoffset = 0;
        var.bits_per_pixel = 32;
        var.activate = FB_ACTIVATE_NOW;
        if (k_ioctl(fd, FBIOPUT_VSCREENINFO, &var) == 0)
            (void)k_ioctl(fd, FBIOGET_VSCREENINFO, &var);
    }

    if (k_ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0)
        goto fail;
    if (k_ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0)
        goto fail;
    if (var.xres != SCREEN_W || var.yres != SCREEN_H ||
        var.bits_per_pixel != 32)
        goto fail;

    fb_w = (int)var.xres;
    fb_h = (int)var.yres;
    fb_yoff = (int)var.yoffset;
    if (fb_yoff < 0 || fb_yoff + fb_h > (int)var.yres_virtual)
        fb_yoff = 0;
    fb_stride = fix.line_length ? (unsigned)fix.line_length
                                : (unsigned)fb_w * 4u;
    fb_len = fix.smem_len;
    if (fb_len < fb_stride * (unsigned)(fb_yoff + fb_h))
        fb_len = fb_stride * (unsigned)(fb_yoff + fb_h);
    swap_rb = (var.red.offset == 0 && var.blue.offset == 16);

    fb = (unsigned char *)k_mmap2(fd, fb_len);
    /* mmap2 returns a small negative errno on failure. */
    if ((int)fb < 0 && (int)fb > -4096) {
        fb = 0;
        goto fail;
    }
    k_close(fd);
    return fb != 0;

fail:
    k_close(fd);
    return 0;
}

static int run(const char *state_path)
{
    char phase[32] = "wait";
    char last_phase[32] = "";
    int deadline = 5;
    int last_remain = -1;
    int iter;

    if (!fb_open())
        return 0;

    /* 4500 * 10 ms = 45 s, the backstop if the init does not kill us. */
    for (iter = 0; iter < 4500; iter++) {
        char buf[96];
        int up, remain;

        if (read_file(state_path, buf, (int)sizeof buf) > 0) {
            char ph[32];
            int d;
            if (parse_state(buf, ph, (int)sizeof ph, &d)) {
                unsigned i = 0;
                while (ph[i] && i + 1 < sizeof phase) {
                    phase[i] = ph[i];
                    i++;
                }
                phase[i] = 0;
                deadline = d;
            }
        }
        up = uptime_floor();
        if (up < 0)
            up = 0;
        remain = deadline - up;
        if (remain < 0)
            remain = 0;
        if (!s_eq(phase, last_phase) || remain != last_remain) {
            draw_screen(phase, deadline, up);
            {
                unsigned i = 0;
                while (phase[i] && i + 1 < sizeof last_phase) {
                    last_phase[i] = phase[i];
                    i++;
                }
                last_phase[i] = 0;
            }
            last_remain = remain;
        }
        k_sleep_ms(100);
    }
    return 0;
}

void _start(void)
{
    unsigned *sp;
    int argc;
    char **argv;
    const char *state = "/bootstatus.state";
    int rc;

    __asm__ volatile("mov %0, sp" : "=r"(sp));
    argc = (int)sp[0];
    argv = (char **)(sp + 1);
    if (argc > 1 && argv[1])
        state = argv[1];
    rc = run(state);
    {
        register int r0 __asm__("r0") = rc;
        register int r7 __asm__("r7") = SYS_exit_group;
        __asm__ volatile("svc 0" : "+r"(r0) : "r"(r7) : "memory");
    }
    for (;;)
        ;
}

#endif
