# Launcher integration notes (VF2 as an astromenu entry)

Source of truth: untouched stock rootfs backup
`C:/Users/rkuo/Downloads/astro-city-mini-tools/backups/20261116-164406/nandd.img`.
The image is raw ext4 with no partition table. It was extracted offline with
`debugfs -R 'rdump / /tmp/root'` into the `acm-vf2-armv7` container; all paths
below are paths **inside nandd**, not the container. No NAND, FEL or Mini
operation has been performed for this research.

## 1. Game list: `/usr/astro/datas/title.dat`

- 578 bytes, 37 entries plus a trailing blank line.
- Format per line: `listNumber,romID,romName`.
  Example: `1,3,SGS01X-02`.
- `romName` is the ROM code passed to the game; `romID` keys the artwork and
  save data; `listNumber` is **not** used for ordering.
- List order is line order. `SceneMenu::createTitleListData()` at
  `/usr/astro/astromenu` `0x15484` opens `datas/title.dat`, reads with
  `fgets(...,256)`, strips `\n`, splits on `,`, and inserts a
  `GameTitleObject` into a `std::map<int,...>` using a sequential counter
  (0, 1, 2, ...) as the key. It calls `SetListNumber(counter+1)`,
  `SetRomID(field2)` and `SetRomName(field3)`. Extra fields are ignored.
- There is no checksum, signature, hard-coded 37, or file-size check in the
  parser.
- 37 game codes in `title.dat`; ROM IDs run 1..49 with gaps (38 real art sets
  exist across those IDs, including an unlisted ID 049).
- The map is the menu's only list. `DrawEx()` at `0x17444` sizes its scrolling
  window from the map size at `SceneMenu+0x24`; it wraps modulo the size.
  There is no fixed 32/37/50 list-length cap in the draw code.
- UI number images: `/usr/astro/images/no_01.png` .. `no_50.png` (50 files,
  about 250-320 bytes each). These are display plates only; the list parser
  does not read them or enforce 50 entries.
- Artwork names are keyed by ROM ID, not list slot:
  `/usr/astro/images/game_details_hi_%03d_%d.png` (38 sets x 3),
  `/usr/astro/images/new_game_%03d.png` (38),
  `/usr/astro/images/lang/%d/game_overview_%03d.png`.
  Representative sizes: `game_details_hi_001_1.png` 150,734 bytes,
  `new_game_001.png` 178,509 bytes. `/usr/astro/images` is about 51 MiB.

### The `+0x9c` value (resolved as a selection key, not a cap)

- `SceneMenu::SceneMenu()` at `0x1497c` and
  `SceneMenu::ChangeSceneInit()` at `0x162d8` set `SceneMenu+0x9c` to 32.
- `getSelectRomID()` at `0x14ea4` and `getSelectRomName()` at `0x14e30` read
  `+0x9c` and look it up directly in the `std::map` keyed by the insertion
  counter (0..N-1).
- Therefore 32 is the **initial selected map key**, not a maximum entry count.
  Stock has keys 0..36, so key 32 is valid. Adding a 38th entry (key 37) is
  valid too; the initial window at key 32 wraps over the larger map.
- Open question: why stock deliberately starts on key 32. It is not needed for
  a new entry, but it affects which items are visible on first paint.

## 2. Launch path

`SystemCallUtil::GameStart_New` at `/usr/astro/astromenu` `0xf1cc` forks and
then from `/usr/astro` execs:

```
astro -b <romName> -o <output> -d <socketfd> -e <effect> -w <frame>
```

- `-b` is the `romName` field from `title.dat`.
- `-o` is `lcd` or `hdmi` from the menu's display setting.
- `-d` is one end of a `socketpair(AF_UNIX, SOCK_STREAM, 0)` created in
  `SdlGame::executionGame()` at `0xdfd4`; the child closes the other end.
- `-e` is the display effect value and `-w` the display frame value.
- The game's cwd is `/usr/astro`.
- `astro` uses `getopt_long` with `hb:w:e:o:a:s:d:z:v` and long options
  `help,rom-name,wallpaper,effect,display,angle,state,socket-fd,freeze,freeze-save`.
- `astro` reads ROM data under `roms/<CODE>/` and writes saves under
  `/usr/astro/savedata/`. The stock `astro` is a self-contained 75 MB PIE with
  the game data embedded; the menu still passes the ROM code.

## 3. Exit back to the menu

- The menu forks; `SIGCHLD` (signal 17) is installed in
  `SdlGame::executionGame()`. On child exit, `SdlGame::ForkComeBack()` and
  `SceneMenu`'s `GameEnd_ToMenu()` path close the socket, `waitpid()` the
  child, reset globals and return to the menu.
- A normal child exit with status 0 is sufficient to return to the menu.
  No special exit code or IPC handshake is required.
