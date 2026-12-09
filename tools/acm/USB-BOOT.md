# VF2 standalone USB boot

> The Phase 1 stock-menu overlay (VF2 as No. 38 in the factory launcher) is
> documented in [STOCK-MENU-OVERLAY.md](STOCK-MENU-OVERLAY.md). This file
> remains the standalone-payload and boot-chain record.

Updated December 6, 2026. The RAM-only diagnostic test passed: `/dev/sda1`
appeared on attempt 6 at 7.6 s, VF2 ran from the xz squashfs, and our init
handled input, audio, and volume. The stock 5-attempt window was the only
cause of the factory-menu fallback. A persistent nandc fix and a nandc-only
installer were built; the approved installer FEL sequence ran at 20:35-20:36
PST with every command exit 0, and the on-device result is pending read-back.
This record covers the first experiment in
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

1. mounts `/dev/sda1` read-only at `/boot_root`, retrying five times (the
   persistent fix below raises this to 30);
2. after the last failure, `switch_root`s to `/dev/nandd` (the factory menu);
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
| `opt/vf2/evlog` | static input-event logger; `-p` is the supervisor's power watcher |
| `opt/vf2/env.sh` | 106 environment variables from the archived run |
| `opt/vf2/asound.conf` | private card-1 ALSA default |
| `opt/vf2/run-vf2.sh` | loader + launch flags |
| `opt/vf2/compose-icon` | static badge composer, run by init for ID 50 |
| `opt/vf2/vf2-mqreset` | static helper that unlinks the display daemon's two message queues |
| `opt/vf2/switchroot` | static `switch_root` helper used by the stock overlay path |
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
docker cp tools/acm/usb-boot/. acm-vf2-armv7:/tmp/usb-src/
docker cp tools/acm/usb-boot.env acm-vf2-armv7:/tmp/usb-src/env.sh
docker cp tools/acm/asound.conf acm-vf2-armv7:/tmp/usb-src/asound.conf
docker cp <archive>/vf2-acm-interactive-gpk acm-vf2-armv7:/tmp/usb-inputs/vf2-acm
docker cp <stock busybox> acm-vf2-armv7:/tmp/usb-inputs/busybox

docker exec acm-vf2-armv7 sh /tmp/build-usb-boot.sh \
  --binary /tmp/usb-inputs/vf2-acm \
  --busybox /tmp/usb-inputs/busybox \
  --runtime /work/vf2-recomp/build/acm/runtime \
  --stocklibs /work/vf2-recomp/build/acm/stock \
  --src /tmp/usb-src --out /work/usb-boot \
  --kernel-config /work/usb-boot/diag/acm_config.txt \
  --stb /work/vf2-recomp/third_party/stb
```

The source copy is now the whole `tools/acm/usb-boot/` directory: the build
also needs `compose-icon.c`, `evlog.c`, `mqreset.c`, `switchroot.c`, the
supervisor, the dispatcher and the stock hooks for the stock-menu payload.
`--stb` points at `stb_image.h`; the default only works when the script is run
from the repo checkout, not from `/tmp`.

`--kernel-config` is the `.config` embedded in the ACM-CFW uImage. The build
refuses to run unless that config enables squashfs xz, devtmpfs, tmpfs, ext4,
vfat, loop, overlayfs ("overlayfs"), the FAT codepages, modules without
modversions, the sunxi NAND block driver, the framebuffer, evdev, and the sunxi
audio codec.

Results:

- squashfs is a valid SQUASHFS 4:0 image, **xz**, 128 KiB blocks (the kernel
  has `CONFIG_SQUASHFS_XZ=y` and `# CONFIG_SQUASHFS_ZLIB is not set`);
- every expected file is present, with `sbin/init`, `bin/busybox`,
  `lib/ld-linux-armhf.so.3`, and `opt/vf2/vf2-acm` executable;
- `sbin/init` and `opt/vf2/run-vf2.sh` pass `sh -n` and
  `shellcheck -s sh -S error`;
- the embedded frontend SHA256 matches the archived binary
  `79ee5af9140e0fe4f5f85addc6149389f75a0f07600d60bd90e408e8c388ef29`;
- `opt/vf2/evlog` is a statically linked ARMv7 executable (no interpreter), and
  its `evlog.c` compiles clean with `-Wall -Wextra`;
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
  sha256 f434ee5c3eb0e5a39630e477e4ff0d3cd79845b7b8311d25342de70777b2d219
  size 2,842,624
  compressor xz, 128 KiB blocks
  contains opt/vf2/evlog (diagnostic power-switch build)
Downloads/astro-city-mini-tools/usb-boot/vf2-usb-boot.img
  size 67,108,864
  MBR, one 0x0c FAT32 partition at LBA 2048 (63 MiB), so it appears as /dev/sda1
  sha256 is recorded in usb-boot/manifest.sha256 for each build
Downloads/astro-city-mini-tools/usb-boot-prev/batocera-1e2c68f9
  sha256 1e2c68f953b09bff62440a068908ce7b880bb874d2a1a9e97902e5e4448d6e6a
  the prior payload (no evlog), kept until the diagnostic one is verified
