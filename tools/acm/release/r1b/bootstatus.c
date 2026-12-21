/* Freestanding Logo A status strip. No framebuffer mode changes. */
#include <strip-data.h>

#include <linux/fb.h>
#include <stdbool.h>

#define PANEL_W 800
#define PANEL_H 480
#define FB_W    480
#define FB_H    800

typedef unsigned int u32;
#include "drv_display.h"
static unsigned char *fb;
static unsigned fb_len, fb_stride, pixel_bytes = 4;
static int fb_xoff, fb_yoff, swap_rb, orientation = 1;
static u32 canvas[STRIP_H][STRIP_W];

static int s_eq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static u32 native_color(u32 c)
{
    if (swap_rb)
        c = ((c & 0x0000ffu) << 16) | (c & 0x00ff00u) | ((c >> 16) & 0xffu);
    if (pixel_bytes == 2)
        c = ((c >> 8) & 0xf800u) | ((c >> 5) & 0x07e0u) | ((c >> 3) & 0x001fu);
    return c;
}

static void store_color(unsigned offset, u32 color)
{
    if (offset + pixel_bytes > fb_len)
        return;
    if (pixel_bytes == 2)
        *(unsigned short *)(fb + offset) = (unsigned short)color;
    else
        *(u32 *)(fb + offset) = color;
}

/* Landscape modes map directly. Portrait modes take a quarter-turn. */
static void panel_to_fb(int x, int y, int *px, int *py)
{
    switch (orientation) {
    case 0: *px = x; *py = y; break;
    case 1: *px = PANEL_H-1-y; *py = x; break;
    case 2: *px = PANEL_W-1-x; *py = PANEL_H-1-y; break;
    default: *px = y; *py = PANEL_W-1-x; break;
    }
}

/* The #31 logo painter writes columns 0..479 at the original fb width.
 * The direct LCD layer clips the 1280x720 source at the panel edges.
 * Keep the strip inside the intersection of its source and the panel. */
static int early_logo_layout(const struct fb_var_screeninfo *var,
                             const struct fb_fix_screeninfo *fix,
                             const disp_layer_info *layer)
{
    return var->xres == 1280 && var->yres == 720 &&
           var->xres_virtual == 1280 && var->yres_virtual >= 720 &&
           var->bits_per_pixel == 32 && !var->nonstd &&
           var->red.offset == 16 && var->green.offset == 8 && var->blue.offset == 0 &&
           var->red.length == 8 && var->green.length == 8 && var->blue.length == 8 &&
           !var->xoffset && !var->yoffset &&
           fix->line_length == 1280 * 4 && fix->smem_len >= 720 * fix->line_length &&
           fix->smem_start && layer->fb.addr[0] == fix->smem_start &&
           layer->mode == DISP_LAYER_WORK_MODE_NORMAL &&
           layer->alpha_mode == 1 && layer->alpha_value == 255 &&
           !layer->ck_enable && !layer->fb.b_trd_src && !layer->b_trd_out &&
           layer->fb.format == DISP_FORMAT_ARGB_8888 &&
           layer->fb.size.width == 1280 && layer->fb.size.height == 720 &&
           !layer->fb.src_win.x && !layer->fb.src_win.y &&
           layer->fb.src_win.width == 1280 && layer->fb.src_win.height == 720 &&
           !layer->screen_win.x && !layer->screen_win.y &&
           layer->screen_win.width == 1280 && layer->screen_win.height == 720 &&
           STRIP_X + STRIP_W <= 720 && STRIP_Y + STRIP_H <= FB_W;
}

/* Probe clean pixels above the baked Loading label to verify painter stride
 * and row origin before ever writing to the early framebuffer. */
static int early_logo_present(void)
{
    static const unsigned cols[] = {8, 76, 154, 286, 408, 520};
    for (unsigned i = 0; i < sizeof cols / sizeof cols[0]; ++i) {
        const unsigned char *expected = &clean_strip[3 * cols[i]];
        unsigned row = STRIP_X + cols[i];
        unsigned col = FB_W - 1 - STRIP_Y;
        const unsigned char *actual = fb + row * fb_stride + col * 4;
        if (actual[2] != expected[0] || actual[1] != expected[1] || actual[0] != expected[2])
            return 0;
    }
    return 1;
}

