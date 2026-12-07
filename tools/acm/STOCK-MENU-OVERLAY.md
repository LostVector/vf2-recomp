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
    `/etc/rcS.d/S94vf2diag` and `/etc/rcS.d/S99vf2diag`, and a wrapper over
    `/usr/bin/shutdown-detection` (the stock one is kept at
    `shutdown-detection.real`). The wrapper records the exit status gameapp
    passes to the stock error handler, the launch log, and the tail of the
    game log on the stick, then execs the untouched stock script. All three
    live in the overlay upper only;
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
/vf2/stock/hooks/shutdown-detection  stock error-handler status recorder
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
- It writes a `dispatcher start argv=...` line to the stick for every launch,
  and a `first VF2 launch` line once per boot. In the stock root both `/boot`
  and `/mnt/vf2` are mounted read-only, so it tries `/boot` first, remounts the
  explicit `/dev/sda1` form when the write fails, syncs, and restores
  read-only. The outcome (`stick write ok ...` / `FAILED ...`) goes to
  `/run/vf2-launch.log`.
- For `-b VF2` (any case) it runs the bundled loader with
  `--library-path /usr/astro/vf2:/usr/lib:/lib` (so the console's own
  `libMali`/`libasound` are used), passes the stock argv through, sets
  `VF2_STOCK_HOST=1` (no mixer writes), and **waits for the frontend as a
  child**. It logs the child's exit status (`VF2 exit rc=N`) to `/run` and to
  the stick, then copies the whole launch log to the stick and exits 0 so a
  quit always returns to the menu: the stock error screen (the `NNN - PLEASE
  SHUTDOWN` page) is never shown for our entry. The inherited `-d` fd is never
  closed.
- While the frontend runs it also keeps `/tmp/.heartbeat` fresh once a second
  and, every two seconds, appends a `probe` line with the astromenu /
  `show-error-msg` / `shutdown-detection` process counts and the
  `.heartbeat` / `.app_hangup` markers.
- For anything else it execs `/usr/astro/astro.real` unchanged.

### Why the heartbeat touch is there

`/usr/bin/heartbeat-detect.sh astromenu` (started by `gameapp`) reads
`heartbeat-detect.conf` and kills astromenu with `SIGKILL` after five seconds
without `/tmp/.heartbeat`, writing `/tmp/.app_hangup` first.
`/tmp/.heartbeat` is written by `SdlGame::ThreadWatchDog`, a detached thread in
`astromenu` that runs every second (fopen `/tmp/.heartbeat`, `fprintf("%d",
SDL_GetTicks())`, fclose). Run 5 launched VF2 at 23.20 s and the stick never
got a `VF2 exit` line: the menu died while the game kept running, which is
the signature of a `killall astromenu` (a signal only the parent receives).
The touch stops that kill in run 6.

### Run 5: `004` is the generic page

`gameapp` runs `./astromenu; shutdown-detection $?`, and the menu forks the
game, so the status is the menu's own. In `show-error-msg` the strings are
ordered `007`+`/tmp/.app_hangup`+`Watchdog triggered`, then `003`
segmentation, `001` arithmetic, `002` chip ID, `005` security IC, `006`, then
`004` and `[ERROR] Unknown error: %d.`; `004` is the fallback page. A
heartbeat kill would normally print `007`, so run 5's `004` most likely came
from a status outside 1/2/3/5/6/7 (a signal such as 137/139) with no marker
file present. The probe lines and the wrapper's report exist to name it
exactly.

### The `-d` protocol

The menu and the game exchange single bytes; the low nibble is the command and
the high nibble an argument or reply status:

| byte | meaning |
| --- | --- |
| `0x00` | pause / open the in-game menu (either direction) |
| `0x01` | reset request |
| `0x02` | save, high nibble = slot |
| `0x03` | load, high nibble = slot |
| `0x08` | display mode, high nibble = mode |
| `0x0f` | none |
| `0x10` / `0x20` | exit acknowledgement |

`SdlGame::run` polls the fd with a 10 ms timeout and calls
`astrocmd_recv_pause`, which reads one byte and treats `0x00` as "show the
pause overlay"; it also sends `0x00` back when the menu asks the game to
pause. The frontend now reads the fd non-blocking once per frame and logs any
byte as `stock: menu command 0xNN`, so Phase 2 starts from the real wire
format instead of a guess. Nothing is written back yet.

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
4. Stock argv is accepted (`-b/-o/-d/-e/-w/-a/-s/-z/-v`); `-o lcd` (or `0`)
   maps to rotate 270 and `-o hdmi` (or `1`) to 0. Any other option, and its
   value, is logged and ignored rather than failing the launch. The inherited
   `-d` fd is set non-blocking and kept open; bytes arriving on it are logged
   (`stock: menu command 0xNN`) for the Phase 2 pause protocol.
