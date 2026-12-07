# VF2 standalone USB boot

Updated December 6, 2026. The first hardware USB boot attempt reached the
factory menu instead of the payload; the cause is diagnosed below and a
RAM-only 30-second USB-wait test is built but not yet run. This record covers
the first experiment in [USB-RELEASE-HANDOFF.md](USB-RELEASE-HANDOFF.md).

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
  --src /tmp/usb-src --out /work/usb-boot \
  --kernel-config /work/usb-boot/diag/acm_config.txt
```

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
  sha256 8b245fe9df84516e1cfa4d8c487c721205f38f9f1beec1b571d39fc3b874e1c2
  size 2,551,808
  compressor xz, 128 KiB blocks
Downloads/astro-city-mini-tools/usb-boot/vf2-usb-boot.img
  size 67,108,864
  MBR, one 0x0c FAT32 partition at LBA 2048 (63 MiB), so it appears as /dev/sda1
  sha256 is recorded in usb-boot/manifest.sha256 for each build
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
gzip squashfs was invalid for this kernel and has been rebuilt as xz; the RAM
test below is the next step and has not been run.

1. **Install ACM-CFW once: done December 6, 2026.** Verified from
   `install.log` and the fresh `backup/`. It wrote only `nandb` (env) and
   `nandc` (boot); `nandd` (stock rootfs) is untouched. See
   [Executed run](#executed-run-december-6-2026) and
   [Post-install result](#post-install-result-december-6-2026).
2. **Stick staged: replace the squashfs.** Windows disk 1, Lexar JD FireFly,
   serial `AA04013000000513`, MBR, one 0x0c FAT32 partition at 1 MiB, drive
   `D:`, label `ASUS_BIOS`. The stick holds `roms/vf2.zip` (SHA256
   `5bb6dc6400be14a3ad575bd2e9b8fcdd60b26ae490f133ba009269c25536444b`),
   `roms/PUT-VF2-ZIP-HERE.txt`, `README.txt`, the install `backup/` folder, and
   the user's BIOS `.CAP`. Replace only `D:\boot\batocera` with the xz build
   (SHA256 `8b245fe9df84516e1cfa4d8c487c721205f38f9f1beec1b571d39fc3b874e1c2`);
   the old gzip image
   `63133ea783352bc108b244974888ccd0c6ea93b262ad508b635cfee2a04a6207` cannot
   mount. Do not touch `backup/`.
3. **Run the 30 s RAM test first.** FEL-boot `acm_uimage.bin` +
   `acm-diag-uramdisk` + the LCD-patched u-boot as listed in
   [RAM-only 30 s USB-wait test](#ram-only-30-s-usb-wait-test). This writes no
   NAND. It either boots VF2 or logs the failing step to `acm-diag.log`.
4. **Run the normal path.** Insert the stick and power on. Expect the ACM-CFW
   loader, then the xz squashfs, then VF2. Reach character select, play a
   match, and check: 270° orientation, both action rows (Guard/Punch/Kick),
   audio from the built-in speaker, and the volume chord.
5. **Factory check.** Power off, remove the stick, power on, and confirm the
   factory menu.
6. **If it fails.** Record what is on screen, then copy `acm-diag.log` and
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

### Why it fell back, ranked

1. **Five-second window too short (strongest).** The installer kernel's init
   waits 30 x 1 s (after a 3 s settle) and mounted this same Lexar stick. The
   ACM-CFW init gives the kernel only 5 x 1 s. The observed ~8 s of LOADING
   before the factory menu fits a late USB enumeration followed by the
   `switch_root` fallback.
2. **Enumeration behind the 2P port/hub is slow enough to miss the window.**
   This is the same failure as 1, not an independent cause.
3. **The stick did not enumerate as `/dev/sda1`.** It could appear as `sdb`, or
   the partition scan could lag. The 30 s test logs `/proc/partitions` and
   `/dev/sd*` to the stick, so this is the first thing the test separates.
4. **Media state or mount flags.** The installer mounted the stick read-write
   and rebooted; a dirty FAT or a failed ro mount is possible but low
   probability. The 30 s test logs the mount attempt and the later step status.
5. **vfat, codepage, 1 MiB offset, type 0x0c, label, or a required file.**
   Ruled out: the kernel has `CONFIG_VFAT_FS=y`, `CONFIG_FAT_FS=y`, and the 437
   and ISO8859-1 codepages; type 0x0c at LBA 2048 is standard; the init checks
   no label; `boot/batocera` exists; and the installer mounted the same stick.
6. **USB host/power in the ACM-CFW kernel.** Low: both kernels have
   `CONFIG_USB_SUNXI_HCD0`, EHCI0, OHCI0, `CONFIG_USB_STORAGE`, SCSI, and
   `CONFIG_BLK_DEV_SD` built in.
7. **Squashfs compressor (latent, fixed separately).** The ACM-CFW kernel has
   `CONFIG_SQUASHFS_XZ=y` and `# CONFIG_SQUASHFS_ZLIB is not set`, so the first
   image (gzip) could never have mounted. That would have produced the
   `oooutch !` shell, not the factory menu, so it is a second bug rather than
   the observed fallback. The payload is rebuilt with xz.

