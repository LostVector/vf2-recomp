# Daytona and VF2 in the stock Astro City Mini menu

## R303 stick payload

The overlay adds two rows after the 37 factory games. The stock title
list and image paths are checked for collisions before adding them.

```text
38,50,VF2
39,51,DAYTONA
```

Both rows use generated text placeholders. At boot the bridge composes
the cabinet's existing genre badge into the writable overlay copy.
The stick tree contains no Sega artwork, screenshots, ROMs or firmware
images. The bridge is a repack of the verified xz squashfs for the current
ACM-CFW boot path. It leaves the installed nandc and NAND untouched.

The dispatcher hands the two allowlisted names to the resident
supervisor. It passes every other game's original arguments through to
`astro.real`. The supervisor stops the stock menu and its watchers before
launch, waits for verified hardware restoration, resets the display
daemon and its message queues, and restarts the menu. It owns the power
switch only during the transition or game session.

Both launchers use 1344 MHz at 1.46 V with a 74 C guard and restore
1200 MHz at 1.32 V. VF2 uses the R301 soft-locked 57.52 Hz build and
the OOM-protected LCD and MBUS guardians with simulation on CPUs 1?3.
Daytona uses the R302 adaptive RMP build with the ordered material bank
enabled by default. Its stick-mode host adds the same two-second
Start+Coin hold and leaves power handling to the supervisor.
The clock watchdog is protected from the OOM killer for both games.

ROMs are read directly from the stick at `roms/vf2.zip` and
`roms/daytona.zip`, mounted at `/mnt/vf2` in the overlay. Daytona's
cabinet NVRAM lives at `/tmp/vf2/daytona.nv`. It survives trips back to
the menu within a boot and resets after power-off. This follows the
overlay's existing volatile state policy. The runtime does not write
game data back to the stick. Existing boot diagnostics may append to
`vf2-boot.log` when the owner boots the stick.

`build-stock-menu-overlay.sh BASE_STICK USB_BOOT_SOURCE RELEASE_INPUTS OUTPUT`
repackages a verified bridge and the release runtime into a new PC
directory. The release inputs are the two games, glibc-compatible
R301 guards and shims, profile and audio environment, and the local
R302 atlas bank. Mali and ALSA come from the stock root, as in the
existing launcher. Supply ROMs separately.

### Owner boot checklist

1. Copy the supplied `boot`, `vf2` and `roms` directories to the root of
   the existing ACM-CFW stick. Supply both ZIPs under `roms`.
2. Boot with the stick and check that entries 38 and 39 appear with readable
   labels. Launch VF2, reach a match and check audio, orientation and buttons.
   A short Start+Coin press should leave the game running. Hold both for two
   seconds and verify the stock menu returns.
3. Repeat with Daytona. Check that a race starts and that the two-second
   hold returns to the menu without rebooting.
4. Start a factory game and leave it with the normal stock controls.
5. In separate sessions, use the power switch during VF2 and during Daytona.
   Expect the stock shutdown screen and a normal power-off each time.
6. Boot without the stick and check that only the stock entries appear.
7. Inspect `vf2-boot.log` if an entry or return fails. Typical lines, with
   timestamps omitted, include:

```text
generate title.dat rc=0 entries=38,50,VF2;39,51,DAYTONA
install placeholder art rc=0 files=40
compose title_51 lang=0 rc=0
supervisor VF2 start
supervisor VF2 exit rc=0
supervisor DAYTONA start
supervisor DAYTONA exit rc=0
```

A game exit is followed by the supervisor's display-reset steps. A
`restore failed` line means the supervisor deferred the menu restart
because the hardware did not verify at idle. The current R303 checks
run from a RAM development boot. The full stock-root memory check,
physical input hold, stock-title round trip and switch tests require
the owner's stick boot.

## Historical VF2-only overlay notes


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
comes back. Every other entry is handed to the untouched stock `astro` binary
and keeps the menu resident.