static void copy_strip(void)
{
    for (int y = 0; y < STRIP_H; ++y) {
        for (int x = 0; x < STRIP_W; ++x) {
            int px, py;
            panel_to_fb(x + STRIP_X, y + STRIP_Y, &px, &py);
            unsigned offset = (unsigned)(fb_yoff + py) * fb_stride +
                              (unsigned)(fb_xoff + px) * pixel_bytes;
            store_color(offset, native_color(canvas[y][x]));
        }
    }
}

static unsigned mix(unsigned fg, unsigned bg, unsigned alpha)
{
    return (fg * alpha + bg * (255 - alpha) + 127) / 255;
}

static void blend_pixel(int x, int y, u32 fg, unsigned alpha)
{
    u32 *pixel = &canvas[y - STRIP_Y][x - STRIP_X];
    u32 bg = *pixel;
    *pixel = mix(fg >> 16, bg >> 16, alpha) << 16 |
             mix((fg >> 8) & 255, (bg >> 8) & 255, alpha) << 8 |
             mix(fg & 255, bg & 255, alpha);
}

static void draw_mask(const struct mask *mask, u32 fg)
{
    const unsigned char *alpha = mask->data;
    for (int y = mask->y; y < mask->y + mask->h; ++y) {
        for (int x = mask->x; x < mask->x + mask->w; ++x) {
            if (*alpha) blend_pixel(x, y, fg, *alpha);
            ++alpha;
        }
    }
}

enum { BAR_WIDTH = 120, WAIT_GOAL = 60, DISK_GOAL = 114 };

struct progress {
    int fill, anchor_fill, start, deadline, goal;
};

static int advance_progress(struct progress *p, const char *phase,
                            int up, int deadline)
{
    int goal = s_eq(phase, "wait") ? WAIT_GOAL :
               s_eq(phase, "disk") ? DISK_GOAL : BAR_WIDTH;
    if (goal == BAR_WIDTH) {
        p->fill = BAR_WIDTH;
        return p->fill;
    }

    deadline *= 10; /* State file uses seconds; uptime is in tenths. */
    if (goal != p->goal || deadline != p->deadline) {
        p->goal = goal;
        p->deadline = deadline;
        p->start = up;
        p->anchor_fill = p->fill;
        return p->fill;
    }

    int span = deadline - p->start;
    int elapsed = up - p->start;
    if (elapsed <= 0 || p->anchor_fill >= goal) return p->fill;
    if (elapsed > span) elapsed = span;
    int fill = span <= 0 ? goal :
               p->anchor_fill + (goal - p->anchor_fill) * elapsed / span;
    if (fill > p->fill) p->fill = fill;
    return p->fill;
}

static void bar(int end, unsigned alpha)
{
    for (int y = 436; y <= 439; ++y) {
        int inset = y == 436 || y == 439;
        for (int x = 340 + inset; x <= end - inset; ++x)
            blend_pixel(x, y, 0xffffff, alpha);
    }
}

static void draw(const char *phase, int fill)
{
    const struct mask *fg = &startup_fg;
    const struct mask *shadow = &startup_shadow;
    if (s_eq(phase, "wait")) { fg = &wait_fg; shadow = &wait_shadow; }
    else if (s_eq(phase, "disk")) { fg = &disk_fg; shadow = &disk_shadow; }
    else if (s_eq(phase, "usb")) { fg = &usb_fg; shadow = &usb_shadow; }
    else if (s_eq(phase, "stock")) { fg = &stock_fg; shadow = &stock_shadow; }
    else if (s_eq(phase, "stock-disk")) { fg = &stock_disk_fg; shadow = &stock_disk_shadow; }

    const unsigned char *rgb = clean_strip;
    for (int y = 0; y < STRIP_H; ++y) {
        for (int x = 0; x < STRIP_W; ++x) {
            canvas[y][x] = (u32)rgb[0] << 16 | (u32)rgb[1] << 8 | rgb[2];
            rgb += 3;
        }
    }
    draw_mask(shadow, 0x131124);
    draw_mask(fg, 0xffffff);
    if (fill >= 0) {
        draw_mask(&bar_shadow, 0x131124);
        bar(340 + BAR_WIDTH, 66);
        if (fill > 0) bar(340 + fill, 255);
    }
    copy_strip();
}

