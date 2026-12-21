/* Round out the initramfs BusyBox's integer-only sleep. */
__attribute__((noreturn)) void _start(void)
{
    const long delay[2] = {0, 200000000};
    register long r7 __asm__("r7") = 162; /* nanosleep */
    register long r0 __asm__("r0") = (long)delay;
    register long r1 __asm__("r1") = 0;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r7), "r"(r1) : "memory");
    r7 = 248; /* exit_group */
    r0 = 0;
    __asm__ volatile("svc 0" : : "r"(r0), "r"(r7) : "memory");
    for (;;) {}
}