```

The earlier build used gzip and is invalid for this kernel; its hash
`63133ea783352bc108b244974888ccd0c6ea93b262ad508b635cfee2a04a6207` must not be
used. The stick still carried that image during the first boot attempt.

The squashfs is reproducible (`-mkfs-time 0 -all-time 0`); the FAT image
differs between builds only in directory-entry timestamps. The image is a
layout-verification artifact. Do not `dd` it to a real stick unless that is an
explicit decision; formatting a stick erases user data.

## Hardware gate

The one-time ACM-CFW install is complete and verified: `install.log` reports
the nandb/nandc writes, the fresh backup matches the November 16 boot
partitions, and powering on with the stick fell back to the factory menu. The
gzip squashfs was invalid for this kernel and has been rebuilt as xz. The
RAM-only 30 s test then passed, so the remaining step is to install the
persistent nandc fix; the NAND write needs explicit user approval.

1. **Install ACM-CFW once: done December 6, 2026.** Verified from
   `install.log` and the fresh `backup/`. It wrote only `nandb` (env) and
   `nandc` (boot); `nandd` (stock rootfs) is untouched. See
   [Executed run](#executed-run-december-6-2026) and
   [Post-install result](#post-install-result-december-6-2026).
2. **Stick staged: done.** Windows disk 1, Lexar JD FireFly, serial
   `AA04013000000513`, MBR, one 0x0c FAT32 partition at 1 MiB, label
   `ASUS_BIOS`. The stick holds `roms/vf2.zip` (SHA256
   `5bb6dc6400be14a3ad575bd2e9b8fcdd60b26ae490f133ba009269c25536444b`),
   `roms/PUT-VF2-ZIP-HERE.txt`, `README.txt`, the install `backup/` folder, the
   user's BIOS `.CAP`, and the xz `boot/batocera` (SHA256
   `8b245fe9df84516e1cfa4d8c487c721205f38f9f1beec1b571d39fc3b874e1c2`). The
   old gzip image
   `63133ea783352bc108b244974888ccd0c6ea93b262ad508b635cfee2a04a6207` must not
   be used. Do not touch `backup/`.
3. **RAM test: passed December 6, 2026.** FEL-booted `acm_uimage.bin` +
   `acm-diag-uramdisk` + the LCD-patched u-boot. It wrote no NAND and reached
   VF2 attract mode; `/dev/sda1` mounted on attempt 6 at 7.6 s. See
   [RAM-only 30 s USB-wait test](#ram-only-30-s-usb-wait-test).
4. **Install the nandc-only fix: FEL run done, read-back pending.** The user
   approved the write, and the installer FEL sequence ran December 6, 2026 at
   20:35-20:36 PST with all six commands exit 0. It writes only `/dev/nandc`,
   keeps the existing skip-if-exists backup behavior, and logs to `install.log`.
   The stick still needs to be read back. See
   [Persistent fix: 30-attempt nandc](#persistent-fix-30-attempt-nandc).
5. **Run the normal path.** Insert the stick and power on. Expect the ACM-CFW
   loader, then the xz squashfs, then VF2. Reach character select, play a
   match, and check: 270° orientation, both action rows (Guard/Punch/Kick),
   audio from the built-in speaker, and the volume chord.
6. **Factory check.** Power off, remove the stick, power on, and confirm the
   factory menu. The fixed init waits up to 30 s before falling back.
7. **If it fails.** Record what is on screen, then copy `acm-diag.log` and
   `vf2-boot.log` off the FAT root. `sbin/init` writes an "init reached" marker
   and, after a clean frontend exit, appends the frontend log and copies
   `vf2-capture.png`. No marker means the failure is before our init.

## One-time ACM-CFW install

Status: **complete and verified December 6, 2026.** Approved by the user for
that one run. It wrote only `nandb` (env) and `nandc` (boot); `nandd` (stock
rootfs) was not touched. The first boot then fell back to the factory menu; see
[Post-install result](#post-install-result-december-6-2026).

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

### Post-install result (December 6, 2026)

The supervisor read the stick after the console rebooted:

- `install.log` contains "USB root device found... mounting", "Found.
  Updating NAND partition B (env)", "Found. Updating NAND partition C (boot)",
  and "Installation finished, rebooting...".
- `backup/` holds all seven images, nanda through nandg. The fresh
  `nanda.img`, `nandb.img`, `nandc.img`, and `nandf.img` match
  `backups/20261116-164406` exactly; `nandd`, `nande`, and `nandg` differ,
  which is expected wear from normal use. The November 16 boot-partition
  backup is therefore a valid restore point.
- After the reboot the console showed the **factory menu**, not VF2. There is
  no `vf2-boot.log` on the stick, so our `/sbin/init` never ran.
- The user observed **LOADING for about 8 seconds**, then the factory menu.
  That is consistent with the ACM-CFW URAMDISK running and falling back, but a
  stock boot cannot be ruled out from the screen alone.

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

## Diagnosis after the first USB boot attempt

### Exact USB detection in the ACM-CFW URAMDISK

`nandc.img` (the 8 MiB ACM-CFW boot partition, sha256
`1bc89f053737ea3b3cb88691154b40e3f083c83154d58dd771949414b37fdd70`) is FAT12
with `UIMAGE` and `URAMDISK`. The `URAMDISK` (sha256
`42bece325d8d8cec4d5101fea0d9eb5a96b5ac984fe0276e3eaa2c3f32db3a4b`) has this
`/init`; the USB section is quoted verbatim:

```
do_mount() {
    if mount -o ro "${1}"           /boot_root; then return 0; fi
    return 1
}
...
    for i in 1 2 3 4 5; do    
        if ! do_mount "/dev/sda1"
        then
            echo "Waiting for the root device"
            sleep 1
        else
            echo "USB root device found... mounting"
            break
        fi
        if [[ $i -eq 5 ]];
        then
            echo "No USB found, booting internal"
            mkdir -p /tmp/nandd
            mount /dev/nandd   /tmp/nandd
	    mount --move /sys  /tmp/nandd/sys 
	    mount --move /proc /tmp/nandd/proc
	    sleep 3
            exec switch_root   /tmp/nandd /sbin/init
        fi
    done
```

- Device: `/dev/sda1`, tried immediately and then after each 1 s sleep.
- Retries: 5 total, so about 4-5 seconds after the init starts.
- Mount: `mount -o ro /dev/sda1 /boot_root`, with no explicit filesystem type.
- Squashfs: `mount /boot_root/boot/batocera /overlay_root/base || return 1`.
  On failure `do_root` returns 1; the outer block prints `oooutch !` and runs
  `/bin/ash`. It does **not** fall back to the factory menu.
- Screen output: none. The init only uses `echo`, and the kernel command line
  is `console=ttyS0,115200`, so those messages go to the UART, not the LCD.
  There is no `fbv`/`fbset` or "LOADING" branch in this init. The LOADING
  animation comes from the stock init after `switch_root`, or from u-boot.

### Why it fell back: confirmed

1. **Five-second window too short — confirmed.** The diagnostic init mounted
   `/dev/sda1` on attempt 6 at 7.62 s. The stock loop gives up after attempt 5
   at about 5 s, so it missed the stick by one try. The installer kernel's
   30 x 1 s window always had enough time for this Lexar stick.
2. **Enumeration behind the 2P port/hub is slow enough to miss the window.**
   This is the same failure as 1, not an independent cause.
3. **The stick did not enumerate as `/dev/sda1` — ruled out.** The log shows
   both `/dev/sda` (8:0, 15,663,104 blocks) and `/dev/sda1` (8:1, 15,662,080
   blocks); it never appeared as `sdb`.
4. **Media state or mount flags — ruled out.** The diagnostic init mounted the
   stick read-only and every later step returned 0: tmpfs, squashfs, overlayfs,
   and the `/boot` move.
5. **vfat, codepage, 1 MiB offset, type 0x0c, label, or a required file.**
   Ruled out: the kernel has `CONFIG_VFAT_FS=y`, `CONFIG_FAT_FS=y`, and the 437
   and ISO8859-1 codepages; type 0x0c at LBA 2048 is standard; the init checks
   no label; `boot/batocera` exists; and the installer mounted the same stick.
6. **USB host/power in the ACM-CFW kernel.** Low: both kernels have
   `CONFIG_USB_SUNXI_HCD0`, EHCI0, OHCI0, `CONFIG_USB_STORAGE`, SCSI, and
   `CONFIG_BLK_DEV_SD` built in.
7. **Squashfs compressor (fixed and confirmed).** The ACM-CFW kernel has
   `CONFIG_SQUASHFS_XZ=y` and `# CONFIG_SQUASHFS_ZLIB is not set`, so the first
   image (gzip) could never have mounted. That would have produced the
   `oooutch !` shell, not the factory menu, so it was a second bug rather than
   the observed fallback. The rebuilt xz payload mounted with `rc=0` in the
   diagnostic run.

The factory menu alone could not distinguish a stock boot from an ACM-CFW
fallback. The install log proved nandb/nandc were written, and the RAM test
made the running init identify itself.

### Kernel features the payload depends on

Extracted from the ACM-CFW uImage (`#31 SMP PREEMPT`, 3.4.113):

