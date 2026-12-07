# VF2 in the stock Aster City Mini menu (stick overlay)

Status: **implemented, offline-verified; on-device verification pending.**
This is the Phase 1 launcher integration. It changes **only the USB stick**.
No NAND partition, FEL upload, or Mini setting is written, and the installed
`nandc` boot image is used unchanged.

The research that this implements is in
[LAUNCHER-INTEGRATION.md](LAUNCHER-INTEGRATION.md), and the earlier standalone
payload record is in [USB-BOOT.md](USB-BOOT.md).

## What the user gets

With the stick inserted, the console boots the normal ACM-CFW stick path and
then the stock firmware, except that the stock game list has one extra line at
the end:

```
38,50,VF2
```

`VIRTUA FIGHTER 2` is entry **No. 38**. Selecting it runs VF2. Holding Start
and Coin together (the panel's **F1+F2**, the same pair the stock emulator uses
for its in-game menu) for two seconds exits VF2 with status 0 and the stock menu
returns to the list. Every other entry is handed to the untouched stock
`astro` binary.

The stock menu still owns the power switch. Flipping it off during VF2 powers
the console off exactly as it does during a stock game. The frontend does not
read the power key, does not call `poweroff`, and does not touch the mixer,
brightness, framebuffer, or disp sysfs.

Boot without the stick for the untouched factory menu.

## Boot flow

The installed `nandc` URAMDISK mounts the stick read-only, builds its 256 MiB
tmpfs, mounts `boot/batocera` (our squashfs) as the lower layer, and
`switch_root`s to our `/sbin/init`. That init now has two modes:

- **stock** (default): when `vf2/stock/astro`, `vf2/runtime/vf2-acm`, and
  `vf2/runtime/ld-linux-armhf.so.3` exist on the stick and `/dev/nandd` is
  present.
- **standalone** (the old direct-VF2 payload): forced by
  `boot/vf2-standalone`, or used when the stock payload or `/dev/nandd` is
  missing.

Before choosing a mode, the init performs one diagnostic stick write: it
remounts `/boot` read-write, appends a `==== vf2 init start` block with the
chosen mode and `/proc/mounts`, syncs, and remounts read-only. The
`rw/write/sync/ro` return codes are printed to the console. This proves
whether our init ran at all and whether the FAT is reachable at `/boot`.
It does not need `/run`, so it works even if the outer overlay failed.

The stock branch:

1. mounts `/dev/nandd` read-only with `-o ro,noload` (no journal replay, no
   write);
2. stages the dispatcher on the nandc tmpfs, then mounts an overlayfs with
   `lowerdir=/nandd`, `upperdir=/overlay/stockupper` at `/newroot`;
3. resolves `/sbin/init` inside the new root and stops before doing more work
   if there is none. The stock file is an **absolute symlink**
   (`/sbin/init -> /bin/busybox.nosuid`), so a plain `test -f
   /newroot/sbin/init` follows the link in the bridge root and wrongly reports
   it missing; this check cost runs 1-3 (see "Why runs 1-3 fell back");
4. binds the dispatcher over `/usr/astro/astro` (binding avoids copying the
   75 MB stock emulator into the 256 MB tmpfs) and binds the pristine stock
   binary at `/usr/astro/astro.real`;
5. generates `title.dat` from the stock file (without its trailing blank
   line) plus `38,50,VF2`;
6. copies the 20 ID-50 placeholder PNGs into `/usr/astro/images`;
7. copies the glibc-2.36 runtime into `/usr/astro/vf2`;
8. writes `/etc/fstab` from the stock file with `/dev/root` kept but marked
   `noauto` (so `mount -a` cannot stack NAND over the overlay), and creates
   `/fastboot` so `checkroot.sh` skips the root fsck;