#ifdef BOOTSTATUS_HOST_TEST
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    static unsigned char fixture[1280 * 1440 * 4];
    if (argc != 6) return 2;
    int early = !s_eq(argv[5], "native");
    fb = fixture;
    fb_len = early ? sizeof fixture : 804 * 486 * 4;
    fb_stride = early ? 1280 * 4 : 486 * 4;
    fb_xoff = early ? 0 : 3;
    fb_yoff = early ? 0 : 2;
    FILE *input = fopen(argv[1], "rb");
    if (!input || fread(fb, 1, fb_len, input) != fb_len) return 3;
    fclose(input);
    if (early) {
        struct fb_var_screeninfo var = {.xres=1280, .yres=720, .xres_virtual=1280,
            .yres_virtual=1440, .bits_per_pixel=32,
            .red={16,8,0}, .green={8,8,0}, .blue={0,8,0}};
        struct fb_fix_screeninfo fix = {.line_length=5120, .smem_start=0x4c400000,
            .smem_len=sizeof fixture};
        disp_layer_info layer = {.alpha_mode=1, .alpha_value=255,
            .screen_win={0,0,1280,720},
            .fb={.addr={0x4c400000}, .size={1280,720}, .src_win={0,0,1280,720}}};
        if (s_eq(argv[5], "bad-address")) layer.fb.addr[0] += 4096;
        if (s_eq(argv[5], "bad-crop")) layer.fb.src_win.y = 1;
        if (!early_logo_layout(&var, &fix, &layer)) return 5;
        if (!early_logo_present()) return 6;
    }
    if (!s_eq(argv[2], "timeline")) {
        draw(argv[2], atoi(argv[3]));
    } else {
        struct progress progress = {0};
        int up, deadline, checkpoint, index = 0;
        char phase[32];
        while (scanf("%d %31s %d %d", &up, phase, &deadline, &checkpoint) == 4) {
            int fill = advance_progress(&progress, phase, up, deadline);
            printf("%d %s %d\n", up, phase, fill);
            if (checkpoint) {
                draw(phase, fill);
                char name[256];
                if (snprintf(name, sizeof name, "%s-%02d.raw", argv[4], index++) >= sizeof name)
                    return 7;
                FILE *frame = fopen(name, "wb");
                if (!frame || fwrite(fb, 1, fb_len, frame) != fb_len || fclose(frame))
                    return 8;
            }
        }
        return 0;
    }
    FILE *output = fopen(argv[4], "wb");
    if (!output || fwrite(fb, 1, fb_len, output) != fb_len) return 4;
    return fclose(output) != 0;
}

#else

static int fb_w, fb_h;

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

/* Format non-negative tenths as "N.N". */
static unsigned u_tenths(int t, char *out)
{
    unsigned n = u_dec(t / 10, out);
    out[n++] = '.';
    out[n++] = (char)('0' + t % 10);
    return n;
}

#define SYS_write 4
#define SYS_read 3
#define SYS_open 5
#define SYS_close 6
#define SYS_ioctl 54
#define SYS_nanosleep 162
#define SYS_mmap2 192
#define SYS_exit_group 248

#define O_RDONLY 0
#define O_WRONLY 1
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

static int k_write(int fd, const void *buf, int n)
{
    return sys_call(SYS_write, fd, (int)buf, n, 0, 0, 0);
}

__attribute__((noinline)) static int k_ioctl(int fd, unsigned request, void *arg)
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

/* /proc/uptime in tenths of a second, floor. */
static int uptime_tenths(void)
{
    char buf[64];
    int n, i = 0, v = 0, frac = 0;

    n = read_file("/proc/uptime", buf, (int)sizeof buf);
    if (n <= 0)
        return -1;
    while (i < n && buf[i] >= '0' && buf[i] <= '9') {
        v = v * 10 + (buf[i] - '0');
        i++;
    }
    if (i < n && buf[i] == '.' && i + 1 < n && buf[i + 1] >= '0' &&
        buf[i + 1] <= '9')
        frac = buf[i + 1] - '0';
    return v * 10 + frac;
}