| Feature | Config value | Result |
| --- | --- | --- |
| squashfs | `CONFIG_SQUASHFS=y` | present |
| squashfs xz | `CONFIG_SQUASHFS_XZ=y` | **required; gzip is not built** |
| squashfs zlib | `# CONFIG_SQUASHFS_ZLIB is not set` | gzip image cannot mount |
| devtmpfs | `CONFIG_DEVTMPFS=y`, `CONFIG_DEVTMPFS_MOUNT=y` | present |
| tmpfs | `CONFIG_TMPFS=y` | present |
| ext4 | `CONFIG_EXT4_FS=y` | present for `nandd` ro,noload |
| vfat/FAT | `CONFIG_VFAT_FS=y`, `CONFIG_FAT_FS=y` | present |
| FAT codepages | `CONFIG_NLS_CODEPAGE_437=y`, `CONFIG_NLS_ISO8859_1=y` | present |
| loop devices | `CONFIG_BLK_DEV_LOOP=y` (8 minors) | present |
| overlayfs | `CONFIG_OVERLAYFS_FS=y` | present, mounted as `-t overlayfs` |
| modules | `CONFIG_MODULES=y`, `# CONFIG_MODVERSIONS is not set` | matches `mali.ko` |
| NAND block | `CONFIG_BLK_SUNXI_NAND=y` | creates `/dev/nandd` |
| framebuffer | `CONFIG_FB_SUNXI=y` | present |
| input | `CONFIG_INPUT_EVDEV=y` | present |
| audio | `CONFIG_SND=y`, `CONFIG_SND_SOC=y`, `CONFIG_SND_SUNXI_SOC_AUDIOCODEC=y` | present |
| proc/sysfs | `CONFIG_PROC_FS=y`, `CONFIG_SYSFS=y` | present |

No other payload assumption changed. The only new blocker is the compressor.

### RAM-test u-boot bootargs

The RAM test uses the LCD-patched RAM-only u-boot
`Downloads/astro-city-mini-tools/vf2-recomp/build/acm/u-boot-acm-lcd.bin`
(SHA256 `425f5f15dee05516e30e10eeddb19e43f81387186ac830633d1da2518dfc1e96`,
1,114,112 bytes), produced by `tools/acm/patch-memboot.py` from the installer's
`data/u-boot-sun8iw5p1_memboot.bin`. The patch changes exactly one byte: the
`disp_init` `screen0_output_type` value from 3 (HDMI) to 1 (LCD). The stock
memboot selects HDMI and leaves this console's LCD dark; the RAM development
sessions that displayed VF2 used this patched copy. Its `bootcmd` is otherwise
byte-identical:

```
bootcmd=setenv bootargs console=ttyS0,115200 ramfs rdinit=/init loglevel=${loglevel}; bootm 0x43800000 0x48000000
```

It does **not** pass `root=/dev/sda1` or `partitions=`. That is still suitable
for this test:

- `rdinit=/init` runs the URAMDISK init, and that init mounts `/dev/sda1`
  explicitly; `root=` is unused while the initramfs is running.
- `/dev/nandd` does not depend on the cmdline here: the memboot package embeds
  a `partitions` script section (boot-res, env, boot, rootfs, savedata, misc,
  UDISK), and `CONFIG_BLK_SUNXI_NAND=y` creates the block devices. The
  installer read all seven partitions under these same bootargs.

No `partitions=` patch is needed for the test; the only memboot change is the
LCD output selector. If the fallback turns out to lack `/dev/nandd`, the next
step is a RAM-only u-boot copy with `partitions=` appended, using the same
`patch-memboot.py` script-section/header-CRC pattern.

## RAM-only 30 s USB-wait test

Status: **passed December 6, 2026.** This was the ACM-CFW kernel plus a copy of
its URAMDISK whose `/init` differs only in the USB wait and logging. It wrote
no NAND partition. The console booted the xz squashfs and our init, and VF2
ran. The 5-attempt loop was the only cause of the earlier factory-menu
fallback.

Built with `tools/acm/build-acm-diag.py` and
`tools/acm/acm-diag-init.sh`; outputs are outside git in
`Downloads/astro-city-mini-tools/usb-boot/diag/`:

| Artifact | Size | SHA256 |
| --- | --- | --- |
| `acm_uimage.bin` (ACM-CFW kernel, from nandc FAT `UIMAGE`) | 3,609,392 | `13286c3651b26ea2baad885ad7e6f56d748f117e8bb4aeee35556256c3f3dc60` |
| `acm-diag-uramdisk` (patched URAMDISK) | 515,877 | `50e372fa46348031be8c51d8a4b6bf64fd126b3382568095c423cafcc28b86b5` |
| `nandc.img` (source) | 8,388,608 | `1bc89f053737ea3b3cb88691154b40e3f083c83154d58dd771949414b37fdd70` |
| `init` (replacement) | 4,908 | `9803a8623649abe469769e6748835f3f7faa45fb4008a0d2f65f386847f2478e` |
| `u-boot-acm-lcd.bin` (LCD-selecting memboot) | 1,114,112 | `425f5f15dee05516e30e10eeddb19e43f81387186ac830633d1da2518dfc1e96` |

Changes in the patched `/init`:

- 30 attempts, 1 s apart, instead of 5;
- after the stick mounts, remount rw briefly and append to
  `/boot_root/acm-diag.log`: the successful attempt, `/proc/filesystems`,
  `ls -l /dev/sd*`, `/proc/partitions`, and a timestamped status line for the
  tmpfs, saved-overlay, squashfs, overlayfs/direct-root, and `/boot` move
  steps;
- remount ro before moving mounts; the rest of the flow is unchanged.

`sh -n` and `shellcheck -s sh -S error` pass. The rebuilt uImage's header and
data CRCs and its embedded `init` were read back and verified.

Exact FEL sequence (RAM only; no `nandb`/`nandc` write). The console must run
the continuous handshake loop first; **do not start a second handshake**.
Run from the installer package so `data\fes1.bin` resolves; the diagnostic and
LCD u-boot files are absolute paths below.

```
C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203\data\sunxi-fel.exe -v -p write 0x2000 data\fes1.bin
C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203\data\sunxi-fel.exe -v -p exe 0x2000
C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203\data\sunxi-fel.exe -v -p write 0x43800000 C:\Users\rkuo\Downloads\astro-city-mini-tools\usb-boot\diag\acm_uimage.bin
C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203\data\sunxi-fel.exe -v -p write 0x48000000 C:\Users\rkuo\Downloads\astro-city-mini-tools\usb-boot\diag\acm-diag-uramdisk
C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203\data\sunxi-fel.exe -v -p write 0x47000000 C:\Users\rkuo\Downloads\astro-city-mini-tools\vf2-recomp\build\acm\u-boot-acm-lcd.bin
C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203\data\sunxi-fel.exe -v -p exe 0x47000000
```

The LCD-patched u-boot is used, not `data\u-boot-sun8iw5p1_memboot.bin`: the
stock memboot selects HDMI and would leave the console's LCD dark.

Prerequisite: the stick carries the rebuilt xz `boot/batocera`
(`8b245fe9df84516e1cfa4d8c487c721205f38f9f1beec1b571d39fc3b874e1c2`), not the
old gzip image. The ROM and the install `backup/` folder were untouched.

Result (FEL uploads at 20:06:05-20:06:33 PST; all six commands exited 0):

- `/dev/sda1` mounted on **attempt 6 at uptime 7.62 s**. `/dev/sda` was present
  as 15,663,104 blocks and `/dev/sda1` as 15,662,080 blocks; the partition table
  also showed all seven NAND partitions.