The menu is about 105 MB resident and VF2 needs about 135 MB, so the resident
supervisor stops the menu (and its heartbeat/overcurrent watchers) while VF2
runs and restarts it on exit; that is the stock startup path. The supervisor
owns the power switch during VF2 and runs the stock `astro-shutdown`, so the
normal "shutting down" screen and power-off still happen. The frontend itself
does not read the power key, does not call `poweroff`, and does not touch the
mixer, brightness, framebuffer, or disp sysfs.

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
/vf2/stock/hooks/gameapp           resident supervisor launcher
/vf2/stock/hooks/shutdown-detection  stock error-handler status recorder
/vf2/runtime/vf2-acm               frontend
/vf2/runtime/vf2-supervisor        MENU/VF2 state machine + power owner
/vf2/runtime/vf2-mqreset           unlinks the display daemon's two queues
/vf2/runtime/evlog                 static input watcher (evlog -p)
/vf2/runtime/compose-icon          boot-time badge composer
/vf2/runtime/ld-linux-armhf.so.3   glibc 2.36 loader
/vf2/runtime/lib*.so*              glibc runtime (8 libraries)
/vf2/runtime/env.sh                106 archived performance variables
/vf2/runtime/asound.conf           card-1 ALSA default
```

Everything except `/roms/vf2.zip` is produced by
`tools/acm/build-usb-boot.sh`. The ROM stays on the stick; the frontend opens
it read-only and never rewrites it.

## Resident supervisor

Runs 4-6 all showed the same thing: the launch line reached the stick, then
nothing â€” no `VF2 exit`, no wrapper report, and `004 - PLEASE SHUTDOWN` on the
screen. `004` is `show-error-msg`'s generic page, so the status was outside
1/2/3/5/6/7 (most likely a signal such as 137). The stock menu is about
105 MB resident (it forks the game and stays alive) and the standalone VF2
build peaked at about 135 MB. Keeping both alive is the difference from the
standalone build that worked, so run 7 stops the menu instead of racing it.

`tools/acm/usb-boot/stock/hooks/gameapp` replaces `/etc/init.d/gameapp` in the
overlay. It keeps the stock start lines (the `amixer` lineout level and the
gpio-keys poll interval of 3) and starts
`/usr/astro/vf2/vf2-supervisor`, a small resident shell (plus the static
`evlog` power watcher; about 1 MB together). The supervisor is the state
machine:

- **MENU** â€” starts the stock watchers (`heartbeat-detect.sh astromenu`,
  `overcurrent-detect.sh 34 astromenu`) and the stock `astromenu` exactly as
  gameapp did. The menu owns the power switch here.
- **SWITCH** â€” `astro` (the dispatcher) writes `/tmp/vf2/vf2-request` and waits.
  The supervisor stops the watchers first, then the menu (SIGTERM, 2 s,
  SIGKILL), clears `/tmp/.heartbeat` and `/tmp/.app_hangup`, writes
  `/tmp/vf2/vf2-menu-stopped` so the dispatcher can exit, and starts VF2.
- **VF2** â€” VF2 runs at the standalone settings (same loader, same env, 4x
  MSAA, `--no-sound-board --detached-audio speaker`). The supervisor owns the
  power switch here.
- **Return to MENU** (the Start+Coin hold) â€” the display stack is reset first:
  stop `disptrans`, unlink its two message queues with `vf2-mqreset`, start it
  again through the stock `/etc/init.d/disptrans-start` and confirm it is up.
  Then the watchers and the menu are restarted. See "Why the display daemon is
  reset on the return path" below. A stock menu exit with a nonzero status
  still goes through the stock `shutdown-detection`.

### Why the display daemon is reset on the return path

`astromenu` keeps a display thread (`SdlGame::ThreadCheckDisplay`, offset
`0x00d0b8`) that does `mq_init`, then `request_msg()` to `/usr/bin/disptrans`,
and only after the reply does it `SDL_RenderClear` + `SDL_RenderPresent`. It
then sends request 2, request 1 and finally `send_mesgTo_switch(3)` ("display
change finished"). `disptrans` answers a request and then enters a receive
loop at `0x1a34` that discards every message until it sees id 3.

The menu has to be killed at launch (105 MB resident versus VF2's ~135 MB), and
that kill can land after `disptrans` replied but before the menu sent id 3.
The daemon is then left in the id-3 wait, and the restarted menu's first
request is discarded; it blocks in `mq_receive` before its first clear/present,
so the panel keeps VF2's last frame (run 8). Stale messages in either queue
have the same effect. Resetting the daemon and unlinking
`/game_to_switch`/`switch_to_game` gives the restarted menu exactly the boot
state.

After a return the supervisor writes one small snapshot line at the VF2 exit
(before the reset) and two more 3 s and 10 s after the menu restart. Each line
carries the state, the menu pid, whether it is alive, its wchan/syscall, and the
daemon pids. The full `ps`/status/fd/`dmesg`/meminfo/disp-attribute dump was
removed after run 9 proved the short form is enough; the `display reset: ...
rc=` lines that bracket the restart are still logged in full.

State changes are logged to `/tmp/vf2/vf2-supervisor.log`, flushed to
`/boot/vf2-boot.log` as one line at a VF2 start, at a VF2 exit and at each of
the two return-path snapshots.

All run-time state lives in `/tmp/vf2` (the `/var/volatile` tmpfs), not `/run`:
the stock root's overlay is remounted read-only and has no tmpfs on `/run`, so
run-7's writes there failed with EROFS. The same directory holds the request,
the acknowledgement, the supervisor pid, the power log and the dispatcher's
launch log. If it cannot be created the supervisor prints one warning to the
console and `/tmp/.game.log` and still starts the menu; the power watcher gives
up after three failed starts instead of retrying forever.

### Dispatcher

`tools/acm/usb-boot/stock/astro` replaces `/usr/astro/astro`. For anything but
`-b VF2` it `exec`s `/usr/astro/astro.real` unchanged, so stock games keep the
stock path and the menu stays resident.

For `-b VF2` it copies the stock argv, minus `-d <fd>` (that descriptor belongs
to the dispatcher process and means nothing once the menu is gone), to
`/tmp/vf2/vf2-request`, then waits up to 5 s for the supervisor's
`/tmp/vf2/vf2-menu-stopped` acknowledgement and exits 0. It never starts the
frontend itself.

### The `-d` protocol (reference, Phase 2)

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
pause overlay". The frontend still reads the inherited fd non-blocking once per
frame and logs any byte as `stock: menu command 0xNN` when one is passed, but
the supervisor launch has no menu socket, so Phase 2 starts from the decoded
wire format rather than a guess.

### Power switch

`evlog -p` (the proven evlog watcher with a power-only filter) reports
`KEY_POWER` (code 116) on the gpio-keys device. The supervisor reads its log
every 200 ms:

- **VF2**: on release (`value=0`) it stops VF2 (SIGTERM, 2 s, SIGKILL), then
  runs `/usr/bin/astro-shutdown`, the stock helper, which shows
  `images/shutting_down.png` and powers off.
- **MENU**: it records the switch and leaves the shutdown to `astromenu`, which
  already runs the same `astro-shutdown` path (run 5 proved it). That keeps
  exactly one poweroff instead of two racing callers.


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
  cap height, cap top at y=9 (baseline y=35). The stock row starts with a
  40 px red genre badge at x=3, y=2 and the name starts at x=46, so our text
  sits at x=46 and x=0..45 is transparent. The badge is **not shipped**: at
  boot `init` copies it out of the unit's own `lang/N/title_01.png` with
  `compose-icon` (each row gets its own folder's badge; `lang/0` differs from
  `lang/1`â€“`3` by a few pixels, measured alpha box 3,2â€“43,42). This runs in
  `init`, while the overlay is
  still writable; the stock read-only-rootfs hook remounts it read-only before
  the menu starts, so a compose from the supervisor would fail with EROFS.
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
  --kernel-config /work/usb-boot/diag/acm_config.txt \
  --stb /work/vf2-recomp/third_party/stb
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
provide one.

The current image is the run-9 payload with the trimmed return-path snapshots
(December 8, 2026). Only `vf2/runtime/vf2-supervisor` changed; the squashfs is
byte-identical to run 9:

| Artifact | Size | SHA256 |
| --- | --- | --- |
| `boot/batocera` | 3,502,080 | `0ba006dcbd800bfff9ae2a6cc5ddf3ad13ce81af746c9e38d44710c37ec77e62` |
| `vf2-usb-boot.img` | 67,108,864 | `24b83442113880c9dba9eb348ad385164cc9ca6e8e1523a5d8c5941ee4b57e96` |
| `vf2/runtime/vf2-supervisor` | 14,459 | `a366dd999a82431dfe1582b8e35814b470358f14db30dab079c42ff04f3885ad` |

The artifacts are archived outside git at:

```
<archive>/vf2-recomp/usb-stock-menu-20261207/
<archive>/vf2-recomp/usb-stock-menu-20261207-run9/
<archive>/vf2-recomp/usb-stock-menu-20261208-run9-trim/
```

The earlier table above is the December 7 build and is kept for history.

### Frontend rebuild recipe

The shipped frontend was relinked from the
`acm-detached-sound2-20261126` PGO object set with
`/tmp/vf2-interactive-current/build-stock.sh`. It compiles
`acm_main-stock.cpp` (that tree plus the stock-mode patch), swaps in the one
object, relinks over the existing objects, and strips. Inputs and outputs are
archived outside git:

```
<archive>/acm-detached-sound2-20261126/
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
[8.2] compose title_50 lang=0 rc=0
[8.2] compose title_50 lang=1 rc=0
[8.2] compose title_50 lang=2 rc=0
[8.2] compose title_50 lang=3 rc=0
[8.2] compose title_50 ok=4 bad=0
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
[8.2] install gameapp supervisor rc=0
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