5. `log_fb_mode()` prints the fb0 virtual size, stride, mode, and modes at
   startup. It is read-only.
6. The whole argv is printed to stderr at entry (`vf2: stock argv: ...`), which
   lands in `/tmp/.game.log`.
7. No `fb0`, `/sys/class/disp`, `/sys/class/lcd`, brightness, `poweroff`, or
   `reboot` access anywhere in the frontend.

## Placeholder art

No cabinet or box art is redistributed. `tools/acm/usb-boot/stock/make-art.py`
generates 20 RGBA PNGs with the plain text `VIRTUA FIGHTER 2` at the stock
sizes. The background is fully transparent, matching the stock images, which
are cut-out artwork over the menu's light page.

Measured from the stock set:

- The list banner (`lang/N/title_NN.png`, 528x44) is black text with a 26 px
  cap height, first ink pixel at x=3, cap top at y=9 (baseline y=35).
- The typeface is **Source Han Sans JP Bold**
  (`usr/astro/datas/SourceHanSansJP-Bold.otf`, the font the menu itself
  loads). Rendered against stock `lang/1/title_01.png` it scores 0.81 IoU on
  the ink mask; Arial Bold scores 0.58. The stock advance is 262 px where the
  font gives 288 px, so the row is condensed to 0.91 horizontally.
- The detail block (`lang/N/game_details_low_NN.png`) is white text with a
  `(0,90,255)` glow on transparent: four lines, first cap top y=28, pitch
  36 px, left edge x=93. Ours holds the same four-line shape with
  `Copyright : SEGA`, `Release : 1994`, `PCB : MODEL2A`,
  `Game genre : Fighting`.
- The screenshot and control-panel slots cannot be reproduced without copying
  artwork, so they carry the name as a centred title card in the same
  white-and-blue style.

Regenerate with the stock font extracted from the nandd image (the generator
only needs it at authoring time; the PNGs are committed):

```
python tools/acm/usb-boot/stock/make-art.py --font /path/to/SourceHanSansJP-Bold.otf
```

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
| `boot/batocera` | 3,063,808 | `a5675ceedf32ec76551c31140dab5cb82ac3f94ed8bafa224f6ed86f320b3dc3` |
| `vf2-usb-boot.img` | 67,108,864 | `0e8e000ddbb38b68d8c1253d106249183bae7c1d4f19c1e04a62f414096b0236` |
| `vf2/runtime/vf2-acm` | 5,504,120 | `066723b377eb0d0ab3d0c2c27d83be2b4959043c3bed4230d82c47e4224e69db` |
| `sbin/init` inside the squashfs | 38,424 | `302ce5bc10d4d6d37b924a2d170f0c54b98def4e5bc2773783d38a800dd55e7e` |
| `vf2/stock/hooks/S94vf2diag` | 3,365 | `14947d5628dfef2a3b6b09e04cd9d77b00dec4b21dd9d3807aa276136e98f745` |
| `vf2/stock/hooks/S99vf2diag` | 2,466 | `d1756cea96a8a4610e5c3b1544a26756132ac74a6160122a47d3d6c3704db753` |
| `vf2/stock/hooks/shutdown-detection` | 2,196 | `8ecd13dfbde4ff8e7fadde119d1e743c008165905aaa113f16d0b3219e3bf228` |
| `vf2/stock/astro` (dispatcher) | 5,460 | `b185477d0028b0ccbe64ed204e66be1ffdb9f219386effeb284a208b26284b26` |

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
[8.2] install shutdown-detection wrapper rc=0/0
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

After a launch the same file gets the dispatcher's own lines:

```
[123.0] dispatcher start argv=-b VF2 -o lcd -d 7 -e ...
[123.0] stick write ok target=/boot
[123.0] first VF2 launch argv=-b VF2 -o lcd -d 7 -e ...
[125.0] probe astromenu=1 heartbeat=yes hangup=no error_msg=0 shutdown_detection=0
[127.0] probe astromenu=1 heartbeat=yes hangup=no error_msg=0 shutdown_detection=0
...
[184.2] vf2 exit rc=0
[184.2] stick write ok target=/boot
```

The `probe` lines are the point of run 6: they say whether astromenu stayed
alive while VF2 ran. `astromenu=0` means the menu died and the parent was
killed; `error_msg=1` means the stock error page was started. If the menu
dies, `shutdown_detection=1` follows and the wrapper appends its report.

If the menu exits with a failure status, the `shutdown-detection` wrapper adds
this before the stock error screen appears:

