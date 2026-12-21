# Boot screen, flicker and USB detection: findings log

Record of the December 2026 boot-screen iteration on the 1.40 V nandc kernel.
Builds, raw receipts and hashes live on the PC under
`build/daytona/r337/kernel-1400-n31/` (`INSTALL-PLAN.md` is the install
record; `install-staging/boot-status-bar-*/` are the candidates with their own
READMEs; `install-staging/diag-bs*/` are the cabinet receipts). This log covers
the historical device builds. See [USB-BOOT.md](USB-BOOT.md) for the repository's
boot and installer tools.

## Starting configuration and installed result

- NAND nandc: SHA-256 `da8256ab…` = XZ Logo A kernel `26e8841c` + URAMDISK
  `d612f6b0`. 1344 MHz at 1.400 V via the ARISC DVFS override. Rollback base
  `faea3e3f…` (double-read backups in `install-staging/nandc-backup/`).
- Stick runtime: voltage-advisory launcher pair (logs voltage, never aborts on
  it).
- Diagnostic candidates ran as RAM-only FEL boots. The cabinet later passed
  R1b, which was installed as NANDC image `01f2ab79` and verified by two
  readbacks. See the final install entry for rollback.

## 1.40 V kernel history (pointers)

- Undervolt sweep and results: `build/daytona/r337/undervolt/RESULTS.md`.
  DVFS notes: `build/daytona/r337/stick-A/DVFS.md`.
- Rebuilt-kernel dark screen: caused by a backlight PWM difference (inverted duty, `OSAL_Pwm_request` error
  handle, set_bright retry). Fixed by restoring the archived #31 behavior.
- Logo A did not fit the fixed 8 MiB nandc FAT (max kernel 3,637,248 B).
  Solved with an XZ self-decompressing zImage in a comp=none uImage, with no
  FAT change.
- The VF2 guard first rejected 1.40 V. Guards now check 1344 MHz and thermal
  only, and log the voltage.

## Display facts

- The panel is h2009 480x800 portrait DSI, mounted as 800x480 landscape. Two lanes, 572x830 total timing, about 60 Hz.
- At boot the kernel brings fb0/layer 0 up as **1280x720**, with pitch 5120 and no scaler. The panel output is 480x800, so that layer overhangs one axis and is short on the other. In landscape, the rightmost 80 px show black.
- The stock menu runs the layer at exactly **480x800**, pitch 1920.
- Scan mapping: landscape left is the start of the frame, and landscape top is the end of each scanline.
- Backlight: R_PWM0 at 50 kHz, polarity 1. Duty is 10.8 % before the init LCD routing and 21.4 % after. Enable GPIO is PL11.
- Init LCD routing (`lcd_para=0`, reload, lcd 0->1) closes and reopens the LCD at about 2.0–3.0 s. That is the visible blink.
- The panel's ESD health check runs from the display IRQ. It does: close, DCS read 0x0a, reopen with `DSI_START_HSTX`. The first one comes about 2 s after the LCD opens.

## Flicker root cause (BS6–BS9)

User symptom: shimmer/strobing during loading, strongest at the top-left of the landscape screen, never in the menu. The old green logo was mostly black, which hides it.

| Test | Change | Result |
| --- | --- | --- |
| BS6 | 1 ms backlight PWM trace | 7 changes, all during routing; PWM ruled out |
| BS7 | TCON0 FRM (dither) cleared before first draw, verified off all along | still flickered; FRM ruled out (menu runs FRM on too) |
| BS8 | register snapshot first draw vs menu | same PLLs, timing, PWM, FRM; differences: layer 1280x720 vs 480x800, DSI jump word HSD vs HSTX (ESD reopen), GPU gate |
| BS9 | read-only on-screen marker LINK A (HSD) 3.0–4.7 s, LINK B (HSTX) 4.7–22.6 s, then fb relayout to 480x800 | flicker through 18 s of LINK B; **gone after the 480x800 relayout** |

BS9 initially pointed to the boot layer geometry. The native-layout runs and
BS10 below separated framebuffer changes from elapsed time and supported
passive panel settling.

Ruled out along the way: an art-content cause. The 1-px floor grid is at the
bottom, but the flicker is top-left.

## USB detection

- The stick (usb 1-1.2) enumerates at about 2.6 s. usb-storage binds at about 5.1 s, and sda1 appears at about 6.2 s.
- The original 5 s absolute deadline only worked because the routing delay happened to cover the gap.
- Early sysfs class-08 detection failed on hardware (QEMU had mocked sysfs).
- BS7 added a fallback. When the kmsg `usb 1-1.2: new … device` line has been seen, the grace period is 8 s. Class 08 gives 33 s. Nothing at all gives the stock 5 s.
- BS7–BS9 all took the USB path (class 08 at 5.23 s, mounted at 6.24 s).

## Boot-screen look

