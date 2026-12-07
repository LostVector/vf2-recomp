# VF2 standalone USB boot

Updated December 6, 2026. Offline payload built and verified; the hardware run
is pending. This record covers the first experiment in
[USB-RELEASE-HANDOFF.md](USB-RELEASE-HANDOFF.md).

## Hypothesis and decision criterion

If the ACM-CFW initramfs mounts a single FAT32 stick, mounts the
`boot/batocera` squashfs from it, and runs an init that loads the console's own
stock `mali.ko` plus its stock `libMali`/`libasound`, then the archived
interactive frontend will reach character select and play with the built-in
screen, controls, and speaker, while powering on without the stick still opens
the factory menu.

Measurement: on the Astro City Mini with the PC disconnected, reach character
select, finish one match, and check orientation, both button rows, audio, and
the volume chord; then power off, remove the stick, and confirm the factory
menu. Decision: accept the boot path if all of those hold and the stick is
never required for factory boot.

## Boot contract

The ACM-CFW environment in `nandb` replaces the stock `bootcmd` with:

```
bootcmd=if fatload sunxi_flash 2 48000000 uRamdisk; then run setargs_usb boot_usb; else run setargs_nand boot_normal; fi
setargs_usb=setenv bootargs console=${console} ramfs rdinit=/init root=/dev/sda1 ion_cma_512m=64m ... partitions=${partitions}
partitions=boot-res@nanda:env@nandb:boot@nandc:rootfs@nandd:savedata@nande:misc@nandf:UDISK@nandg
boot_usb=fatload sunxi_flash 2 43800000 uImage; bootm 0x43800000 0x48000000
```

The `partitions=` argument is what makes `/dev/nandd` exist during USB boot, so
the payload can use the console's own Mali module and libraries.

The ACM-CFW `/init` in the URAMDISK then:

1. mounts `/dev/sda1` read-only at `/boot_root`, retrying five times;
2. after five failures, `switch_root`s to `/dev/nandd` (the factory menu);
3. otherwise renames `boot/batocera.update` to `boot/batocera` if present and
   discards `boot/overlay.old`;
4. creates a 256 MiB tmpfs overlay and copies `boot/overlay` into it if present;
5. mounts `boot/batocera` (squashfs) on the overlay's lower layer, or mounts it
   directly read-only when overlayfs is unavailable;
6. moves `/boot`, `/overlay`, `/sys`, `/proc`, and `/dev` into the new root;
7. `exec switch_root /new_root /sbin/init`.

Consequences the payload respects:

- The squashfs contains empty `/boot`, `/overlay`, `/sys`, `/proc`, and `/dev`
  directories so the moves succeed in both overlayfs and read-only fallback.
- Root may be read-only, so `/tmp` and `/run` are mounted as tmpfs by our init.
- The FAT partition appears as `/boot` inside the new root, so the squashfs is
  at `/boot/boot/batocera` from our init's point of view and the ROM at
  `/boot/roms/vf2.zip`.

## Stick layout

One partition only, FAT32, so the kernel sees it as `/dev/sda1`:

```
/README.txt                 short setup note
/boot/batocera              squashfs built by tools/acm/build-usb-boot.sh
/roms/vf2.zip               user-supplied VF2 Version 2.1 ROM (not in git)
```

The ROM stays on the stick. The launcher deliberately omits `--release-rom`,
so the frontend opens the ZIP but never deletes or rewrites it.

## Squashfs contents

| Path | Purpose |
| --- | --- |
| `sbin/init` | our PID 1 (see `tools/acm/usb-boot/init`) |
| `bin/busybox`, `bin/sh` | stock ACM busybox 1.30.1, dynamically linked |
| `lib/*` | glibc 2.36 runtime from `build/acm/runtime` |
| `opt/vf2/vf2-acm` | archived known-good frontend, CRC32 `d40f78b7` |
| `opt/vf2/env.sh` | 106 environment variables from the archived run |
| `opt/vf2/asound.conf` | private card-1 ALSA default |
| `opt/vf2/run-vf2.sh` | loader + launch flags |
| `boot`, `overlay`, `sys`, `proc`, `dev` | empty mount points required by the initramfs |