```
[185.0] shutdown-detection code=139
--- ps ---
...
--- vf2 launch log ---
...
--- game log tail ---
...
--- markers ---
--- end ---
```

`code=` is the status gameapp passed to the stock handler. `0` is a normal
quit; `139`/`134`/`132` are SIGSEGV/SIGABRT/SIGILL, `126`/`127` mean the
executable could not be run. The `NNN - PLEASE SHUTDOWN` page is drawn by
`show-error-msg`; only 1, 2, 3, 5, 6 and 7 have a specific reason string, and
`004` is the generic page, so read the wrapper's number instead.

`/run/vf2-launch.log` (tmpfs) has every launch line. The frontend's own log
(`fb0: ...`, `vf2: stock argv: ...`, `stock: menu command fd N left open`,
frame report) goes to the stock menu's log at `/tmp/.game.log`, which is
`/var/volatile/.game.log` on this root.

## Stock-side diagnostics

The overlay installs two extra rcS hooks and one error-handler wrapper into
the overlay upper only; the NAND root is untouched. The sources are in
`tools/acm/usb-boot/stock/hooks/` and are copied from the stick at boot.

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
records `ps`, `/tmp/.game.log`, `/run/vf2-launch.log`, the heartbeat markers,
the poll and by-path state again, `read-misc status`, `title.dat`, the
`shutdown-detection` wrapper pair, and the `astromenu` file descriptors. It
then appends the whole diagnostic to `/boot/vf2-boot.log` with the same
remount/sync/read-only discipline as the bridge init.

`shutdown-detection` is replaced by a wrapper (the stock script is kept as
`shutdown-detection.real`). It records the exit status gameapp passes to it,
the launch log, and the tail of the game log, then execs the stock script. The
status is the value `show-error-msg` turns into the `NNN - PLEASE SHUTDOWN`
screen, and `004` is its catch-all text, so this is the only way to know what
the number actually was after a reboot.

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
   blank/transition while VF2 initialises. The entry's tile should now sit on
   the list background like the others (transparent art, dark text).
6. Hold **F1+F2** for two seconds. VF2 must exit and the menu must return to
   the list (no reboot, no power-off). A quick tap must not quit. If VF2
   cannot start, the dispatcher still exits 0, so the menu returns to the list
   instead of the `NNN - PLEASE SHUTDOWN` page; `vf2-boot.log` then has
   `dispatcher start argv=...` and `VF2 exit rc=N`.
7. Launch a stock game (e.g. entry 1), play for a moment, and exit as usual.
   It must behave exactly as before; the dispatcher is only in the path.
8. During VF2, flip the power switch off. The stock menu must power the unit
   off cleanly. VF2 must not produce a `poweroff` call of its own.
9. Remove the stick and boot. The factory menu must come up with no VF2 entry
   and no overlay.
10. Failure triage:
   - If the unit still shows `NNN - PLEASE SHUTDOWN`, read the
     `shutdown-detection code=` block that the wrapper appended: that is the
     real status (`004` on screen is the generic label and does not identify
     it), and the `vf2 launch log` / `game log tail` above it say whether our
     dispatcher ran and what the frontend printed.
   - No `dispatcher start` line at all means the menu did not reach
     `/usr/astro/astro`; check that the dispatcher bind is still mounted
     (`--- mounts ---` in `S99vf2diag`) and that the entry's `-b` value is
     `VF2`.
   - `dispatcher start` but no `VF2 exit` means the dispatcher was killed
     while the frontend ran (power-off, or `killall astro`). The `probe`
     lines say whether the menu was still alive: `astromenu=1` throughout
     means the menu survived; `astromenu=0` with `error_msg=1` means the
     heartbeat or a crash took the menu down, and the wrapper report gives
     the status.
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
two `S94vf2diag`/`S99vf2diag` hooks to `/etc/rcS.d` and the
`shutdown-detection` wrapper in the overlay upper, and those do not touch the
power path. It also creates the gpio by-path node early if udev has not. The
nandc fallback also runs the stock init.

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
  inherited `-d` fd is kept open, set non-blocking, and its bytes are logged
  for Phase 2.
- The dispatcher touching `/tmp/.heartbeat` is a stopgap: it keeps the stock
  watchdog from killing the menu, but if the menu's own loop really is stuck,
  the power switch handling stays stuck with it. The probe lines say which.
- The art is placeholder text, not cabinet art.
- The launch and exit log lines assume a remount of the `/boot` mount
  reaches the FAT superblock, which is the behaviour of this 3.4 kernel. If it
  does not, the line stays in `/run/vf2-launch.log` and the `shutdown-detection`
  wrapper's block is the remaining record.