- The menu also speaks an optional pause protocol over the `-d` socket:
  game writes one `0x00` byte to request the pause menu; menu commands are
  reset `0x1`, save `0x2|slot<<4`, load `0x3|slot<<4`; exit is a separate
  `astrocmd_exit`. A replacement frontend may ignore the protocol, but it must
  keep the passed fd open/valid and must not close the menu's end.

## 4. Power, volume, display in stock

- Power during gameplay is the menu's job, not the game's.
  `SdlGame::run()` calls `KeyManager::UpdatePowerOffOnly()` (`0xe940`);
  `/usr/local/conf/button-detection.ini` defines the power switch as
  `EV_KEY/KEY_POWER` (code 116) value 0 at `stage1=0x1-0x74-0x0`.
- `/etc/init.d/first-startup` runs `button-detection -t 6`; return 2 runs
  `/usr/bin/astro-shutdown`, which shows a message and powers off.
- `/etc/init.d/gameapp` starts `astromenu` in `/usr/astro`, sets the gpio poll
  interval to 3, starts heartbeat/overcurrent watchers, then runs
  `shutdown-detection $?`.
- Quitting the launcher (`SdlGame::stop()` at `0xd550`) calls
  `GameEnd_ToMenu`, tears down SDL, then `system("/sbin/poweroff")`.
- Volume: `gameapp` runs `amixer -c 1 cset name='Lineout volume control' 40`;
  `astromenu` has `Get/SetSpeakerVolume`; `astro` has no volume/power sysfs
  strings.
- Display: `/usr/local/bin/common.env` and `/usr/bin/change_output.sh` set the
  LCD framebuffer to 720x1280 with the scaler at 480x800; HDMI is 1280x720.
  `astromenu` talks to the `disptrans` daemon through `libdisptransMsg.so`
  (`/game_to_switch`, `/switch_to_game`).
- `SdlGame::WindowInit()` at `0xdd98` has two layouts:
  HDMI/default `g_base=1280x720`, `g_view=1280x720`, `g_real=1280x720`,
  angle 0; LCD `g_view=480x800`, `g_real=800x450`, angle 90, scale 0.625.
  Open question: the app's LCD surface is 480x800 while `change_output.sh`
  leaves fb0 at 720x1280; confirm the exact mode the stock menu/astro run at
  and what `-o lcd` changes in `astro`.

## 5. Delivery options

(a) **Stick overlay (recommended).** Boot the stock `nandd` rootfs, but use a
stick-provided overlay/bind mount to shadow `/usr/astro/astro` with a small
dispatcher, add VF2 assets and a `title.dat` entry, and leave NAND untouched.
Without the stick the stock unit boots exactly as before. Risk: must preserve
the stock menu's assumptions (argv, fd, cwd, display mode) and must keep the
overlay writable/backed correctly across the stock read-only rootfs.

(b) **Write `nandd`.** Add the dispatcher/assets/`title.dat` into the NAND
rootfs. Simpler runtime path, but irreversible without a backup and easy to
brick; also conflicts with the requirement to leave NAND untouched.

Recommendation: (a), a stick overlay that adds the entry and shadows only the
game binary, with a reversible `title.dat`/asset overlay.

## 6. Frontend work needed

- Accept and ignore/handle `-b <rom>`, `-o lcd|hdmi`, `-d <fd>`, `-e <n>`,
  `-w <n>`; unknown stock options must not abort.
- Keep the `-d` fd open if possible; do not close the menu's socket. Ignoring
  the pause protocol is acceptable for the first cut.
- Run from `/usr/astro`; resolve VF2 assets relative to that cwd or an explicit
  path.
- Exit status 0 on quit; the stock menu's `SIGCHLD` path then returns to the
  menu. Do not call `poweroff` from the game.
- Exit on value-0 power release as well as ESC; current `controls::poll` only
  checks `active(KEY_ESC)||active(KEY_POWER)` and misses the release.
- Match the stock display mode: 480x800 LCD surface with the stock scaler/
  rotation, and 1280x720 for HDMI if `-o hdmi` is passed. Do not change fb0
  from the frontend.
- Keep volume/brightness handling in the menu/disptrans path; do not fight the
  menu's audio setup.

## 7. Findings added after the first write-up

- `/etc/fstab` (nandd): `/dev/root / auto ro,noatime`; `LABEL=savedata
  /usr/games/save`; `LABEL=boot /boot auto ro`; `LABEL=UDISK /mnt/UDISK`.
  `/usr/astro/savedata` is a symlink to `../games/save`.
- Stock glibc is 2.29 (`/lib/libc-2.29.so`); the archived VF2 runtime is glibc
  2.36. The frontend must run through its bundled `ld-linux-armhf.so.3` and
  take `libMali`/`libasound` from the stock `/usr/lib`/`/lib`.