- tmpfs overlay, xz squashfs, overlayfs, and the `/boot` move all returned 0.
- our init reached at uptime 8 s. EGL reported a 480x800 surface with 4x MSAA
  at 496x384; VF2 ran **9,206 frames in 161.983 s at 56.83 fps**, peak RSS
  **134,648 KiB**, with **0 audio underruns, 0 errors, and 0 dropped ticks**.
  The volume chord stepped from 61% to 100%, and the frontend exited cleanly.

The two logs are committed with this record (they contain no ROM data):

| Log | Size | SHA256 |
| --- | --- | --- |
| [`diag-run/acm-diag.log`](diag-run/acm-diag.log) | 1,068 | `2c57c8d6463918a814b5424852d77f054507fb04186105335279eb07e16b3e01` |
| [`diag-run/vf2-boot.log`](diag-run/vf2-boot.log) | 6,880 | `1eb1ae10779047dad096af3f26a41b80fba6db6f8bb8bf82757399a5e5a469f0` |

This isolates the fault to the 5 s window. The persistent fix below raises it
to 30 attempts.

## Persistent fix: 30-attempt nandc

Status: **built and verified offline; the approved nandc-only install FEL
sequence ran December 6, 2026 at 20:35-20:36 PST, all six commands exit 0. The
on-device install and read-back are pending.** This changes only the ACM-CFW
`nandc` boot partition. `nandb` (env) already holds the ACM-CFW boot
environment and is not written.

### What changes

The stock URAMDISK `/init` is kept byte-for-byte except for the USB wait:

```diff
-    for i in 1 2 3 4 5; do    
+    for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30; do    
...
-        if [[ $i -eq 5 ]];
+        if [[ $i -eq 30 ]];
```

The production image has no diagnostic rw remount and no `acm-diag.log`
writes. The UIMAGE file, the FAT boot sector, every other cpio entry (name,
mode, inode, mtime, data), and the URAMDISK uImage header fields are preserved.
The URAMDISK payload is recompressed, so its size changes from 516,297 to
515,362 bytes; the file's FAT chain is reallocated and the directory entry size
is updated.

Built with:

```
python tools/acm/build-acm-nandc.py \
  --nandc Downloads/astro-city-mini-tools/usb-boot/diag/nandc.img \
  --init tools/acm/acm-init-30.sh \
  --out Downloads/astro-city-mini-tools/usb-boot/nandc-fix
```

Artifacts (outside git unless listed):

| Artifact | Size | SHA256 |
| --- | --- | --- |
| installed/base `nandc.img` | 8,388,608 | `1bc89f053737ea3b3cb88691154b40e3f083c83154d58dd771949414b37fdd70` |
| new `nandc.img` | 8,388,608 | `5cab8e02adb30adb6182929a48bad4640de64dbc0876a8b21263a68f88e9718f` |
| `UIMAGE` (unchanged) | 3,609,392 | `13286c3651b26ea2baad885ad7e6f56d748f117e8bb4aeee35556256c3f3dc60` |
| new `URAMDISK` | 515,362 | `1368a3f634a961fde7fd9bd1bd3738fa1d9251979858565a4e6ed8f0737ccce8` |
| new `/init` (source `tools/acm/acm-init-30.sh`) | 2,885 | `72c2a6adb57257d10c1d37cc05c668e27692b06541e70a7e8ae2355151c41eec` |
| original `/init` (`acm_init.orig`) | 2,813 | `80a57d0f83f9e515bff86bea0224e805da1642bc511226814d94dba5665be0ca` |

Verification performed:

- extracted `URAMDISK` back out of the new FAT image and read its cpio: the
  `/init` equals `acm-init-30.sh`, and every other entry's name, mode, and data
  equals the original;
- `UIMAGE` reads back byte-identical to the base image;
- the rebuilt uImage header and data CRCs pass;
- `fsck.vfat -n` reports `3 files, 2015/2036 clusters` and exits 0;
- `mdir` lists `UIMAGE` and `URAMDISK` with their original timestamps and the
  new sizes;
- `sh -n` and `shellcheck -s sh -S error` pass on the new `/init`.

### nandc-only installer

The stock `install_uRamdisk` (sha256
`893afb063f17fae6d06d574ede872a2cf4e2e6ca5b7e3b8836a899d677e1cfc4`) is
repacked with the new `data/nandc.img`; `data/nandb.img` is dropped. Its
`/init` is the stock installer with only the nandb write removed:

```diff
     # Perform the actual installation
-    echo "Looking for updated nandb.img..." >> /tmp/usb/install.log
-    fbv -s 1 /data/acm_install_s004.png
-    if [[ -f /data/nandb.img ]]; then
-	echo "Found. Updating NAND partition B (env)" >> /tmp/usb/install.log
-    	cat /data/nandb.img > /dev/nandb
-    	sync
-    else
-	echo "*** ERROR: nandb.img not found!" >> /tmp/usb/install.log
-	return 1
-    fi
+    # nandb (env) already holds the ACM-CFW boot environment; do not write it.
+    echo "NAND partition B (env) left unchanged" >> /tmp/usb/install.log
 
     echo "Looking for updated nandc.img..." >> /tmp/usb/install.log
     if [[ -f /data/nandc.img ]]; then
```

The 30-attempt USB wait, the skip-if-exists backup loop for nanda through
nandg, the splash screens, `install.log`, and the final reboot are unchanged.
Only `/dev/nandc` is written; the backup loop only reads NAND.

Built with:

```
python tools/acm/build-acm-nandc-installer.py \
  --install-uramdisk Downloads/astro-city-mini-tools/package/acm-install_20221203/data/install_uRamdisk \
  --nandc Downloads/astro-city-mini-tools/usb-boot/nandc-fix/nandc.img \
  --init tools/acm/acm-install-nandc-init.sh \
  --out Downloads/astro-city-mini-tools/usb-boot/nandc-fix
```

| Artifact | Size | SHA256 |
| --- | --- | --- |
| `install_nandc_uRamdisk` | 6,473,916 | `8e1caba09053a02ea4c7a04c03415214eafcfb324260b90f3bc900cb9608f728` |
| `acm-install-nandc-init.sh` | 2,135 | `e21eaeaead8fbbd07e70cab654871af7f9d59baeb6269470eca1a74de780a4bf` |

Verification performed: the installer uImage header and data CRCs pass; the
embedded `data/nandc.img` equals the new `nandc.img`; the embedded `/init`
equals `acm-install-nandc-init.sh`; `data/nandb.img` is absent; all other cpio
entries are unchanged.

### Install FEL sequence (RAM only)

The console must run the continuous handshake loop first; **do not start a
second handshake**. Run from the installer package so `data\fes1.bin`
resolves.

```
C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203\data\sunxi-fel.exe -v -p write 0x2000 data\fes1.bin
C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203\data\sunxi-fel.exe -v -p exe 0x2000
C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203\data\sunxi-fel.exe -v -p write 0x43800000 data\uImage
C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203\data\sunxi-fel.exe -v -p write 0x48000000 C:\Users\rkuo\Downloads\astro-city-mini-tools\usb-boot\nandc-fix\install_nandc_uRamdisk
C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203\data\sunxi-fel.exe -v -p write 0x47000000 C:\Users\rkuo\Downloads\astro-city-mini-tools\vf2-recomp\build\acm\u-boot-acm-lcd.bin
C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203\data\sunxi-fel.exe -v -p exe 0x47000000
```