`libMali.so`, `libasound.so.2`, and `mali.ko` are **not** in the payload. The
init mounts `/dev/nandd` read-only at `/stock` and uses the console's own files,
so proprietary runtime pieces are not redistributed.

## Launch flags and environment

The launcher runs:

```
/lib/ld-linux-armhf.so.3 --library-path /lib:/stock/usr/lib:/stock/lib \
  /opt/vf2/vf2-acm /boot/roms/vf2.zip \
  --rotate 270 --no-sound-board --detached-audio speaker \
  --report-every 300 --capture /run/vf2-capture.png --capture-frames 300
```

`env.sh` is generated from
`orca/archives/vf2-recomp/acm-detached-sound2-20261126/vf2-interactive-gpk-update.json`
and keeps the archived values, including `VF2_ATLAS_LIMIT_MB=16`,
`VF2_LINEOUT=32`, `VF2_SOUND_CPU=3`, `VF2_SIM_PRIO=5`, and
`VF2_SOUND_PRIO=10`. `ALSA_CONFIG_PATH` is set by the launcher to
`/opt/vf2/asound.conf`.

Before launching, `sbin/init`:

- mounts `/dev/nandd` at `/stock` with `-o ro,noload`;
- loads `/stock/lib/modules/3.4.113/kernel/drivers/sunxi-mali400-km/mali.ko`;
- sets the performance governor and the archived 1.344 GHz cap on all four
  cores;
- verifies `/dev/fb*` and `/dev/input/event*` exist and logs them.

`mali.ko` has vermagic `3.4.113 SMP preempt mod_unload ARMv7 p2v8`, matching
the ACM-CFW kernel, and no `__crc_` symbols, so there is no modversions check.

## Inputs

| Input | Source | SHA256 |
| --- | --- | --- |
| frontend | `orca/archives/vf2-recomp/acm-detached-sound2-20261126/vf2-acm-interactive-gpk` | `79ee5af9140e0fe4f5f85addc6149389f75a0f07600d60bd90e408e8c388ef29` |
| busybox | stock `/bin/busybox.nosuid` from `nandd.img` | `189fe7e40251a79bc029db93edd78ffed0c70cd319ab5dee2603ae7fdb267a2a` |
| runtime | `Downloads/astro-city-mini-tools/vf2-recomp/build/acm/runtime` (glibc 2.36) | shipped in the squashfs |
| stock libMali | `Downloads/astro-city-mini-tools/vf2-recomp/build/acm/stock/libMali.so` | `c14e05fcdc50fa236b899e6a78e9d17fc83b3ce491ca1c207e99ab4115ccb102` |
| stock libasound | `Downloads/astro-city-mini-tools/vf2-recomp/build/acm/stock/libasound.so.2` | `5137ffc68fd54ff4f40e7944b1cae115d26fe29c5b8e760b89fd6f361d4f637c` |
| stock mali.ko | `/lib/modules/3.4.113/kernel/drivers/sunxi-mali400-km/mali.ko` in `nandd.img` | `7356e891f2e2460a03caebab9b3095a68f30aa21fff18b74378b0c1f8a43f24d` |

## Offline verification performed

The container mounts only `Downloads/astro-city-mini-tools` at `/work`, so the
worktree scripts and the two input binaries are copied into `/tmp` first:

```
docker cp tools/acm/build-usb-boot.sh acm-vf2-armv7:/tmp/build-usb-boot.sh
docker cp tools/acm/usb-boot/init acm-vf2-armv7:/tmp/usb-src/init
docker cp tools/acm/usb-boot/run-vf2.sh acm-vf2-armv7:/tmp/usb-src/run-vf2.sh
docker cp tools/acm/usb-boot.env acm-vf2-armv7:/tmp/usb-src/env.sh
docker cp tools/acm/asound.conf acm-vf2-armv7:/tmp/usb-src/asound.conf
docker cp <archive>/vf2-acm-interactive-gpk acm-vf2-armv7:/tmp/usb-inputs/vf2-acm
docker cp <stock busybox> acm-vf2-armv7:/tmp/usb-inputs/busybox

docker exec acm-vf2-armv7 sh /tmp/build-usb-boot.sh \
  --binary /tmp/usb-inputs/vf2-acm \
  --busybox /tmp/usb-inputs/busybox \
  --runtime /work/vf2-recomp/build/acm/runtime \
  --stocklibs /work/vf2-recomp/build/acm/stock \
  --src /tmp/usb-src --out /work/usb-boot
```

Results:

- squashfs is a valid SQUASHFS 4:0 image, gzip, 128 KiB blocks;
- every expected file is present, with `sbin/init`, `bin/busybox`,
  `lib/ld-linux-armhf.so.3`, and `opt/vf2/vf2-acm` executable;
- `sbin/init` and `opt/vf2/run-vf2.sh` pass `sh -n` and
  `shellcheck -s sh -S error`;
- the embedded frontend SHA256 matches the archived binary
  `79ee5af9140e0fe4f5f85addc6149389f75a0f07600d60bd90e408e8c388ef29`;
- `ld-linux --list` resolves all eight libraries, including `libMali.so` and
  `libasound.so.2`;
- the payload busybox runs under `qemu-arm-static` and has `insmod`, `mount`,
  `poweroff`, `sleep`, `date`, `cat`, `ls`, and `tr`;
- the FAT32 image passes `fsck.vfat -n`, contains `boot/batocera`, and a
  round-trip copy back out hashes identically;
- `env.sh` sources cleanly (`VF2_ATLAS_LIMIT_MB=16`, `VF2_SOUND_CPU=3`,
  `VF2_LINEOUT=32`).

Artifacts (outside git, on the setup PC):

```
Downloads/astro-city-mini-tools/usb-boot/boot/batocera
  sha256 63133ea783352bc108b244974888ccd0c6ea93b262ad508b635cfee2a04a6207
  size 3,063,808
Downloads/astro-city-mini-tools/usb-boot/vf2-usb-boot.img
  size 67,108,864
  MBR, one 0x0c FAT32 partition at LBA 2048 (63 MiB), so it appears as /dev/sda1
  sha256 is recorded in usb-boot/manifest.sha256 for each build
```

The squashfs is reproducible (`-mkfs-time 0 -all-time 0`); the FAT image
differs between builds only in directory-entry timestamps. The image is a
layout-verification artifact. Do not `dd` it to a real stick unless that is an
explicit decision; formatting a stick erases user data.

## Hardware gate

The FEL upload for the one-time ACM-CFW install completed on December 6, 2026;
the on-device backup/write was still running when this entry was recorded. No
further FEL commands have been issued.