9. binds the stick at `/mnt/vf2` for the ROM and logs;
10. creates `/dev/input/by-path/platform-gpio-keys-polled.0-event` if it is
    missing (relative target `../eventN`, because the link lives in
    `/dev/input/by-path`). Both `astromenu`'s `KeyManager` and
    `button-detection -t 6` open exactly that node; when
    `button-detection` cannot open its devices it returns 1, and
    `first-startup` then starts the factory diagnostic UI instead of the game
    menu, which has no power-switch handling at all;
11. installs two stock-side diagnostic hooks into
    `/etc/rcS.d/S94vf2diag` and `/etc/rcS.d/S99vf2diag` (overlay upper only);
12. runs the stock `read-misc status` through the stock glibc loader and logs
    the answer, so the mode `factory-test` will see is known before the
    switch;
13. flushes the accumulated log while `/boot` is still the stick mount, then
    moves `/boot`, `/overlay`, `/nandd`, `/sys`, `/proc`, and `/dev` into the
    new root;
14. flushes again before `/proc` moves (busybox resolves a remount through
    `/etc/mtab`, which is a symlink to `/proc/mounts`) and once more after the
    moves with the device named explicitly, then re-resolves `/sbin/init` and
    execs the static `switchroot` helper with `/newroot /sbin/init`.

The pre-move flush guarantees a record of the overlay setup even if a later
move or the final flush fails.

The helper does `MS_MOVE` of `/newroot` over `/`, falls back to `chroot` if the
kernel refuses the move, and then execs the stock init. busybox `switch_root`
is not used here because it rejects an overlayfs current root.

If any stock-overlay step fails, the init writes a `FATAL:` line (and
`FALLBACK: <reason>` in `/overlay/FALLBACK` inside the tmpfs that moves with
the root), then hands the unit to the stock root. It never starts a shell.

The fallback root is the same read-only, `noload` NAND mount (`/newroot/stock`
or `/nandd`). Because that mount cannot be repaired in place, `checkroot.sh`
would try to fsck it and can drop the boot to `sulogin`, which has no power
key; nandc's own no-stick fallback avoids this by mounting the device
read-write (journal replay), but that writes NAND and phase 1 forbids it.
Instead, when the tmpfs is still available the init builds a second, plain
overlay over the stock root with the same `/fastboot` and `noauto` fstab the
normal root has, so `checkroot.sh` skips the fsck and `/run` and
`/var/volatile` mount normally. If even that overlay cannot be made, it
switches to the plain stock root, which is what the earlier builds did. No
path writes NAND.

## Why runs 1-3 fell back

All three stock-overlay runs reached the end of the overlay setup (`rc=0`
everywhere, `title.dat` 38 lines, art 20 files) and then failed the last check
with `FATAL: stock /sbin/init missing`. The check was
`[ -f /newroot/sbin/init ]`, and nandd's `/sbin/init` is an **absolute**
symlink to `/bin/busybox.nosuid`. `test -f` followed that link in the bridge
root, where `/bin/busybox.nosuid` does not exist, so the test failed even
though the target was fine inside `/newroot`. The fallback root then booted
without the overlay, which is why there was no VF2 entry. The power-switch
behaviour of that root is the subject of the fallback note above; `S94vf2diag`
now records the exact device paths `button-detection.ini` needs, because when
`button-detection` cannot open them it returns 1 and `first-startup` starts
the factory diagnostic UI, which has no power handling at all.

The check now resolves the link with the new root's prefix
(`resolve_in_root`) and logs the target, so a failure here names the real
missing file instead of a false alarm.

## Stick layout

One FAT32 partition:

```
/README.txt
/boot/batocera                     bridge squashfs (our /sbin/init + busybox)
/roms/vf2.zip                      user-supplied ROM (not in git)
/vf2/stock/astro                   dispatcher (installed over the stock astro)
/vf2/stock/images/                 ID 50 placeholder art (20 files)
/vf2/stock/hooks/S94vf2diag        stock-side pre-mode diagnostic
/vf2/stock/hooks/S99vf2diag        stock-side post-startup diagnostic
/vf2/runtime/vf2-acm               frontend
/vf2/runtime/ld-linux-armhf.so.3   glibc 2.36 loader
/vf2/runtime/lib*.so*              glibc runtime (8 libraries)
/vf2/runtime/env.sh                106 archived performance variables
/vf2/runtime/asound.conf           card-1 ALSA default
```