Step 3 uses the installer package's own kernel, `data\uImage` (sha256
`49d13a41bee06372f0247d2431b2314cceb595cca9cd47561d39cec8d3c6f4de`,
3,548,520 bytes), matching the proven install run rather than the ACM-CFW
`UIMAGE` used by the diagnostic test.

#### Executed run (December 6, 2026)

The user approved the nandc write. The supervisor owned the handshake; the
preflight confirmed the FEL device was present and no `sunxi-fel-handshake`
process was running. Commands ran in order from
`C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203`,
stopping at the first failure (none):

| # | Command | Start (PST) | End (PST) | Elapsed | Exit |
| --- | --- | --- | --- | --- | --- |
| 1 | `data\sunxi-fel.exe -v -p write 0x2000 data\fes1.bin` | 20:35:21 | 20:35:21 | 0.1 s | 0 |
| 2 | `data\sunxi-fel.exe -v -p exe 0x2000` | 20:35:21 | 20:35:21 | 0.0 s | 0 |
| 3 | `data\sunxi-fel.exe -v -p write 0x43800000 data\uImage` | 20:35:21 | 20:35:39 | 18.6 s | 0 |
| 4 | `data\sunxi-fel.exe -v -p write 0x48000000 <nandc-fix>\install_nandc_uRamdisk` | 20:35:39 | 20:36:13 | 33.7 s | 0 |
| 5 | `data\sunxi-fel.exe -v -p write 0x47000000 <vf2-recomp>\build\acm\u-boot-acm-lcd.bin` | 20:36:13 | 20:36:19 | 5.8 s | 0 |
| 6 | `data\sunxi-fel.exe -v -p exe 0x47000000` | 20:36:19 | 20:36:19 | 0.0 s | 0 |

No FEL command was issued after step 6; the installer then runs on the
console. The stick has not been read back yet because it is still in the
console, so `install.log` and `backup/` verification are pending.

On success `install.log` contains "NAND partition B (env) left unchanged" and
"Found. Updating NAND partition C (boot)", and does not contain "Updating NAND
partition B (env)". The console reboots into the new nandc; with the stick in
place it should reach VF2 after the usual USB enumeration delay. Removing the
stick afterward still reaches the factory menu, after up to 30 s of retries.
To roll back, restore `nandb` and `nandc` from `backups/20261116-164406` with
the package restore tool.

#### Executed run (December 6, 2026, 21:51 PST): early-exit nandc

The user approved the 5 s early-exit nandc from `e779800`. The supervisor
verified that the installer writes only nandc and that the embedded nandc
differs from the installed one only by the early-exit lines, and confirmed the
stick already carries `boot/batocera` `1e2c68f9...`. The supervisor owned the
handshake; the preflight found `USB\VID_1F3A&PID_EFE8` present with no
`sunxi-fel-handshake` process running, and the three images matched their
hashes: `install_nandc_uRamdisk` `d9ecd07a...`, `data\uImage` `49d13a41...`,
`u-boot-acm-lcd.bin` `425f5f15...`. Commands ran in order from
`C:\Users\rkuo\Downloads\astro-city-mini-tools\package\acm-install_20221203`,
stopping at the first failure (none):

| # | Command | Start | End | Elapsed | Exit |
| --- | --- | --- | --- | --- | --- |
| 1 | `data\sunxi-fel.exe -v -p write 0x2000 data\fes1.bin` | 21:51:10 | 21:51:11 | 0.1 s | 0 |
| 2 | `data\sunxi-fel.exe -v -p exe 0x2000` | 21:51:11 | 21:51:11 | 0.0 s | 0 |
| 3 | `data\sunxi-fel.exe -v -p write 0x43800000 data\uImage` | 21:51:11 | 21:51:29 | 18.6 s | 0 |
| 4 | `data\sunxi-fel.exe -v -p write 0x48000000 <nandc-early>\install_nandc_uRamdisk` | 21:51:29 | 21:52:03 | 33.7 s | 0 |
| 5 | `data\sunxi-fel.exe -v -p write 0x47000000 <vf2-recomp>\build\acm\u-boot-acm-lcd.bin` | 21:52:03 | 21:52:09 | 5.8 s | 0 |
| 6 | `data\sunxi-fel.exe -v -p exe 0x47000000` | 21:52:09 | 21:52:09 | 0.0 s | 0 |

No FEL command was issued after step 6; the FEL device disappeared as the
installer booted, so FEL activity stopped. The installer then writes
`/dev/nandc` and reboots. `install.log` and the backup read-back are pending
because the stick is still in the console.

## NAND boot result and display fix (December 7, 2026)

The supervisor booted the stick on the console's own NAND u-boot. VF2 ran, but
the picture was shrunk and left-aligned, with only about the bottom fifth of
the frame visible, and the power switch did not exit VF2. The stick's
`vf2-boot.log` held only `init reached ... 00:01:55`; the frontend log lived on
tmpfs and was lost when the cable was pulled.

Cause: the production NAND u-boot leaves the display in its HDMI-style default
(the stock `disp_init.screen0_output_type=3`, which `patch-memboot.py` changes
to 1 for the RAM u-boot). The stock rootfs repairs this at boot:
`change_output.sh 0` writes `lcd_para=0`, pulses `reload_lcd_panel_func` and
`lcd` 0->1, then sets the framebuffer. The stock `disptrans` daemon does the
same from `fb_set(480,800)` and `hdmi_lcd_switch(0)`, and
`/usr/bin/astro-shutdown` sets 480x800 whenever `lcd_para=0`. Our payload
skipped all of it, so EGL opened against the u-boot default surface and VF2 was
cropped.

Payload change (in `tools/acm/usb-boot/init`, installed as `sbin/init`):
`lcd_mode()` runs the stock sequence before the frontend:

```
echo 0 > /sys/class/disp/disp/attr/lcd_para
echo 1 > /sys/class/lcd/reload_lcd_panel_func
echo 0 > /sys/class/disp/disp/attr/lcd
echo 1 > /sys/class/disp/disp/attr/lcd
/stock/lib/ld-linux-armhf.so.3 --library-path /stock/lib:/stock/usr/lib \
    /stock/usr/bin/disptrans-cli -mfb -w480 -h800
/stock/lib/ld-linux-armhf.so.3 --library-path /stock/lib:/stock/usr/lib \
    /stock/usr/bin/disptrans-cli -mscale -w480 -h800
```

The CLI and its libraries are not redistributed; they come from the read-only
`/stock` mount. The ACM-CFW kernel has `CONFIG_FB_SUNXI=y` and
`CONFIG_LCD_SUNXI=y`, so the sysfs nodes exist without loading modules.

Second NAND boot (payload `cfba630e`, December 7, 2026): the picture was
correct. The pre-switch capture showed fb0 `1280,1440` (mode `1280x720p-0`,
disp framebuffer `[1280,720]` under a 480x800 LCD output); the post-switch
capture showed fb0 `480,1600`, mode `480x800p-59`, and a `SCALER` entry, and
the frontend logged `EGL surface 480x800`. The power switch still did not power
off, which the same capture explained:

- `event0` (`axp22-supplyer`) advertises no keys (`key=0`), so watching it can
  never fire;
- `event1` (`gpio-keys-polled`) has `key=101680 0 18017000 40200000`. sysfs
  prints the key bitmap most-significant word first, so the bits 96-127 word is
  the FIRST one. `KEY_POWER=116` is bit 20 of that word, and
  `0x101680 & 0x100000 != 0`;