- Power during gameplay: `SdlGame::run` (`/usr/astro/astromenu` `0xe7fc`)
  calls `KeyManager::UpdatePowerOffOnly` at `0xe940` and leaves the run loop.
  `SdlGame::stop` (`0xd550`) is the only holder of the `/sbin/poweroff`
  string. So the stock menu powers the console off on the switch; VF2 must not
  own the switch and must not call poweroff.
- The stock menu's pause IPC is menu-driven: `astrocmd_send_pause` (`0xccf8`)
  writes `0x00`; `astrocmd_recv_pause` (`0xcd3c`) polls 10 s and is true on a
  `0x00` reply; reset/save/load write `0x01`/`0x02|slot<<4`/`0x03|slot<<4`;
  `astrocmd_exit` (`0xd02c`) is called with mode 1 at `0xe000` and mode 0 at
  `0xf7e0`. The `astro`-side exit-byte encoding is still undecoded (stripped).
- Artwork names: `images/game_details_hi_%03d_%d.png` (`_1`..`_3`),
  `images/new_game_%03d.png`, `images/lang/%d/game_details_low_%03d.png`,
  `images/lang/%d/game_overview_%03d.png`, `sounds/gamebgm_%03d.wav`
  (optional). `images/lang` has 0..3. `no_01..no_50.png` are the 50 plates;
  `no_data_bg.png` is the 51st `no_*.png` match.
- There is no 15-char line limit: the `>15` branch at `0x1576c` is the normal
  `std::string` heap path. The parser's string compare at `0x1557e` is against
  an empty string, so it skips blank lines (the trailing line in `title.dat`).
- Boot chain (project files, not nandd): `tools/acm/acm-diag-init.sh` mounts
  `/dev/sda1` at `/boot_root`, falls back to `switch_root /dev/nandd` if
  absent, otherwise mounts a 256 MiB tmpfs, the `boot/batocera` squashfs as
  overlay lower, and `switch_root`s. `tools/acm/USB-BOOT.md` documents the
  nandb bootcmd / nandc uRamdisk. The no-stick factory menu was confirmed on
  hardware.
- Option A design now in `tools/acm/LAUNCHER-INTEGRATION.md`: overlay nandd
  (`ro,noload`) with the existing tmpfs as upper, add dispatcher/title.dat/art,
  bind stock `astro` aside as `astro.real`, bind the FAT at `/mnt/vf2`, and
  `switch_root` to `/sbin/init`. Overlay a root-less `/etc/fstab` so stock
  `mount -a` cannot restack `/dev/root` over `/`.

## Resolved questions

- Stock LCD mode: `common.env`/`change_output.sh` set fb `720x1280` + scaler
  `480x800`; `WindowInit` uses view `480x800`, real `800x450`, angle 90,
  scale 0.625. The archived VF2 run used a 480x800 surface at rotate 270.
- The stock overlay can shadow `/usr/astro/astro` and `title.dat` from the
  stick: the boot chain already mounts a tmpfs overlay over the stick squashfs,
  and option A extends the same mechanism to nandd.

## Open questions

- Whether the 3.4 kernel's overlayfs form used by the outer init actually
  succeeded on this unit (check `/boot/acm-diag.log` for `overlayfs mount
  rc=0`).
- Whether the vfat stick is mounted `exec` (needed to run the bundled loader
  in place).
- Exact `astro`-side pause/exit byte encoding, if the stock pause overlay is
  implemented.

## Implementation note (December 7, 2026)

Phase 1 is implemented on the stick; no NAND or nandc change. The details,
build recipe, expected `vf2-boot.log`, and on-device test are in
`tools/acm/STOCK-MENU-OVERLAY.md`.

- `tools/acm/usb-boot/init` now selects a stock-overlay branch by default and
  keeps the old standalone branch behind `boot/vf2-standalone`.
- `tools/acm/usb-boot/switchroot.c` is a static helper because busybox
  `switch_root` rejects an overlayfs current root; it does `MS_MOVE`, then
  `chroot`, then execs `/sbin/init`.
- `tools/acm/usb-boot/stock/astro` is the dispatcher; it matches `-b VF2`,
  logs launches to `/run`, writes the first launch to the stick once, and
  execs the bundled loader with `VF2_STOCK_HOST=1`.
- The stock `/dev/root` fstab line is kept but marked `noauto`, and `/fastboot`
  is created so `checkroot.sh` does not fsck the overlay or drop to sulogin.
- The dispatcher is bound over the 75 MB stock `astro` instead of copied, so
  the tmpfs upper does not copy the whole binary on write.
- Art is 20 placeholder PNGs (including the per-language title banner and
  control panel that the menu formats with `%02d`/`%03d`).
- The frontend keeps the stock `-d` fd open, skips the mixer under
  `VF2_STOCK_HOST`, logs fb0 read-only, and exits 0 on a 2 s F1+F2 hold.