After a launch the same file gets the supervisor's two lines, one at the VF2
start and one at the VF2 exit:

```
[123.0] supervisor vf2 start argv=-b VF2 -o lcd -e none
[184.2] supervisor vf2 exit rc=0
```

The state machine log is `/tmp/vf2/vf2-supervisor.log` (tmpfs, gone on
power-off); the transition and snapshot lines are also appended to
`/boot/vf2-boot.log` on the stick:

```
[121.5] supervisor start pid=524 state=/tmp/vf2
[121.6] power watcher pid=528
[121.6] watchers started heartbeat=530 overcurrent=531
[121.6] state MENU pid=533
[124.9] request argv=-b VF2 -o lcd -e none
[124.9] watchers stopped
[125.2] menu SIGTERM rc=0
[125.3] menu markers cleared
[125.3] vf2 start flushed to stick
[125.3] state VF2 pid=545
[184.1] vf2 exited rc=0
[184.1] vf2 exit flushed to stick
[184.1] snapshot vf2-exit state=VF2 menu_pid= alive=0 disptrans=524
[184.1] snapshot vf2-exit stick rc=0
[184.2] display reset: disptrans pids=524
[184.2] display reset: disptrans stopped pids=none
[184.2] display reset: mqreset rc=0
[184.3] display reset: disptrans-start rc=0
[184.5] display reset: disptrans running pid=558
[184.5] watchers started heartbeat=560 overcurrent=561
[184.5] state MENU pid=563
[187.6] snapshot menu-3s state=MENU menu_pid=563 alive=1 wchan=... syscall=... disptrans=558
[187.7] snapshot menu-3s stick rc=0
[189.6] snapshot menu-10s state=MENU menu_pid=563 alive=1 wchan=... syscall=... disptrans=558
[189.7] snapshot menu-10s stick rc=0
```