- the frontend does open `event1` (the log lists it), but the toggle switch
  delivers a release (`value 0`) when flipped off, and the frontend only stops
  on `value 1`, so it never saw a press.

The watcher counts bitmap words from the right, drops the `axp22-supplyer` name
shortcut, and tries to act on any `EV_KEY`/`KEY_POWER` (116) event regardless
of value. The first version of this watcher still did not fire; the diagnostic
build below replaces its `dd|od` read with a real event logger.

Also added to the same init:

- early capture to `vf2-boot.log` before launch: `/proc/uptime`, fb0
  `virtual_size`/`stride`/`mode`/`modes`/`bits_per_pixel`, the disp attrs,
  input device names and key capabilities, USB devices and interface classes,
  and `dmesg` display/USB lines; a second capture after the LCD switch;
- frontend-log sync to the stick at 5/10/15 s only (the first lines include the
  `EGL surface` line); the remainder is written once when the frontend exits,
  so the stick is not cycled read-write for the whole session;
- uptime on every boot-log marker, to tell a real 115 s init delay from a clock
  artifact.

Offline verification: `sh -n` and `shellcheck -s sh -S error` pass; every build
check passes; the stock `disptrans-cli` resolves all six libraries under the
stock loader, and `-mfb`/`-mscale` parse and reach the framebuffer/disp calls.
New payload SHA256
`1e2c68f953b09bff62440a068908ce7b880bb874d2a1a9e97902e5e4448d6e6a`
(2,551,808 bytes). The stick still carries `8b245fe9...` until the supervisor
copies the new `boot/batocera`.

## Power-switch diagnosis (December 7, 2026)

The early-exit boot with payload `1e2c68f9` confirmed the early exit (see
below), but the power switch still did not power off. The stick log had no
`power:` line, no `power.note` and no `frontend exited`, so the watcher never
fired. Its `dd | od -An -tu2` read was an untested assumption (and the switch
value was never observed).

Stock firmware behavior, read from the untouched `nandd.img` backup:

- `/etc/init.d/first-startup` runs `button-detection -t 6`; on return 2 it runs
  `/usr/bin/astro-shutdown`.
- `/usr/local/conf/button-detection.ini` names the device and event:

  ```
  [gpio-keys]
  dev=/dev/input/by-path/platform-gpio-keys-polled.0-event
  stage1=0x1-0x74-0x0     # EV_KEY, KEY_POWER (116), value 0
  ret=2
  ```

- `/usr/bin/astro-shutdown` displays `shutting_down.png` through
  `/usr/bin/show-error-msg`, which calls `poweroff`.

So the toggle sends a *release* (`value 0`), while our frontend only stopped on
`value 1`. The stock menu also reads the same by-path device directly
(`astromenu` has `KeyManager::UpdatePowerOffOnly` and `/sbin/poweroff`).

Diagnostic payload (stick-only; no NAND or FEL change):

- `tools/acm/usb-boot/evlog.c` is compiled statically for ARMv7 by
  `build-usb-boot.sh` and installed as `/opt/vf2/evlog`. It opens every
  `/dev/input/event*` read-only without `EVIOCGRAB`, so the frontend still
  receives every event, and prints one flushed line per event:
  `[uptime] node "name" type=N code=N value=N`. It rescans once a second so a
  late device is picked up.
- `sbin/init` starts evlog at boot, writes every device's name and key bitmap
  to `vf2-boot.log`, and appends the evlog tail immediately when the first
  `type=1 code=116` line appears (short rw remount + sync), before signalling
  the frontend.
- It also copies new evlog lines to the stick every 10 s for the first two
  minutes, so the test is self-contained even without a switch press.
- The watcher acts on **any** value, ignoring events that predate its start
  (they are still copied), then does `SIGTERM`, waits 2 s, `SIGKILL` if needed,
  and the main init syncs and runs `poweroff -f`.
- Concurrent boot-log writers are serialised with a directory lock under
  `/run`, because the power watcher and the 10 s copier can overlap; `/run` is
  fresh tmpfs on every boot, so a lock cannot linger across a power cut.

Built payload: `boot/batocera` sha256
`f434ee5c3eb0e5a39630e477e4ff0d3cd79845b7b8311d25342de70777b2d219`
(2,842,624 bytes, xz, 128 KiB blocks). `sbin/init` inside it is
`88d4a308ccab97faeb11b1dcae110c3f7e2393a551c40db5f49cb86490f99f25`;
`opt/vf2/evlog` is
`a54adab2b5a15d3f516f8d22803a6872e412cfb1ef8ac4a1d9e4f7288b135723`.
The previous payload (`1e2c68f9...`) is kept at
`Downloads/astro-city-mini-tools/usb-boot-prev/batocera-1e2c68f9` until the
new one is verified on the console; rebuilding commit `1249027` reproduced its
hash exactly.

## Early-exit nandc init (installed and confirmed)

`tools/acm/acm-init-30-early.sh` is a variant of the installed 30-attempt
init. It still polls `/dev/sda1` once a second for up to 30 s, but once
`/proc/uptime` reaches `USB_FALLBACK_UPTIME` (5 s) it boots `/dev/nandd`
immediately if no interface with `bInterfaceClass 08` (mass storage) exists.
The rule comes from this boot's timeline: the internal hub appears at 2.28 s,
the stick's class-08 interface at 2.54 s, `usb-storage` binds at 5.13 s and
`sda1` is ready at 6.14 s; no other USB devices exist. A stick therefore shows
its class-08 interface well before 5 s, while a missing stick cannot be
mistaken for a slow one; when the interface is present the loop keeps waiting
for `sda1` up to 30 attempts.

The `sleep 1`, the 30-attempt fallback and the rest of the file are
byte-for-byte the installed init; the `if [[ $i -eq 30 ]];` marker is kept, so
`build-acm-nandc.py` still accepts it.

Built offline into `Downloads/astro-city-mini-tools/usb-boot/nandc-early/`:

- `nandc.img` sha256
  `d92b3d46baf9fd6789d324ef07cceef748b73c06e98738a7f5c05733b9a29846`
  (base installed nandc `5cab8e02...`; `UIMAGE` unchanged; new init
  `18fbe274...`).
- `install_nandc_uRamdisk` sha256
  `d9ecd07a3e2c5ecb85ab621b5315fd89adc46d457b96ec93a807b310eef111dd`
  (writes only nandc; no `data/nandb.img`).

Installed on December 6, 2026 at 21:51 PST by the approved six-command FEL
sequence (all exit 0; no FEL command after step 6). The supervisor verified
`install.log` contains `NAND partition B (env) left unchanged` and
`Updating NAND partition C (boot)`.

On-device result (December 7, 2026): with the stick removed, the factory menu
comes up after a short `LOADING` instead of the previous ~30 s; with the stick
inserted, VF2 boots normally. The early exit is confirmed. The same boot's
power switch still did not power off; see the diagnostic payload above.

## Boot-status screen (rotation/countdown fix built, not installed)

The nandc init can draw a small status screen while it waits for the USB disk,
so the ~5 s fallback no longer looks like a dark panel. It is optional: if the
tool, the framebuffer or the LCD routing writes fail, the boot follows exactly
the same path as before.