- Backdrop: the menu art, cropped 640x480 from the center and placed at x=80..719 of 800 (pillarboxed). The user approved the crop.
- Status screens use the same backdrop, with white text, a soft shadow and a progress bar.
- USB-path label is "Starting from USB..." The user does not want "VF2" on the boot screens.

## Process lessons

- Every boot must give a decisive answer. Put an on-screen marker of the state under test and have the user report which marker showed the symptom, rather than "did it seem better".
- Confirm a timing or detection path on hardware, not only in QEMU with mocked sysfs.
- Snapshot boot-state registers against menu-state registers early. The difference between the two points to the fix.

## Log

- **2026-12-20: native boot framebuffer (UIMAGE `fb10194b`, URAMDISK `251ff318`).** VERIFIED offline; OPEN on hardware.
  - Hypothesis: if fb0 starts at the 480x800 layer geometry that worked in BS9, the localized flicker should not appear. That would also remove the need for the init LCD power cycle (the blink).
  - Change: the kernel overrides the stock 1280x720 boot request with 480x800 at a 1920-byte pitch, keeping the 7,372,800-byte allocation. The logo is copied before the layer is enabled. The init drops the routing cycle and the mode ioctl.
  - Offline result: the exact XZ decode passed in QEMU. All six init paths passed. The archived stock scripts reached astromenu. The 8 MiB FAT has 884,736 B free.
  - Expected side effect: without the routing cycle, the loading backlight stays at the pre-routing 10.8 % duty until userspace sets it.
  - Decision: one RAM confirmation boot (USB path) before any install.
  - Evidence: `build/daytona/r337/kernel-1400-n31/install-staging/boot-native-confirmation/README.md`.
- **2026-12-20: native boot framebuffer, cabinet run 1.** FROM-NOTES (no receipts in this ramdisk). The user reported the flicker was still present ("don't think this helped at all"). This contradicts the reading of BS9 that the 1280x720 geometry is the cause. A repeat run is armed to confirm. Differences under review: backlight duty (10.8 % vs 21.4 %), DSI HSD vs HSTX, relayout ioctl side effects vs the kernel-set layer, and time since power-on.
- **2026-12-20: native boot framebuffer, cabinet run 2 (identical repeat).** FROM-NOTES. The user reported flicker "the whole time" through loading. Confirmed: 480x800 geometry from the first frame does not fix it. The BS9 stop at 22.6 s therefore came from something else that changed at that moment, either a side effect of the relayout ioctl or the time since power-on. Native build REJECTED as the flicker fix.
- **2026-12-20: BS10 early live framebuffer step (UIMAGE `b069a56c`, URAMDISK `9f6eb576`).** VERIFIED offline; OPEN on hardware.
  - Hypothesis: if the BS9 live mode set plus logo restore is causal, moving it from 22.6 s to 9 s should move the flicker stop to 9 s. A stop near 20–23 s instead would favor passive settling.
  - Setup: BS9 kernel and routing, a 45 s labeled hold with an uptime counter, and read-only snapshots before and after the step and at 40 s.
  - Evidence: `build/daytona/r337/kernel-1400-n31/install-staging/boot-status-bar-bs10/README.md`.
- **2026-12-20: BS10 cabinet result.** FROM-NOTES; receipts pending copy.
  - Observation: the flicker did not stop at STEP (9 s). The user reported that it "gradually gets better, goes away by around 23 s".
  - **Conclusion: the flicker is passive settling of the panel after power-up/panel open.** It is not caused by any boot-code setting. FRM, PWM, DSI start mode, framebuffer geometry and the live mode set are all ruled out.
  - Why it was never seen before: the stock green logo was mostly black, which hides it. The menu normally appears after it has faded.
  - Decision: no register fix to pursue. The remaining choices are visibility only, for example dimmer startup art or accepting it.
  - Receipts (`install-staging/diag-bs10/`, hash-verified) back this up. The step was applied at 9.08 s; at the step only the layer size/stride changed (BE0 +0x810/+0x840). Between the step and the 40 s snapshot, only live counters changed; no programmed display, DSI, PWM or clock register changed. The fade by about 23 s happened with no register change, which confirms passive panel settling. VERIFIED.
- **2026-12-20: backlight ownership (offline).** astromenu loads the saved brightness and writes the stock lcdbl API. Values 140/175/200/230/255 give 216/150/103/47/2 active ticks out of 480, using the restored inverse curve. FEX defaults: `lcd0_backlight=200`, `lcd0_bright=50`. Whatever the boot screen sets, the menu re-applies the user's saved brightness.
- **2026-12-20: BS11 interleaved startup backlight ladder (UIMAGE `fb10194b`, URAMDISK `8166db97`).** VERIFIED offline; OPEN on hardware.
  - Hypothesis: a lower duty makes the startup settling flicker acceptable.
  - Setup: levels run A 52, D 15, B 34, C 24 active ticks out of 480 (10.8/3.1/7.1/5.0 %), 4 s each. The order is interleaved and everything finishes by 18.5 s, so brightness is not tied to elapsed time. The logical value is then restored.
  - Evidence: `build/daytona/r337/kernel-1400-n31/install-staging/boot-status-bar-bs11-interleaved/verification.txt`.