A menu blocked in `mq_receive` shows syscall 277 (`mq_timedreceive` on ARM
EABI) in the snapshot's `syscall=` field. A non-zero `stick rc` means the line
could not be appended; the running state is otherwise unchanged.

`stop_pid` logs SIGTERM/SIGKILL with the `kill` rc; a menu that ignores SIGTERM
costs 2 s and escalates to SIGKILL. If the menu ever exits on its own with a
failure status, the stock `shutdown-detection` path still runs, and the wrapper
adds this before the stock error screen appears:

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

`/tmp/vf2/vf2-supervisor.log` (tmpfs) has every state change and the frontend's
own output goes to the stock menu's log at `/tmp/.game.log`, which is
`/var/volatile/.game.log` on this root: `fb0: ...`, `vf2: stock argv: ...`,
`stock: menu command fd N left open`, and the frame report.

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
records `ps`, `/tmp/.game.log`, `/tmp/vf2/vf2-launch.log`, the heartbeat markers,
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
   button rows, speaker audio, and the usual speed. The menu may show a short
   blank/transition while the supervisor stops it and VF2 initialises. The
   entry's tile should sit on the list background like the others, with the
   stock red genre badge on the left and our text at the stock offset.
6. Hold **F1+F2** for two seconds. VF2 must exit and the menu must come back
   (no reboot, no power-off). A quick tap must not quit. The supervisor logs
   the exit, resets `disptrans` (`display reset: ... rc=0` lines), restarts the
   menu and appends a one-line state snapshot to `/boot/vf2-boot.log` at the
   exit and +3 s / +10 s. If VF2 cannot start, the supervisor logs the exit and
   restarts the menu; `vf2-boot.log` then has `supervisor vf2 start argv=...`
   and `supervisor vf2 exit rc=N`.