The title is `VF2 USB BOOT`; no product name is drawn. The first installed
build was rotated 90 degrees and read `ASTER CITY MINI`. This build draws in
800x480 panel space, maps every pixel into the 480x800 framebuffer the same
way VF2's `--rotate 270` does, and drops the name. The mapping was checked
against a raw `/dev/fb0` capture: rotating that buffer 90 degrees
counter-clockwise is the upright panel image.

`/bootstatus` reads the two-word state file `/bootstatus.state`:

| Phase | Shown |
| --- | --- |
| `wait` | `USB STICK: NOT FOUND`, `STARTING STOCK SYSTEM IN`, countdown in 0.1 s steps and bar |
| `disk` | `USB STICK: FOUND`, `WAITING FOR THE USB DISK`, countdown in 0.1 s steps and bar |
| `usb` | `USB STICK: FOUND`, `STARTING VF2 MENU FROM USB` |
| `stock` | `USB STICK: NOT FOUND`, `STARTING STOCK SYSTEM` |
| `stock-disk` | `USB STICK: FOUND`, `STARTING STOCK SYSTEM`, `USB DISK WAS NOT READY` |

`status_start` first runs before the init's own devtmpfs mount and again after
it. This kernel already has devtmpfs mounted at `/dev` when init runs, so the
first call starts the daemon before the redundant mount (about 10 ms); on a
kernel without that, the first call is a no-op and the second starts it. It
performs the stock `change_output.sh` LCD routing writes (`lcd_para=0`,
reload, `lcd` 0->1) and starts the daemon with `wait 5`. The polling loop only
rewrites the state file when the phase changes; the daemon computes the
remaining tenths from `/proc/uptime` and logs `bootstatus: first draw at N.N s`
to `/dev/kmsg` after its first frame. `status_stop` kills the daemon
immediately before every `switch_root` (both the stock and the USB path) and on
the `do_root` failure path. A 45 s internal backstop also exits the daemon if
it is ever orphaned.

The ARM binary is freestanding (raw syscalls, `-nostdlib`) so it fits the
40 KiB of free space in the 8 MiB nandc FAT image: 5,884 bytes (gzip 3,603).
It sets `/dev/fb0` to 480x800, 32 bpp with the same `FBIOPUT_VSCREENINFO`
geometry as `fbset -g 480 800 480 1600 32`, clears the visible page and draws
an 8x8 public-domain font (`acm-bootstatus-font.h`). The font table is
byte-identical to `dhepper/font8x8` `font8x8_basic`. No Sega artwork is used.

### Build

```
arm-linux-gnueabihf-gcc -Os -marm -ffreestanding -fno-builtin \
    -fno-stack-protector -nostdlib -static -Wl,--gc-sections -s \
    -mcpu=cortex-a7 acm-bootstatus.c -lgcc -o bootstatus
```

```
python tools/acm/build-acm-nandc.py \
  --nandc <tools>/usb-boot/nandc-early/nandc.img \
  --init tools/acm/acm-init-30-early.sh \
  --bootstatus <build>/bootstatus \
  --out <tools>/usb-boot/nandc-bootstatus

python tools/acm/build-acm-nandc-installer.py \
  --install-uramdisk <tools>/package/acm-install_20221203/data/install_uRamdisk \
  --nandc <tools>/usb-boot/nandc-bootstatus/nandc.img \
  --init tools/acm/acm-install-nandc-init.sh \
  --out <tools>/usb-boot/nandc-bootstatus
```

Artifacts (in `<tools>/usb-boot/nandc-bootstatus/`, outside git):

| Artifact | Size | SHA256 |
| --- | --- | --- |
| `nandc.img` | 8,388,608 | `0ab1d2cbdd6c9bfb31308955f4971cde9bec1f7f333d7aca613f1c813c4bfa87` |
| `install_nandc_uRamdisk` | 6,474,937 | `8a21aee9b195a553d4a3144b6566415e6ce4cb17ea4205b80f4aa565cbd14d18` |
| `/bootstatus` | 5,884 | `f776f82bc56eb358d9bc530b37143bab2b5751e949b3fd188143319e72670e2e` |
| `/init` | 7,260 | `725c92be7d302b420c2e3d99e9a87f5c65ba0171d535db60d6dcc57c17c34f91` |
| `/init` in the installed early nandc | 4,634 | `18fbe274e1a4412477b6d8200678219fc9c18de689a4fd0e83f766b109bd2774` |

`UIMAGE` stays `13286c3651b26ea2baad885ad7e6f56d748f117e8bb4aeee35556256c3f3dc60`;
`URAMDISK` grows from 516,099 to 520,625 bytes
(`a1ddd5b79e83b7f50c54faa13198dc540092f9c1c0feef9819f260f5c21ff161`).

### Install (user approval required)

Do not run this until the user approves the nandc write. Start the console's
continuous FEL handshake loop first and do not start a second handshake. Run
from the installer package so `data\fes1.bin` resolves; stop at the first
failure:

```
cd <tools>\package\acm-install_20221203
data\sunxi-fel.exe -v -p write 0x2000 data\fes1.bin
data\sunxi-fel.exe -v -p exe 0x2000
data\sunxi-fel.exe -v -p write 0x43800000 data\uImage
data\sunxi-fel.exe -v -p write 0x48000000 <tools>\usb-boot\nandc-bootstatus\install_nandc_uRamdisk
data\sunxi-fel.exe -v -p write 0x47000000 <tools>\vf2-recomp\build\acm\u-boot-acm-lcd.bin
data\sunxi-fel.exe -v -p exe 0x47000000
```

This installer writes only `/dev/nandc`; it contains no `data/nandb.img`.
Success is `install.log` containing `NAND partition B (env) left unchanged`
and `Updating NAND partition C (boot)`.

### Rollback

- To the currently installed early-exit nandc (5 s fallback, no status screen):
  run the same six commands with
  `<tools>\usb-boot\nandc-early\install_nandc_uRamdisk`
  (SHA256 `d9ecd07a3e2c5ecb85ab621b5315fd89adc46d457b96ec93a807b310eef111dd`).
- To the stock boot environment: restore `nandb` and `nandc` from
  `backups/20261116-164406` with the package `acm-restore.bat`/`.sh`.

### Timing

The countdown still uses the same absolute `/proc/uptime` deadline (`wait 5`,
or `loop_start + 30` for `disk`) and the 0.1 s polling loop, so it adds no boot
time. It now displays the remaining tenths (`1.9`, `1.8`, ...) instead of a
whole second and redraws about ten times per second.

First draw: the first installed build drew at about 3.0 s uptime, so the
integer countdown opened at 2 of the 5 s deadline. The init now calls
`status_start` before its own devtmpfs mount as well as after it; this kernel
already has devtmpfs at `/dev`, and a second devtmpfs mount measured about
10 ms, so the first draw moves earlier by only that mount. The first draw is
therefore still kernel-bound at about 3.0 s; the screen opens at about 2.0 s
and counts down in 0.1 s steps. The exact value is logged to dmesg as
`bootstatus: first draw at N.N s`.

Before the screen, the USB loop polled once a second and, on the first poll
where `uptime_seconds >= 5` with no class-08 interface, ran `boot_internal`
(`sleep 3`, then `switch_root`). After, the deadline and the `sleep 3` are the
same. The daemon is started once before the loop; the loop adds only

- a `status_set` function call and string compare per iteration, plus one small
  state-file write when the phase changes; and