- **2026-12-20: BS11 cabinet result. INVALID as a dimming test.** VERIFIED (`install-staging/diag-bs11/`, hash-verified).
  - The first trial wrote lcdbl 247, but the PWM read back an unchanged 52/480. The guard then aborted the ladder and restored 200. The user correctly saw no backlight change.
  - Cause: the kernel's PWM request fails at boot (`OSAL_Pwm_request pwm 2 fail`, the same as the archived #31 kernel). The lcdbl API only drives R_PWM0 after the init LCD routing reload; in BS6–BS9 the duty rose 10.8 % to 21.4 % only at routing.
  - **Consequence for the native (no-routing) build:** the menu snapshot also shows 52/480 (10.8 %), against 103/480 with routing in BS8. Without routing, the menu's saved brightness never reaches the backlight. The native no-routing init is therefore NOT releasable. The release keeps the routing step (or an equivalent PWM re-request).
- **2026-12-20: release candidates R1 and R2.** VERIFIED offline. Both use URAMDISK `4b6264dc`: routing kept, kmsg USB fallback, "Starting from USB...", stock FRM, no diag code.
  - R1 = crop kernel `b069a56c`. It is proven across BS6–BS10 cabinet boots.
  - R2 = native kernel `fb10194b`.
  - The pixels on screen are identical; both blink at routing.
  - Decision: R1 is the release candidate, chosen as the proven kernel with no visible difference. R2 is kept on the shelf.
  - Evidence: `build/daytona/r337/kernel-1400-n31/install-staging/boot-screen-release-candidates/README.md`.
- **2026-12-20: R1 cabinet check.** FROM-NOTES. The user reported "looks ok": centered pillarbox, USB path, normal menu.
  - Issue: the progress bars "seem to move backwards". The helper draws remaining time, `bar(340 + 120*remain/total)`, so the bar shrinks during wait (5 s window).
  - It then jumps back to almost full on the disk phase (30 s window) and shrinks again.
  - Decision: change to a filling, monotonic bar (R1b).
- **2026-12-20: R1b forward progress bar (UIMAGE `b069a56c`, URAMDISK `8784c259`).** VERIFIED offline; OPEN on hardware.
  - Change: only `/bootstatus` differs from R1. The fill holds its value at each phase or deadline change and is full on the handoff screens.
  - Offline result: an ARM replay of the BS8/BS10 timings gave 0 → 57/120 (wait), 57 → 59 (disk), then 120 at 6.4 s. The slow-disk and stock exits also passed. No backward frame appeared in any 100 ms sample.
  - Evidence: `build/daytona/r337/kernel-1400-n31/install-staging/boot-screen-release-candidates/R1b/README.md`.
- **2026-12-20: R1b cabinet check. PASS** (FROM-NOTES: the user said "looks good"). The bar moves forward and the USB path reaches the menu. R1b is the install candidate: nandc FAT image `01f2ab79`, replacing the installed `da8256ab`.
- **2026-12-20: R1b single-session nandc installer armed** (payload `9887bfa6`).
  - The session makes two backups, which must equal `da8256ab`. It then writes R1b and reads it back twice, expecting `01f2ab79`. On failure it restores the backup automatically.
  - ARM QEMU: 7 cases passed. Evidence: `build/daytona/r337/kernel-1400-n31/install-staging/install-r1b/dry-run.log`.
- **2026-12-20: R1b install attempt 1: NOT INSTALLED.** VERIFIED from the flash log. FEL listened from 16:22, but no device was ever detected, and the listener ended at 17:44 with `usb_bulk_recv ERROR -9 Pipe error`. The Mini booted the existing NAND (`da8256ab`). No NAND operation ran.
- **2026-12-20: R1b installed to NAND nandc. PASS.** VERIFIED.
  - Attempt 2 started after a full 15 s unplug; FEL steps 1–6 had exit 0. The receipt reads `backup-verified` / `install-verified`.
  - The two backups are `da8256ab` (`install-staging/nandc-backup-r1b/`), and the two read-backs are `01f2ab79` (`install-staging/nandc-readback-r1b/`). They were copied to the PC and their hashes were rechecked.
  - The Mini rebooted to the menu from NAND. Rollback = write `da8256ab` back.
- **2026-12-20: stick cleanup.** 24 test folders (`vf2-diag*`, `vf2-nandc-*`, `vf2-r1b-install`, 143 files) were archived to `build/daytona/r337/kernel-1400-n31/install-staging/stick-archive-20261220/`, hash-verified file by file, then deleted from the stick. The user's files and the runtime were left in place.