Everything except `/roms/vf2.zip` is produced by
`tools/acm/build-usb-boot.sh`. The ROM stays on the stick; the frontend opens
it read-only and never rewrites it.

## Dispatcher

`tools/acm/usb-boot/stock/astro` replaces `/usr/astro/astro` in the overlay.

- It logs every launch (`rom=`, full argv) to `/run/vf2-launch.log`.
- For the first VF2 launch of each boot it remounts the stick read-write for
  one line in `/mnt/vf2/vf2-boot.log`, syncs, and remounts read-only. The
  `/run` marker is fresh every boot.
- For `-b VF2` it runs the bundled loader with
  `--library-path /usr/astro/vf2:/usr/lib:/lib` (so the console's own
  `libMali`/`libasound` are used), passes the stock argv through, sets
  `VF2_STOCK_HOST=1` (no mixer writes), and execs the frontend with the same
  PID, so the menu's `waitpid` path works.
- For anything else it execs `/usr/astro/astro.real` unchanged.

## Frontend changes

The shipped binary is the known-good `acm-detached-sound2` interactive build
(28 performance commits newer than the old `usb-release` source) with these
changes, also applied to `src/host/acm_main.cpp` in this branch:

1. Hold **F1+F2 for 2 s** to set `stopping`; `main` returns 0. The pair is the
   stock Start+Coin in-game-menu combo, so it is reachable from the cabinet and
   a normal tap cannot quit by accident.
2. The old `KEY_POWER` stop condition is removed. Power belongs to the stock
   menu.
3. When `VF2_STOCK_HOST` is set, the ALSA mixer block is skipped entirely:
   no `amixer`, no lineout/speaker control writes, no routing changes.
4. Stock argv is accepted (`-b/-o/-d/-e/-w/-a/-s/-z/-v`); `-o lcd` maps to
   rotate 270 and `-o hdmi` to 0. The inherited `-d` fd is kept open for the
   Phase 2 pause protocol.
5. `log_fb_mode()` prints the fb0 virtual size, stride, mode, and modes at
   startup. It is read-only.
6. No `fb0`, `/sys/class/disp`, `/sys/class/lcd`, brightness, `poweroff`, or
   `reboot` access anywhere in the frontend.

## Placeholder art

No cabinet or box art is redistributed. `tools/acm/usb-boot/stock/make-art.py`
generates 20 RGBA PNGs with the plain text `Virtua Fighter 2`, at the stock
sizes:

| Files | Size |
| --- | --- |
| `game_details_hi_050_1..3.png` | 414x306 |
| `new_game_050.png` | 362x282 |
| `lang/0..3/game_details_low_050.png` | 558x196 |
| `lang/0..3/game_overview_050.png` | 499x272 |
| `lang/0..3/title_50.png` | 528x44 |
| `lang/0..3/control_panel_050.png` | 647x272 |

The menu formats the title banner with `%02d` (`title_50.png`) and the detail
art with `%03d`; the 2-digit title and control-panel files are part of the
stock per-game set, so they are included. Stock display plate `no_38.png`
already exists and is not replaced. Per-game BGM is optional in the stock set
(only 10 of 37 games have one), so `sounds/gamebgm_050.wav` is not supplied.

Regenerate with:

```
python tools/acm/usb-boot/stock/make-art.py
```

## Build

Run inside the ARM build container. The container path
`/work/vf2-recomp/build/acm/runtime` is the bundled glibc 2.36 runtime; the
frontend is the archived stock-menu build.