- the class-08 scan every iteration instead of only after 5 s, but the scan now
  uses the shell `read` builtin instead of `cat`. With the payload busybox
  under qemu-arm, 1,000 scans over 10 `bInterfaceClass` files take 0.33 s with
  `read` and 4.21 s with `cat`, so the new per-second scan is cheaper than the
  old scan it replaces.

The stock fallback therefore stays at 5.0 s and `switch_root` at about 8.0 s,
to the 0.1 s resolution. The display work is in the background and adds nothing
to the loop.

### Verification

- Host render of every screen (wait 4.9/1.2, disk 29.0, usb, stock,
  stock-disk) from the same drawing code, in 800x480 panel orientation.
- Font table byte-compared with `dhepper/font8x8` `font8x8_basic`: all 1,024
  glyph bytes are identical.
- `sh -n` with the host `sh` and the nandc busybox; `shellcheck -s sh
  -S error` clean.
- Function test: no start and no state without `/dev/fb0`; start writes
  `wait 5`; a second start keeps the same PID; `status_set` rewrites only when
  the phase changes; `status_stop` kills the daemon and a second stop is a
  no-op. The `read`-based class-08 scan is unchanged from the previously
  verified build.
- CPIO read-back: 77 entries, `init` and `bootstatus` match the sources, every
  other entry is unchanged, `UIMAGE` is byte-identical, `fsck.vfat -n` is
  clean with 73,728 bytes free.
- Installer read-back: uImage header/data CRCs pass, the embedded `nandc.img`
  and `init` match, and `data/nandb.img` is absent.

Not run on the device. The first installed build is still what is on the
nandc; this build awaits user approval. After install, `dmesg` reports the
first-draw uptime and the panel shows the text upright.

## Risks and fallbacks

- **Display path.** Fixed as described above by switching the panel to LCD
  480x800 before the frontend starts. If the screen is still wrong, the new
  boot log records the pre/post framebuffer size, the disp attributes and the
  `EGL surface` line, which will show whether the switch or the frontend is at
  fault.
- **Squashfs mounting.** The image must be xz: this kernel has
  `CONFIG_SQUASHFS_XZ=y` and no zlib compressor. The first image was gzip and
  could never have mounted; it is rebuilt as xz. The ACM-CFW init also mounts
  `boot/batocera` without `-o loop`, relying on its initramfs busybox to
  auto-loop a regular file. The diagnostic run mounted it with `rc=0`, so the
  flow is confirmed. A mount failure would drop to the ACM-CFW initramfs shell
  rather than the factory menu; removing the stick still restores factory boot.
- **30 s fallback delay.** The installed early-exit nandc cuts this to 5 s:
  once `/proc/uptime` passes `USB_FALLBACK_UPTIME` with no mass-storage
  interface it boots `/dev/nandd`. Confirmed on the console (short `LOADING`
  without the stick).
- **Mali module load.** Vermagic matches and modversions are off, but the
  ACM-CFW kernel must still export the 148 symbols `mali.ko` imports. If
  `insmod` fails, EGL cannot start.
- **Overlayfs.** Handled: if the kernel lacks overlayfs, the squashfs is
  mounted read-only and our init put `/tmp` and `/run` on tmpfs. The diagnostic
  run mounted overlayfs with `rc=0`.
- **FAT32 in the kernel.** Confirmed: vfat, FAT, SCSI, USB storage, and the
  sunxi host controllers are built in. `/dev/sda1` appeared on attempt 6 at
  7.6 s, so the stock 5 x 1 s window was the entire fault. The persistent fix
  extends it to 30 attempts.
- **Audio card number.** `asound.conf` assumes card 1, matching the stock
  firmware. If the ACM-CFW kernel enumerates the codec differently, audio is
  silent; check `/proc/asound/cards`.
- **USB enumeration.** The stick must be a single partition so it appears as
  `/dev/sda1`.
- **Clock.** The init raises all cores to the archived 1.344 GHz performance
  cap, not stock 1.2 GHz. Stock-clock qualification is still open.
- **FAT writes.** The init remounts `/boot` read-write for the early capture,
  the 5/10/15 s frontend-log bursts, the display markers and the final write on
  exit. The diagnostic build also writes evlog every 10 s for two minutes and
  immediately on a power event. A power cut during one of those small writes
  could dirty the FAT; each burst is followed by `sync` and a remount
  read-only.

## Recovery

- With the stick removed, the ACM-CFW initramfs retries `/dev/sda1` 30 times
  and then switch-roots to `/dev/nandd`, the untouched factory menu.
- To return to the stock boot environment, restore `nandb` and `nandc` from
  `backups/20261116-164406` with the package's `acm-restore.bat`/`.sh`.
- The stock rootfs `nandd` is never written by this work.

## Open items

- The RAM-only 30 s test passed on December 6, 2026; logs are in
  `tools/acm/diag-run/`.
- The persistent 30-attempt nandc and its nandc-only installer are built and
  verified offline. The approved installer FEL sequence ran December 6, 2026,
  all six commands exit 0; the supervisor confirmed the console then booted
  VF2 from NAND with the stick.
- The first NAND boot showed the cropped display; the rebuilt payload
  `cfba630e...` fixed it (second boot: `EGL surface 480x800`, fb0
  `480,1600`, mode `480x800p-59`). Display is confirmed.
- The early-exit nandc was installed on December 6, 2026 at 21:51 PST; all six
  FEL commands exited 0 and no FEL command followed step 6. `install.log` shows
  `NAND partition B (env) left unchanged` and `Updating NAND partition C
  (boot)`. On December 7, 2026 the supervisor confirmed the factory menu boots
  with no stick after a short `LOADING`, and VF2 still boots with the stick.
  Early exit is confirmed.
- The first boot-status nandc (`c2e145c5...`, installer `a0230b0e...`) was
  installed on December 8, 2026 with all six FEL commands at rc=0; it works
  with and without the stick. The user reported sideways text, `ASTER CITY
  MINI`, and a countdown that opened at 2 s.
- The rotation/countdown fix (`0ab1d2cb...`, installer `8a21aee9...`) is built
  and verified offline, not installed. The user must approve the nandc write;
  see "Boot-status screen (rotation/countdown fix built, not installed)".
- Power switch: the December 7 boot with `1e2c68f9...` still did not power off
  because the `dd|od` watcher never fired. The stock firmware shows the switch
  sends `EV_KEY/KEY_POWER` with `value 0`. Diagnostic payload `f434ee5c...`
  adds the static `evlog`, logs every device and event to the stick, and acts
  on any value. The supervisor needs to copy `boot/batocera` to the stick; the
  expected evidence is a `power: ... advertises KEY_POWER` line, evlog lines,
  and `frontend exited status ...` after the switch is flipped off.
- The ~115 s init wall-clock was a clock artifact: `/proc/uptime` shows init at
  ~7.6 s on both NAND boots, and the factory path is now ~5 s without a stick.
- The release payload should drop `evlog` and the 10 s copy loop; decide
  whether to keep `evlog` (about 600 KiB static) as the power reader or use a
  smaller direct `read(2)` reader. The diagnostic build is not the release
  build.
- Qualify stock clocks separately before treating the 1.344 GHz cap as the
  release setting.
- Decide whether to keep the `--capture` frame for release builds; it is here
  to diagnose the first boot.