7. Launch a stock game (e.g. entry 1), play for a moment, and exit as usual.
   It must behave exactly as before; the dispatcher is only in the path.
8. During VF2, flip the power switch off. The normal "shutting down" screen
   must appear and the unit must power off. VF2 itself must not power off.
9. Remove the stick and boot. The factory menu must come up with no VF2 entry
   and no overlay.
10. Failure triage:
   - If the unit still shows `NNN - PLEASE SHUTDOWN`, read the
     `shutdown-detection code=` block that the wrapper appended: that is the
     real status (`004` on screen is the generic label and does not identify
     it), and the `vf2 launch log` / `game log tail` above it say whether our
     dispatcher ran and what the frontend printed.
   - `vf2-boot.log` has the two `supervisor ...` lines when the launch path was
     reached. If the unit powers off before either line appears, the supervisor
     never ran: check the `install gameapp supervisor rc=` line in the overlay
     block and the `--- ps ---` in `S99vf2diag` (the supervisor is a `sh`, the
     menu is `astromenu`).
   - No dispatcher entry in the wrapper report (or no `dispatcher start` line
     in `/tmp/vf2/vf2-launch.log`) means the menu did not reach
     `/usr/astro/astro`; check that the dispatcher bind is still mounted
     (`--- mounts ---` in `S99vf2diag`) and that the entry's `-b` value is
     `VF2`.
   - The menu never appears: `/tmp/.game.log` should name the supervisor's
     problem. `vf2-supervisor: ... is not writable` means the state directory
     could not be created; the supervisor still starts the menu by design, so
     look further down the same file for a real error. `S99vf2diag` lists
     `/tmp/vf2`. If the overlay block's `compose title_50 ... rc=` lines are
     nonzero the badge was not composed (cosmetic; the title text is intact),
     which is separate from the menu start.
   - A `supervisor vf2 start` line but no `supervisor vf2 exit` means the unit
     was powered off during VF2 (expected) or the supervisor died. A
     `supervisor vf2 exit` followed by no menu is covered by the return
     snapshots: `/boot/vf2-boot.log` has the exit line (before the daemon reset)
     plus the `menu-3s` and `menu-10s` lines. If `astromenu` is alive with
     `syscall=277` (ARM `mq_timedreceive`) it is still blocked on the display
     handshake; if `alive=0`, read `/tmp/.game.log` in `/tmp/vf2/` and the
     `display reset:` lines to see whether `disptrans` came back.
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

## Power switch

The switch is not a kernel power button. The stock path is:

1. `rcS` runs `S99first-startup`.
2. `first-startup` runs `factory-test start`.
3. In **user** mode, `factory-test` exits 1, so `UserMode` runs
   `/etc/init.d/gameapp start`.
4. `gameapp` writes `3` to
   `/sys/devices/platform/gpio-keys-polled.0/input/input1/poll` and starts
   `astromenu`.
5. `astromenu`'s `KeyManager` opens
   `/dev/input/by-path/platform-gpio-keys-polled.0-event` and runs
   `/usr/bin/astro-shutdown` (which calls `/sbin/poweroff`) when the switch is
   released.

Our overlay runs the stock `/sbin/init` unchanged. It replaces
`/etc/init.d/gameapp` in the overlay upper with the supervisor launcher, adds
the two `S94vf2diag`/`S99vf2diag` hooks and the `shutdown-detection` wrapper,
and creates the gpio by-path node early if udev has not. The NAND copies are
untouched and the nandc fallback runs the stock init.

In **MENU** the menu still owns the switch exactly as above. In **VF2** the
supervisor owns it: it stops VF2 and runs the same `/usr/bin/astro-shutdown`,
so the user sees the normal screen and the Mini powers off. Only one of the two
callers ever acts, so the unit cannot get two poweroff calls.

If the console is in the **factory-test** menu (`read-misc status` is not
`user`), `first-startup` starts `factory-test` and deliberately does not run
`gameapp`, so neither the supervisor nor `astromenu` is running. That menu is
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
  Start+Coin hold is a deliberate quit, not the stock pause menu. The `-d`
  socket belongs to the menu process the supervisor stops, so Phase 2 needs a
  supervisor-owned channel rather than the inherited fd.
- Restarting the menu after VF2 reinitializes astromenu (audio, display, image
  cache) every time. It is the stock startup path, but it costs a moment on
  exit.