```
docker cp tools/acm/build-usb-boot.sh acm-vf2-armv7:/tmp/build-usb-boot.sh
docker cp tools/acm/usb-boot/. acm-vf2-armv7:/tmp/usb-src/
docker cp tools/acm/usb-boot.env acm-vf2-armv7:/tmp/usb-src/env.sh
docker cp tools/acm/asound.conf acm-vf2-armv7:/tmp/usb-src/asound.conf
docker cp <archive>/vf2-acm-stock-menu acm-vf2-armv7:/tmp/vf2-stock

docker exec acm-vf2-armv7 sh /tmp/build-usb-boot.sh \
  --binary /tmp/vf2-stock \
  --busybox /tmp/root/bin/busybox.nosuid \
  --runtime /work/vf2-recomp/build/acm/runtime \
  --stocklibs /work/vf2-recomp/build/acm/stock \
  --src /tmp/usb-src \
  --out /work/usb-boot-stock \
  --kernel-config /work/usb-boot/diag/acm_config.txt
```

The build refuses a kernel config without squashfs-xz, devtmpfs, tmpfs, ext4,
vfat, loop, overlayfs, the FAT codepages, modules without modversions, the
sunxi NAND block driver, framebuffer, evdev, or the sunxi audio codec. It also
checks the 20 art files for exact size and RGBA, checks the init, dispatcher,
and both stock hooks with `sh -n` (and `shellcheck` when installed), resolves
every frontend library, and round-trips the FAT image.

Final offline build (December 7, 2026):

| Artifact | Size | SHA256 |
| --- | --- | --- |
| `boot/batocera` | 3,063,808 | `12a8b6a62cdc48512aeca6a8298d8ed07bb370ae84b3bbba1e2ddcb71acd6253` |
| `vf2-usb-boot.img` | 67,108,864 | `75b2247f453ee4890e3cecbad492c27efa0dbee096b81bfe2ec258f06138d357` |
| `vf2/runtime/vf2-acm` | 5,504,116 | `97cdff23367f72301ee18ec5d6c106fed1879d60a397d62854c156098f7973f8` |
| `vf2/stock/astro` (dispatcher) | 2,488 | `4b1cc018e69c0ab31addaabddbdab6d23d1a0883cdfd95c93cc26b4d2c9f3e05` |
| `sbin/init` inside the squashfs | 37,616 | `7704021d7d22158cb56f7756b656f5bdd50587286995d500dfdc75af27babe26` |
| `vf2/stock/hooks/S94vf2diag` | 3,365 | `14947d5628dfef2a3b6b09e04cd9d77b00dec4b21dd9d3807aa276136e98f745` |
| `vf2/stock/hooks/S99vf2diag` | 2,207 | `302a1835a244507cf6251dc052647c573a474a01bdb5036b4df96eb35baf6d14` |

`mkfs.vfat --invariant` plus `mcopy -m` make both the squashfs and the FAT
image byte-reproducible; two consecutive builds produced the same two hashes.
The squashfs contains only `/bin/busybox` and the `/bin/sh` symlink, so the
init invokes every external command through `$BB`. The build now extracts the
`$BB <applet>` names from the init and fails if the payload busybox does not
provide one. The artifacts are archived outside git at:

```
C:/Users/rkuo/orca/archives/vf2-recomp/usb-stock-menu-20261207/
```

### Frontend rebuild recipe

The shipped frontend was relinked from the
`acm-detached-sound2-20261126` PGO object set with
`/tmp/vf2-interactive-current/build-stock.sh`. It compiles
`acm_main-stock.cpp` (that tree plus the stock-mode patch), swaps in the one
object, relinks over the existing objects, and strips. Inputs and outputs are
archived outside git:

```
C:/Users/rkuo/orca/archives/vf2-recomp/acm-detached-sound2-20261126/
  vf2-acm-stock-menu        5504116 bytes
    sha256 97cdff23367f72301ee18ec5d6c106fed1879d60a397d62854c156098f7973f8
  acm_main-stock-menu.cpp   103534 bytes
```