The factory menu alone cannot distinguish a stock boot from an ACM-CFW
fallback. The install log proves nandb/nandc were written, and the RAM test
below is designed to make the running init identify itself.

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

Built, not run. This is the ACM-CFW kernel plus a copy of its URAMDISK whose
`/init` differs only in the USB wait and logging. It writes no NAND partition.
A success boots the xz squashfs and our own init, which writes `vf2-boot.log`.
A failure still falls back to `/dev/nandd`.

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

Prerequisite: the stick must carry the rebuilt xz `boot/batocera`
(`8b245fe9df84516e1cfa4d8c487c721205f38f9f1beec1b571d39fc3b874e1c2`), not the
old gzip image. The ROM and the install `backup/` folder stay untouched.

Interpretation after the run:

- **VF2 appears** and the stick has `acm-diag.log` plus `vf2-boot.log`: the
  only problem was the 5 s USB window.
- **Factory menu, `acm-diag.log` present:** the USB mount succeeded and the log
  names the failing later step and its exit status.
- **Factory menu, no new log:** the stick still did not mount within 30 s. The
  next step is a kernel-side USB trace (serial or an init that records
  `/proc/partitions` in RAM and exposes it after fallback), not another NAND
  write.

## Risks and fallbacks

- **Display path.** We do not run stock `/usr/bin/disptrans`. The RAM dev path
  also skipped it and worked with `--rotate 270`, but that path used a custom
  u-boot that set up the LCD. If the screen stays black while the frontend
  runs, the next step is to run `/stock/usr/bin/disptrans` or reproduce its
  LCD-enable ioctls.
- **Squashfs mounting.** The image must be xz: this kernel has
  `CONFIG_SQUASHFS_XZ=y` and no zlib compressor. The first image was gzip and
  could never have mounted; it is rebuilt as xz. The ACM-CFW init also mounts
  `boot/batocera` without `-o loop`, relying on its initramfs busybox to
  auto-loop a regular file. That is the Batocera flow, but it is untested here.
  A mount failure drops to the ACM-CFW initramfs shell rather than the factory
  menu; removing the stick still restores factory boot.
- **Mali module load.** Vermagic matches and modversions are off, but the
  ACM-CFW kernel must still export the 148 symbols `mali.ko` imports. If
  `insmod` fails, EGL cannot start.
- **Overlayfs.** Handled: if the kernel lacks overlayfs, the squashfs is
  mounted read-only and our init put `/tmp` and `/run` on tmpfs.
- **FAT32 in the kernel.** Confirmed: vfat, FAT, SCSI, USB storage, and the
  sunxi host controllers are built in. The 5 x 1 s detection window is the
  leading suspect for the factory-menu fallback; the RAM-only test extends it
  to 30 s. If `/dev/sda1` still never appears, the stick must be enumerated
  under another name or not at all.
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

- The one-time ACM-CFW install ran and was verified on December 6, 2026; the
  first boot fell back to the factory menu.
- Copy the xz `boot/batocera` to the stick, then run the RAM-only 30 s
  USB-wait test. Record whether VF2 boots and what `acm-diag.log` /
  `vf2-boot.log` contain.
- Only after the USB path works, record screen, controls, audio, volume, and
  factory-boot results here.
- Qualify stock clocks separately before treating the 1.344 GHz cap as the
  release setting.
- Decide whether to keep the `--capture` frame for release builds; it is here
  to diagnose the first boot.