- The overcurrent watcher is stopped for the whole VF2 session, so VF2 runs
  without the stock overcurrent kill. `heartbeat-detect` is stopped too; with
  no menu resident there is nothing for it to watch.
- The art is placeholder text plus the console's own genre badge, not cabinet
  art.
- The launch/exit lines assume a remount of `/boot` reaches the FAT superblock,
  which is the behaviour of this 3.4 kernel. If it does not, the line stays in
  `/tmp/vf2/vf2-supervisor.log` and the `shutdown-detection` wrapper's block is the
  remaining record.

## Cabinet controls

- VF2 uses Guard, Punch, Kick across both physical button rows.
- Daytona uses A/X for accelerator, B/Y for brake and C/Z to cycle through
  the four views. During circuit or transmission selection tap left or
  right to move a choice, or hold to repeat. The choice stays selected when you release the
  stick and press the accelerator to confirm. Daytona NVRAM starts empty in
  RAM.
- In both games, hold Coin and press Z to raise the speaker volume or C to
  lower it. Release Coin on its own to add a credit. Hold Start and Coin for
  two seconds to return to the menu.
- The supervisor captures the stock menu's programmed Lineout value from
  the codec write trace, with the saved volume index as a fallback. Each game
  applies that value after opening PCM. The restarted stock menu restores its
  own volume and the stock audio service retains control of speaker routing.

Daytona's digital steering uses a Saturn-derived response in races. The
virtual wheel eases toward full lock, then a small dead zone and a second
filter smooth the output. Releasing the stick recentres the virtual wheel
while the filter settles. Circuit and transmission selection still repeat
after 48 ticks and then every 24 ticks. A new tap requires four centered ticks; a
held direction does not carry into the next selection screen. The virtual wheel holds 128, 160, or
224 for the selected course, and 128 for Automatic or 224 for Manual.
Set `DAYTONA_PANEL_STEER=0` to use the original arcade keyboard mapping, or
set it to 1 through 24 to use the previous linear race ramp at that step size.
Scripted replays use the original mapping.

The launcher records exit status, signal, cause, and temperature, when
available. The game reports clean exits and requested signals. The launcher
checks watcher statuses and the kernel log for evidence of failures, and the
supervisor records when the restarted menu exits during startup.

### Generate carousel images from local ROMs

The stock carousel loads three shared RGBA PNGs at 414 × 306 in
`vf2/stock/images/game_details_hi_NNN_1.png` through `_3.png`. The shared
file names have no language suffix. The artwork rectangle occupies x=29–384,
y=17–282. Slot 1 centers the logo over a darkened game scene and the thin cyan
frame fades out to transparent blue. Slots 2 and 3 show gameplay at normal
brightness. The stock Virtua Fighter and Rad Mobile samples use different
backdrop brightness. The local composition uses 24% without adding blur.

`stock/make-carousel.py` renders user-supplied ROMs through existing local
native frontends and can also compose already captured frames. It produces
the upright game viewport at 496 × 384 before fitting it to the stock card.
Use an offline Mesa configuration such as `EGL_PLATFORM=surfaceless` and
`LIBGL_ALWAYS_SOFTWARE=1`. Pass the VF2 and Daytona frontends and ROMs with
`--vf2-bin`, `--vf2-rom`, `--daytona-bin`, and `--daytona-rom`, plus
`--beginner-script` and `--expert-script` from the Daytona source tree.
The two positional paths are the local capture directory and the output
directory. `--compose-only` reuses the numbered frames listed in the
script. Keep the ROMs, captured frames, and generated images out of version
control. Copy the resulting six PNGs into the stick tree under
`vf2/stock/images`.

The VF2 logo is the frame-4100 title capture, with a gray-background matte.
Provide the clean fight screenshot with `--vf2-backdrop`. The release
carousel uses the archived stage-10 Dural replay, turned upright and cropped
to the fight area. The two PC captures show Pai and Lau at READY on frame
1400 and Akira's selection panel on frame 1190. The capture helper inserts
coins before starting this replay. The character-select capture is framed
just above the bottom coin prompt.

Daytona's logo is the 3200 title frame with a white-background matte. Its
backdrop is cropped from the Expert race at 2150 to remove the HUD. The
gameplay images are the full Expert frame and the Beginner bonnet view at
3770. Capture points assume the existing default cabinet boot settings and
the corresponding release replays.