## Expected `vf2-boot.log`

First, before any overlay work, one marker block:

```
==== vf2 init start uptime=7.6 ====
mode=stock
--- /proc/mounts ---
...
```

The console prints the matching
`vf2: first stick marker mode=stock rw_rc=0 write_rc=0 sync_rc=0 ro_rc=0`.
If this block is absent from the stick but the console shows the marker line,
the FAT was not writable at `/boot`. If the console does not show the marker
line either, our `/sbin/init` never ran.

Then each overlay attempt appends a section like this (values are
illustrative). The section is written once before the mount moves and once
after them, so the first copy is the one to read if the boot later fails:

```
==== vf2 stock overlay boot uptime=8.2 ====
[8.2] mode=stock boot_mnt=/boot
[8.2] mkdir /nandd /newroot /overlay/stockupper rc=0
[8.2] mount /dev/nandd ro,noload attempt 1 rc=0
[8.2] stage dispatcher on tmpfs rc=0
[8.2] mount overlayfs lower=/nandd upper=/overlay/stockupper rc=0
[8.2] mkdir new-root mountpoints rc=0
[8.2] resolve stock /sbin/init rc=0 target=/newroot/bin/busybox.nosuid
[8.2] bind dispatcher at /usr/astro/astro rc=0
[8.2] generate title.dat rc=0
[8.2] verify title.dat tail rc=0
[8.2] verify title.dat blank lines rc=0 lines=38
[8.2] install ID 50 art rc=0 files=20
[8.2] generate fstab with /dev/root,noauto rc=0
[8.2] verify fstab /dev/root noauto rc=0
[8.2] create /fastboot to skip root fsck rc=0
[8.2] create astro.real rc=0
[8.2] bind stock astro at astro.real rc=0
[8.2] install runtime /usr/astro/vf2 rc=0
[8.2] bind stick at /mnt/vf2 rc=0
[8.2] create gpio-keys by-path link -> ../event1 rc=0
[8.2] gpio-keys by-path link resolves
[8.2] read-misc status pre-switch rc=0 out=status:  user
[8.2] pre-switch nand nodes: /dev/nanda /dev/nandb ...
[8.2] install stock diag hook S94vf2diag rc=0
[8.2] install stock diag hook S99vf2diag rc=0
[8.2] flush before mount moves
[8.2] flush boot log to /boot
[8.2] move /boot -> /newroot/boot rc=0
[8.2] move /overlay -> /newroot/overlay rc=0
[8.2] move /nandd -> /newroot/stock rc=0
[8.2] flush boot log to /newroot/boot
[8.2] move /sys -> /newroot/sys rc=0
[8.2] move /proc -> /newroot/proc rc=0
[8.2] move /dev -> /newroot/dev rc=0
[8.2] flush boot log to /newroot/boot
[8.2] re-resolve stock /sbin/init rc=0 target=/newroot/bin/busybox.nosuid
--- mounts at flush ---
...
--- early capture ---
uptime=...
cmdline=...
--- mounts ---
...
--- fb0 ---
/sys/class/graphics/fb0/virtual_size: ...
...
```

After the first VF2 launch the same file gets one line:

```
[123.4] first VF2 launch argv=-b VF2 -o lcd -d 7 -e ... -w ...
```

`/run/vf2-launch.log` (tmpfs) has every launch line. The frontend's own log
(`fb0: ...`, `stock: menu command fd N left open`, frame report) goes to the
stock menu's log at `/tmp/.game.log`, which is `/var/volatile/.game.log` on
this root.

## Stock-side diagnostics

The overlay installs two extra rcS hooks into the overlay upper only; the NAND
root is untouched. The sources are in `tools/acm/usb-boot/stock/hooks/` and
are copied from the stick at boot.

`S94vf2diag` runs after `S04udev` and before `S99first-startup`, so it records
exactly the state the stock mode decision sees:

- `/proc/cmdline`
- `read-misc status`
- `/dev/nand*` and `/dev/disk/by-label`
- every input event node and its name, plus `/dev/input/by-path`
- the gpio-keys poll value
- `title.dat`, `/usr/astro/astro`, `astro.real`, `/usr/astro/vf2`
- `/proc/mounts`

It also creates `/dev/input/by-path/platform-gpio-keys-polled.0-event` from
the `gpio-keys-polled` event node if udev has not. `astromenu`'s `KeyManager`
opens exactly that node (and falls back to `/dev/input/event4`/`event5`, which
do not exist) for the power switch.

`S99vf2diag` runs after `S99first-startup`, waits 8 s for `astromenu`, and
records `ps`, `/tmp/.game.log`, the heartbeat markers, the poll and by-path
state again, `read-misc status`, `title.dat`, and the `astromenu` file
descriptors. It then appends the whole diagnostic to `/boot/vf2-boot.log` with
the same remount/sync/read-only discipline as the bridge init.

The reason this matters: the stock mode decision is

```sh
mode=`read-misc status | grep -oE 'pcba|assy|user' || echo pcba`
```

`read-misc` parses `partitions=` from `/proc/cmdline`, opens `/dev/nandf`, and
prints `status:  <mode>`. If it cannot open the device it prints
`Can't open /dev/nandf` and `get misc failed`, the `grep` finds nothing, and
the script falls back to **pcba**. The PCBA factory menu is not the game list
and does not use the `astromenu` power-switch path. The pre-switch line
`read-misc status pre-switch rc=0 out=status:  user` in the overlay block rules
that case out.

## On-device test

1. Copy `boot/`, `vf2/`, and `roms/` from the build tree to the FAT root, and
   put the ROM at `roms/vf2.zip`. Do not flash the 64 MiB check image over a
   stick that holds other data.
2. Boot with the stick. Expect the stock `LOADING` screen, then the normal
   game menu (the list with cover art, not the PCBA factory test screen). The
   list has a 38th entry, `VIRTUA FIGHTER 2`, at the end (scroll down). The
   factory menu is otherwise unchanged.
3. Try the power switch once in the menu. It must power off as usual.
4. Power off, move the stick to the PC, and open `vf2-boot.log`. Every
   stock-overlay step must say `rc=0`; there must be no `FATAL:` line, and the
   `==== vf2 stock diag` block must show `status:  user` and `astromenu` in
   `ps`.
5. Boot again, select entry 38. VF2 must start upright at 480x800 with both
   button rows, speaker audio, and the usual speed. The menu shows a short
   blank/transition while VF2 initialises.
6. Hold **F1+F2** for two seconds. VF2 must exit and the menu must return to
   the list (no reboot, no power-off). A quick tap must not quit.
7. Launch a stock game (e.g. entry 1), play for a moment, and exit as usual.
   It must behave exactly as before; the dispatcher is only in the path.
8. During VF2, flip the power switch off. The stock menu must power the unit
   off cleanly. VF2 must not produce a `poweroff` call of its own.
9. Remove the stick and boot. The factory menu must come up with no VF2 entry
   and no overlay.