static void kmsg_phase_draw(const char *phase, int tenths)
{
    static const char prefix[] = "bootstatus: drew phase ";
    static const char at[] = " at ";
    char buf[128];
    unsigned n = 0, i;
    int fd;

    if (tenths < 0)
        return;
    for (i = 0; i + 1 < sizeof prefix; i++)
        buf[n++] = prefix[i];
    for (i = 0; phase[i] && i < 31; i++)
        buf[n++] = phase[i];
    for (i = 0; i + 1 < sizeof at; i++)
        buf[n++] = at[i];
    n += u_tenths(tenths, buf + n);
    buf[n++] = ' ';
    buf[n++] = 's';
    buf[n++] = ' ';
    n += u_dec(fb_w, buf+n);
    buf[n++] = 'x';
    n += u_dec(fb_h, buf+n);
    buf[n++] = '/';
    n += u_dec((int)pixel_bytes * 8, buf+n);
    buf[n++] = ' ';
    buf[n++] = 'r';
    n += u_dec(orientation, buf+n);
    buf[n++] = '\n';
    fd = k_open("/dev/kmsg", O_WRONLY);
    if (fd < 0)
        return;
    k_write(fd, buf, (int)n);
    k_close(fd);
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

static void kmsg_fb(const char *action, int rc,
                    const struct fb_var_screeninfo *var)
{
    char buf[120];
    const char *prefix = "bootstatus: ";
    unsigned n = 0;
    int fd;

    while (*prefix) buf[n++] = *prefix++;
    while (*action) buf[n++] = *action++;
    buf[n++] = ' ';
    if (rc < 0) {
        buf[n++] = '-';
        rc = -rc;
    }
    n += u_dec(rc, buf+n);
    if (var) {
        buf[n++] = ' ';
        n += u_dec((int)var->xres, buf+n);
        buf[n++] = 'x';
        n += u_dec((int)var->yres, buf+n);
        buf[n++] = '/';
        n += u_dec((int)var->bits_per_pixel, buf+n);
    }
    buf[n++] = '\n';
    fd = k_open("/dev/kmsg", O_WRONLY);
    if (fd >= 0) {
        k_write(fd, buf, (int)n);
        k_close(fd);
    }
}

static int drawable(const struct fb_var_screeninfo *var)
{
    int dimensions = (var->xres == PANEL_W && var->yres == PANEL_H) ||
                     (var->xres == FB_W && var->yres == FB_H);
    int rgb565 = var->green.offset == 5 && var->green.length == 6 &&
                 var->red.length == 5 && var->blue.length == 5 &&
                 ((var->red.offset == 11 && var->blue.offset == 0) ||
                  (var->red.offset == 0 && var->blue.offset == 11));
    int rgb888 = var->red.length == 8 && var->green.length == 8 &&
                 var->blue.length == 8 && var->green.offset == 8 &&
                 ((var->red.offset == 16 && var->blue.offset == 0) ||
                  (var->red.offset == 0 && var->blue.offset == 16));
    return dimensions && ((var->bits_per_pixel == 32 && rgb888) ||
                          (var->bits_per_pixel == 16 && rgb565)) &&
           var->xoffset + var->xres <= var->xres_virtual &&
           var->yoffset + var->yres <= var->yres_virtual;
}

static int early_lcd_layer(int fb_descriptor, disp_layer_info *layer)
{
    unsigned long handle;
    if (k_ioctl(fb_descriptor, FBIOGET_LAYER_HDL_0, &handle) != 0)
        return 0;
    int disp = k_open("/dev/disp", O_RDONLY);
    if (disp < 0)
        return 0;
    unsigned long args[4] = {0, handle, (unsigned long)layer, 0};
    int lcd = k_ioctl(disp, DISP_CMD_GET_OUTPUT_TYPE, args) == DISP_OUTPUT_TYPE_LCD;
    int rc = lcd ? k_ioctl(disp, DISP_CMD_LAYER_GET_INFO, args) : -1;
    k_close(disp);
    return rc == 0;
}

static int fb_fd = -1;

static int fb_open(int flip)
{
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    int fd = k_open("/dev/fb0", O_RDWR);
    int early = 0, landscape, rc;

    if (fd < 0) {
        kmsg_fb("open fb0 failed", fd, 0);
        return 0;
    }
    rc = k_ioctl(fd, FBIOGET_VSCREENINFO, &var);
    if (rc < 0) {
        kmsg_fb("GET var failed", rc, 0);
        goto fail;
    }
    rc = k_ioctl(fd, FBIOGET_FSCREENINFO, &fix);
    if (rc < 0) {
        kmsg_fb("GET fix failed", rc, &var);
        goto fail;
    }
    if (!drawable(&var)) {
        disp_layer_info layer;
        if (flip || var.xres != 1280 || var.yres != 720 ||
            !early_lcd_layer(fd, &layer) || !early_logo_layout(&var, &fix, &layer)) {
            kmsg_fb("unsupported returned geometry or LCD layer", 0, &var);
            goto fail;
        }
        early = 1;
    }

    landscape = var.xres == PANEL_W;
    orientation = (landscape ? 0 : 1) + (flip ? 2 : 0);
    pixel_bytes = var.bits_per_pixel / 8u;
    fb_xoff = (int)var.xoffset;
    fb_w = (int)var.xres;
    fb_h = (int)var.yres;
    fb_yoff = (int)var.yoffset;
    fb_stride = fix.line_length ? (unsigned)fix.line_length
                                : (unsigned)fb_w * pixel_bytes;
    fb_len = fix.smem_len;
    if (fb_stride < (unsigned)(fb_xoff + fb_w) * pixel_bytes ||
        fb_len < fb_stride * (unsigned)(fb_yoff + fb_h - 1) +
                 (unsigned)(fb_xoff + fb_w) * pixel_bytes) {
        kmsg_fb("incompatible stride or mapping size", (int)fb_stride, &var);
        goto fail;
    }
    swap_rb = var.red.offset == 0 && var.blue.offset != 0;

    fb = (unsigned char *)k_mmap2(fd, fb_len);
    /* mmap2 returns a small negative errno on failure. */
    if (!fb || ((int)fb < 0 && (int)fb > -4096)) {
        kmsg_fb("mmap failed", (int)fb, &var);
        fb = 0;
        goto fail;
    }
    if (early && !early_logo_present()) {
        kmsg_fb("early LCD logo pixels did not match", 0, &var);
        goto fail;
    }
    kmsg_fb(early ? "early LCD logo stride accepted" : "accepted orientation", orientation, &var);
    fb_fd = fd;
    return 1;

fail:
    k_close(fd);
    return 0;
}

static int run(const char *state_path, int flip)
{
    char phase[32];
    for (unsigned i = 0; i < 5; ++i) phase[i] = "wait"[i];
    char last_phase[32];
    last_phase[0] = 0;
    int deadline = 5;
    int last_fill = -1;
    struct progress progress = {0};
    int iter;

    if (!fb_open(flip))
        return 0;

    /* 450 polls Ãƒâ€” 100 ms gives a 45 s backstop. */
    for (iter = 0; iter < 450; iter++) {
        char buf[96];
        int up;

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
        up = uptime_tenths();
        if (up < 0)
            up = 0;
        {
            int phase_changed = !s_eq(phase, last_phase);
            int fill = advance_progress(&progress, phase, up, deadline);

            if (phase_changed) {
                unsigned i = 0;
                while (phase[i] && i + 1 < sizeof last_phase) {
                    last_phase[i] = phase[i];
                    i++;
                }
                last_phase[i] = 0;
            }
            if (phase_changed || fill != last_fill) {
                draw(phase, fill);
                if (phase_changed) kmsg_phase_draw(phase, up);
                last_fill = fill;
            }
        }
        k_sleep_ms(100);
    }
    k_close(fb_fd);
    return 0;
}

__attribute__((used, noinline, noreturn)) static void start_from_stack(unsigned *sp)
{
    int argc;
    char **argv;
    const char *state = "/bootstatus.state";
    int rc;

    argc = (int)sp[0];
    argv = (char **)(sp + 1);
    if (argc > 1 && argv[1])
        state = argv[1];
    rc = run(state, argc > 2 && s_eq(argv[2], "flip"));
    {
        register int r0 __asm__("r0") = rc;
        register int r7 __asm__("r7") = SYS_exit_group;
        __asm__ volatile("svc 0" : "+r"(r0) : "r"(r7) : "memory");
    }
    for (;;)
        ;
}

__attribute__((naked)) void _start(void)
{
    __asm__ volatile("mov r0, sp\n"
                     "b start_from_stack");
}

#endif