1. **Install ACM-CFW once (FEL upload done December 6, 2026).** It was not
   installed before this run. The exact procedure, what it writes,
   verification, and restore are in
   [One-time ACM-CFW install](#one-time-acm-cfw-install). It writes only
   `nandb` (env) and `nandc` (boot); `nandd` (stock rootfs) is untouched. The
   commands and outputs are in
   [Executed run](#executed-run-december-6-2026).
2. **Stick staged (done December 6, 2026).** Windows disk 1, Lexar JD
   FireFly, serial `AA04013000000513`, MBR, one 0x0c FAT32 partition at 1 MiB,
   drive `D:`, label `ASUS_BIOS`. Copied without formatting: `boot/batocera`
   (SHA256 `63133ea783352bc108b244974888ccd0c6ea93b262ad508b635cfee2a04a6207`),
   `roms/vf2.zip` (SHA256
   `5bb6dc6400be14a3ad575bd2e9b8fcdd60b26ae490f133ba009269c25536444b`),
   `roms/PUT-VF2-ZIP-HERE.txt`, and `README.txt`. The existing
   `ProArt-X870E-CREATOR-WIFI-ASUS-2503.CAP` and `System Volume Information`
   were left in place. Ejected with the Shell.Application Eject verb; `D:`
   disappeared.
3. **Run.** Insert the stick and power on. Expect the ACM-CFW loader, then the
   squashfs, then VF2. Reach character select, play a match, and check: 270°
   orientation, both action rows (Guard/Punch/Kick), audio from the built-in
   speaker, and the volume chord.
4. **Factory check.** Power off, remove the stick, power on, and confirm the
   factory menu.
5. **If it fails.** Record what is on screen. Check `vf2-boot.log` on the FAT
   root: `sbin/init` writes an "init reached" marker and, after a clean
   frontend exit, appends the frontend log and copies `vf2-capture.png` there.
   No marker means the failure is before our init (squashfs or loop mount).

## One-time ACM-CFW install

Status: **FEL upload complete December 6, 2026; on-device install pending
observation.** Approved by the user for this one run. It writes only `nandb`
(env) and `nandc` (boot); `nandd` (stock rootfs) is not touched.

### What the installer does

`install_uRamdisk` boots from RAM through FEL. Its `/init`:

1. mounts `/dev/sda1` read-write at `/tmp/usb`, retrying 30 times;
2. writes `/install.log` on the stick;
3. backs up `/dev/nanda` through `/dev/nandg` to `<stick>/backup/`, **skipping
   any file that already exists**;
4. writes the embedded 128 KiB `nandb.img` to `/dev/nandb` and the 8 MiB
   `nandc.img` to `/dev/nandc`, with `sync`;
5. reboots.

It does not format the stick, write `nanda/nandd/nande/nandf/nandg`, or read
the written bytes back. The fresh `backup/` folder is the pre-install recovery
point and is about 439 MB (nanda 2, nandb 2, nandc 8, nandd 290.5, nande 100,
nandf 2, nandg 34.75 MiB); the staged 14.9 GB stick has room.

### Inputs

| File | Size | SHA256 |
| --- | --- | --- |
| `data/fes1.bin` | 12,624 | `c52453e318ba23dd0160059f1b7c9d2af5bbc1d5f5c2385d3bca3f3f73cbfdd8` |
| `data/uImage` | 3,548,520 | `49d13a41bee06372f0247d2431b2314cceb595cca9cd47561d39cec8d3c6f4de` |
| `data/install_uRamdisk` | 6,472,174 | `893afb063f17fae6d06d574ede872a2cf4e2e6ca5b7e3b8836a899d677e1cfc4` |
| `data/u-boot-sun8iw5p1_memboot.bin` | 1,114,112 | `e29219cb0c41ca05a1c3be710b03020121acff8c772c265137b7251638637b00` |
| `data/restore_uRamdisk` | 6,473,240 | `e27a11d9d0c29c09e40211e350199e831686c24f4808ff490070fe7184c3e195` |
| embedded `nandb.img` | 131,072 | `e88c2f74201d0105488cef3aa9b2d22dd9108e4f6906e645fef757d4492f3c34` |
| embedded `nandc.img` | 8,388,608 | `1bc89f053737ea3b3cb88691154b40e3f083c83154d58dd771949414b37fdd70` |

### Physical steps

1. Insert the prepared stick into the **2P** port of the console.
2. Plug the console's **single** USB cable into its power port, but leave the
   PC end unplugged.
3. Set the console power switch to ON.
4. Start the installer command below. When it prompts, plug the cable into the
   PC. That one cable carries both power and data; there is no separate power
   cable. There is no button combo either: `sunxi-fel-handshake.exe`
   (sunxi-fel-unlocker) triggers FEL.
5. Wait for the handshake window to close (console in FEL mode). The script
   then uploads `fes1.bin`, `uImage`, `install_uRamdisk`, and the memboot
   u-boot to RAM and executes u-boot.
6. Watch the console screen. The installer mounts the stick, backs up the NAND,
   writes B and C, and reboots. Do not remove power or the stick until it
   reboots.

### Exact command

Once approved, run this from
`C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203`:

```
.\acm-backup-and-install.bat
```

The batch file pauses for the two physical prompts and then runs the
equivalent of:

```
.\data\sunxi-fel-handshake.exe
.\data\sunxi-fel.exe -v -p write 0x2000 data\fes1.bin
.\data\sunxi-fel.exe -v -p exe 0x2000
.\data\sunxi-fel.exe -v -p write 0x43800000 data\uImage
.\data\sunxi-fel.exe -v -p write 0x48000000 data\install_uRamdisk
.\data\sunxi-fel.exe -v -p write 0x47000000 data\u-boot-sun8iw5p1_memboot.bin
.\data\sunxi-fel.exe -v -p exe 0x47000000
```

The December 6, 2026 run used the same sequence directly rather than the batch
file, because its `pause` prompts need a keyboard. See
[Executed run](#executed-run-december-6-2026).

### Executed run (December 6, 2026)

The user approved the install in-session. The prepared stick was in the 2P
port, the console's single USB cable carried both power and data, and the power
switch was ON with the PC end unplugged. A supervisor-owned loop kept
`sunxi-fel-handshake.exe` running until the console appeared as
`USB\VID_1F3A&PID_EFE8\7&2E5F6FA0&0&3`. The batch file was not used because
its `pause` prompts need a keyboard; the same commands were run directly from
`C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203`,
checking every exit code and stopping on the first failure:

| # | Command | Start (PST) | End (PST) | Exit |
| --- | --- | --- | --- | --- |
| 1 | `data\sunxi-fel.exe -v -p write 0x2000 data\fes1.bin` | 19:00:05 | 19:00:05 | 0 |
| 2 | `data\sunxi-fel.exe -v -p exe 0x2000` | 19:00:05 | 19:00:05 | 0 |
| 3 | `data\sunxi-fel.exe -v -p write 0x43800000 data\uImage` | 19:00:05 | 19:00:24 | 0 |
| 4 | `data\sunxi-fel.exe -v -p write 0x48000000 data\install_uRamdisk` | 19:00:24 | 19:00:58 | 0 |
| 5 | `data\sunxi-fel.exe -v -p write 0x47000000 data\u-boot-sun8iw5p1_memboot.bin` | 19:00:58 | 19:01:03 | 0 |
| 6 | `data\sunxi-fel.exe -v -p exe 0x47000000` | 19:01:03 | 19:01:03 | 0 |

The preflight confirmed the FEL device was present and no handshake process
was running. Uploads ran at about 192 kB/s: 13 kB, 3,549 kB, 6,472 kB, and
1,114 kB. No FEL command was issued after step 6; the installer then ran on
the console. `install.log`, `backup/`, and the post-reboot behavior have not
been read back yet because the stick stayed in the console.

### Verify the write

1. Copy `<stick>/install.log` and the fresh `<stick>/backup/` folder to the PC.
2. `install.log` should contain "Updating NAND partition B (env)", "Updating
   NAND partition C (boot)", and "Installation finished, rebooting...".
3. Compare the fresh `backup/nandb.img` and `backup/nandc.img` to
   `backups/20261116-164406`. They are the **pre-install** images. Matching
   hashes confirm the console was still stock and the old backup was current.
   If they differ, keep the fresh backup and investigate before relying on the
   old one.
4. Functional check: with the stick inserted, the console boots our payload
   (proves the new `nandb` and `nandc`); without the stick, it boots the
   factory menu (proves `nandd` was not touched).
5. Optional exact readback: the installer does not read the partitions back.
   To compare bytes, boot a RAM image that copies `/dev/nandb` (first 128 KiB)
   and `/dev/nandc` to the stick, then compare to
   `e88c2f74201d0105488cef3aa9b2d22dd9108e4f6906e645fef757d4492f3c34` and
   `1bc89f053737ea3b3cb88691154b40e3f083c83154d58dd771949414b37fdd70`.

### Does the installer need a fresh backup first?

It takes one itself, but only for files that do not already exist. The staged
stick has no `backup/` folder, so the first run will take a complete fresh
backup. Do not create or copy a `backup/` folder onto the stick before the
install; a stale folder would be silently skipped. The PC-side
`backups/20261116-164406` remains an independent recovery point.

### Does the existing backup match the current console?

It could not be proven before the install without reading the live NAND. The
backup's `nandb.img` is the stock environment (`bootcmd=run setargs_nand
boot_normal`, no `setargs_usb`), and the console was user-confirmed to have no
ACM-CFW. The installer took a fresh pre-install backup as part of the
December 6, 2026 run; compare `<stick>/backup/nandb.img` and `nandc.img` to
`backups/20261116-164406` as in step 3 above. That comparison is still
pending.

### Restore

1. On a FAT32 stick, create a `backup/` folder at the root and copy
   `backups/20261116-164406/nandb.img` and `nandc.img` into it.
2. Insert it in the 2P port, connect the data cable, power on, and run the
   restore tool once approved:

```
.\acm-restore.bat
```

   or the same `sunxi-fel` sequence with `data\restore_uRamdisk` at
   `0x48000000` instead of `install_uRamdisk`.
3. The restore init writes only `/dev/nandb` and `/dev/nandc` from
   `<stick>/backup/`, syncs, and reboots. `nandd` is untouched.
4. Verify: without the stick, the factory menu boots; with the stick, the
   console no longer boots the USB payload because `nandb` is back to stock.

## Risks and fallbacks

- **Display path.** We do not run stock `/usr/bin/disptrans`. The RAM dev path
  also skipped it and worked with `--rotate 270`, but that path used a custom
  u-boot that set up the LCD. If the screen stays black while the frontend
  runs, the next step is to run `/stock/usr/bin/disptrans` or reproduce its
  LCD-enable ioctls.
- **Squashfs mounting.** The ACM-CFW init mounts `boot/batocera` without
  `-o loop`, relying on its initramfs busybox to auto-loop a regular file. This
  is the Batocera flow, but it is untested here. A mount failure drops to the
  ACM-CFW initramfs shell rather than the factory menu; removing the stick
  still restores factory boot.
- **Mali module load.** Vermagic matches and modversions are off, but the
  ACM-CFW kernel must still export the 148 symbols `mali.ko` imports. If
  `insmod` fails, EGL cannot start.
- **Overlayfs.** Handled: if the kernel lacks overlayfs, the squashfs is
  mounted read-only and our init put `/tmp` and `/run` on tmpfs.
- **FAT32 in the kernel.** Assumed from the Batocera flow; if `/dev/sda1`
  fails the five retries, the factory menu appears.
- **Audio card number.** `asound.conf` assumes card 1, matching the stock
  firmware. If the ACM-CFW kernel enumerates the codec differently, audio is
  silent; check `/proc/asound/cards`.
- **USB enumeration.** The stick must be a single partition so it appears as
  `/dev/sda1`.
- **Clock.** The init raises all cores to the archived 1.344 GHz performance
  cap, not stock 1.2 GHz. Stock-clock qualification is still open.
- **FAT writes.** The init only remounts `/boot` read-write to write a boot
  marker and, on clean exit, the log. A power cut during those small writes
  could dirty the FAT; a normal interactive run leaves the stick read-only.

## Recovery

- With the stick removed, the ACM-CFW initramfs fails to mount `/dev/sda1` and
  switch-roots to `/dev/nandd`, which is the untouched factory menu.
- To return to the stock boot environment, restore `nandb` and `nandc` from
  `backups/20261116-164406` with the package's `acm-restore.bat`/`.sh`.
- The stock rootfs `nandd` is never written by this work.

## Open items

- The one-time ACM-CFW install FEL upload ran on December 6, 2026 (see
  [Executed run](#executed-run-december-6-2026)); reading back `install.log`
  and `backup/` is pending.
- Run the hardware gate above and record screen, controls, audio, volume, and
  factory-boot results here.
- Qualify stock clocks separately before treating the 1.344 GHz cap as the
  release setting.
- Decide whether to keep the `--capture` frame for release builds; it is here
  to diagnose the first boot.