10. Failure triage:
   - No `==== vf2 init start` block and no console marker means the nandc
     initramfs never loaded our squashfs; this is stick detection or timing,
     not the overlay.
   - The console marker appears but the block is not on the stick: the
     `rw_rc`/`write_rc` values name the FAT problem.
   - The marker is on the stick but there is no `==== vf2 stock overlay boot`
     block: mode selection or the first overlay setup step failed before the
     first flush.
   - `read-misc status pre-switch` does not say `status:  user`: the stock
     `factory-test` will fall back to the PCBA menu. Send that line with the
     `pre-switch nand nodes` line; the cause is the misc device or its status,
     not the menu overlay.
   - The overlay block is complete and the stock diag block is present, but
     `ps` shows `factory-test` instead of `astromenu`: same PCBA fallback;
     `S94vf2diag`'s `read-misc status` plus `/dev/nand*` explains it.
   - `ps` shows `astromenu` but the list has no entry 38: compare
     `title.dat` in the stock diag block with the overlay block. If it has
     `38,50,VF2`, the entry is being parsed but not shown; the `astromenu`
     fd list and `/tmp/.game.log` are the next evidence.
   - `ps` shows `astromenu`, the entry is missing, and
     `/dev/input/by-path` lacks the gpio link: that is the power-switch
     failure even though the list works. `S94vf2diag` creates the link; check
     its `by-path: created link` line.
   - A `FATAL:` line names the failed step; the console then boots the
     unmodified stock root.
   - A log that stops after the pre-move flush means a mount move,
     `switchroot`, or the stock init failed.

## Stock power switch

The switch is not a kernel power button. The stock path is:

1. `rcS` runs `S99first-startup`.
2. `first-startup` runs `factory-test start`.
3. In **user** mode, `factory-test` exits 1, so `UserMode` runs
   `/etc/init.d/gameapp start`.
4. `gameapp` writes `3` to
   `/sys/devices/platform/gpio-keys-polled.0/input/input1/poll` and starts
   `astromenu`.
5. `astromenu`'s `KeyManager` opens
   `/dev/input/by-path/platform-gpio-keys-polled.0-event` and calls
   `/sbin/poweroff` when the switch is released.

Our overlay runs the stock `/sbin/init` unchanged. It does not modify
`/etc/inittab`, `/etc/init.d`, `gameapp`, or `first-startup`; it only adds the
two `S94vf2diag`/`S99vf2diag` hooks to `/etc/rcS.d` in the overlay upper, and
those hooks do not touch the power path. It also creates the gpio by-path
node early if udev has not. The nandc fallback also runs the stock init.

If the console is in the **factory-test** menu (`read-misc status` is not
`user`), `first-startup` starts `factory-test` and deliberately does not run
`gameapp`, so the `astromenu` power-off handling is not active. That menu is
not the stock game list. The ACM-CFW install's factory-menu power behavior was
never confirmed; test it without the stick as the control.

## Boot timing

The installed nandc is the **early-exit** variant: it waits up to 30 s for
`/dev/sda1` once it sees a mass-storage interface, but if no class-08
interface exists by about 5 s it boots `/dev/nandd` immediately.

| Situation | What the user sees |
| --- | --- |
| No stick, or stick not enumerated by ~5 s | Short `LOADING` (about 5 s), then the nandd root. No `vf2` marker; our init never ran. |
| Stick enumerated, `sda1` ready | The earlier run had `sda1` at 6.14 s; `LOADING` continues while nandc mounts the squashfs and our init runs. With the overlay copy and flush, expect roughly 8-15 s before the stock init takes over. |
| Our init runs and falls back | The `vf2 init start` marker and a `FATAL:` stock block are on the stick; the console reaches the nandd root after the failed step. |

A very short `LOADING` followed by the menu points at nandc/stick detection.
A longer `LOADING` with a missing marker points at our init or a FAT write
problem; the console marker line gives the `rc` values.

## Known limitations (Phase 1)

- The stock pause overlay (Resume/Save/Load/Exit) is not implemented. The
  Start+Coin hold is a deliberate quit, not the stock pause menu. The
  inherited `-d` fd is kept open for Phase 2.
- The art is placeholder text, not cabinet art.
- The stock menu may re-mount `LABEL=boot` at `/boot`; the stick is therefore
  referenced at `/mnt/vf2`, not `/boot`, once the stock init is running.
- The first VF2 launch log write assumes a remount of the `/mnt/vf2` bind
  reaches the FAT superblock, which is the behaviour of this 3.4 kernel. If
  the write fails, the dispatcher says so in `/run/vf2-launch.log` and the
  boot log is still complete.
