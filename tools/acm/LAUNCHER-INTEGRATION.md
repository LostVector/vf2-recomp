# VF2 as an entry in the stock Aster City Mini launcher

Status: **implemented as a stick-only overlay; on-device verification pending.**
See [STOCK-MENU-OVERLAY.md](STOCK-MENU-OVERLAY.md) for the implementation,
build recipe, boot log, and test plan. This document remains the research
record that the implementation follows.

Source of truth: the untouched stock rootfs backup
`C:/Users/rkuo/Downloads/astro-city-mini-tools/backups/20261116-164406/nandd.img`.
It is a raw ext4 image (no partition table) and was extracted offline with
`debugfs -R 'rdump / /tmp/root'`. Every path below that starts with `/` is a
path **inside nandd**. The boot chain (nandb env, nandc boot image) is outside
nandd; where a claim depends on it, the source is the project's own verified
note `tools/acm/USB-BOOT.md` and `tools/acm/acm-diag-init.sh` (already used on
this console). No NAND, FEL or Mini action was performed for this report.

---

## 1. How `astromenu` builds the game list and launches a game

### 1.1 The list file

`/usr/astro/datas/title.dat` is 578 bytes and contains 37 entries plus a
trailing blank line. Each line is:

```
listNumber,romID,romName
```

Examples: `1,3,SGS01X-02`, `4,48,SGDSHX-01`, `37,47,SGDDTX-01`.

- `romID` selects the artwork and the per-game data (`%03d` in the filenames).
- `romName` is the ROM code handed to the game (`-b` argument).
- `listNumber` is **not** used for ordering. The menu renumbers entries by
  their position in the file.

### 1.2 The parser

`SceneMenu::createTitleListData()` at `/usr/astro/astromenu` `0x15484`:

1. opens `datas/title.dat` read-only (`fopen`, `0x154b4`–`0x154c0`);
2. reads with `fgets(buf, 256, f)` (`0x154c8`–`0x154d0`);
3. strips the newline (`strchr(buf,'\n')`, `0x154da`–`0x154e6`);
4. splits on `,` with `AstroMenuUtil::split_naive` (`0x1551e`);
5. creates a `GameTitleObject` and inserts it into a
   `std::map<int, GameTitleObject*>` keyed by a sequential counter
   (`0x15634`–`0x157b8`);
6. calls `SetListNumber(counter + 1)`, `SetRomID(<field 2>)`,
   `SetRomName(<field 3>)` (`0x156bc`, `0x1573c` area);
7. increments the counter (`0x15760`).

There is **no** checksum, signature, magic value, file-size check, or fixed
entry count in this parser. It skips empty lines; the trailing blank line is
harmless. Extra fields after the third are ignored for the visible list.

### 1.3 The menu model and the entry limit

- The list is the `std::map` at `SceneMenu+16`; its size is read from
  `SceneMenu+36`.
- `SceneMenu::DrawEx()` at `0x17444` draws a wrapping window of **17**
  entries, starting at the selected key. There is no 32/37/50 constant in the
  draw code.
- `SceneMenu+0x9c` is set to **32** by the constructor (`0x1497c`) and by
  `ChangeSceneInit()` (`0x162d8`, `0x16302`/`0x16310`). `getSelectRomID()`
  (`0x14ea4`) and `getSelectRomName()` (`0x14e30`) use it as the **initial
  selected map key**, not as a maximum. Stock keys are 0..36, so key 32 is
  valid. Adding a 38th entry (key 37) is valid too.
- `/usr/astro/images/no_01.png` … `no_50.png` are 50 slot-number plates
  (24x38 px). `no_data_bg.png` is the 51st match of `no_*.png`. These are
  cosmetic: the parser and drawer never read or enforce them. They do show
  that the UI was designed for up to 50 slots and that two-digit numbers are
  displayed.
- Conclusion: a 38th entry is accepted. It will be numbered 38 and the
  `no_38.png` plate already exists. No list-length bump is needed.

### 1.4 Artwork is keyed by ROM ID, not by slot

The paths come from format strings in `/usr/astro/astromenu`:

| Asset | Path | Per ROM ID |
| --- | --- | --- |
| Hi-res detail (3 images) | `images/game_details_hi_%03d_%d.png` (`_1`..`_3`) | 3 |
| New-game card | `images/new_game_%03d.png` | 1 |
| Low-res detail, per language | `images/lang/%d/game_details_low_%03d.png` | 1 x 4 |
| Overview, per language | `images/lang/%d/game_overview_%03d.png` | 1 x 4 |
| List title banner, per language | `images/lang/%d/title_%02d.png` | 1 x 4 |
| Control panel diagram, per language | `images/lang/%d/control_panel_%03d.png` | 1 x 4 |
| Menu BGM (optional) | `sounds/gamebgm_%03d.wav` | 0 or 1 |

`images/lang/` contains languages `0`, `1`, `2`, `3`.

Stock has 37 title lines but **38** real art sets in ROM IDs 1..49; ROM ID 49
has art but no title entry. That is useful evidence that an art/key set not
listed in `title.dat` is tolerated. Use an unused ID (50) for VF2 so no stock
game's art or data is overwritten.

Representative sizes: `game_details_hi_001_1.png` 150,734 bytes (414x306),
`new_game_001.png` 178,509 bytes (362x282), `no_01.png` 252 bytes.

### 1.5 Launch command

`SystemCallUtil::GameStart_New()` at `/usr/astro/astromenu` `0xf1cc` forks and,
from `/usr/astro`, executes:

```
astro -b <romName> -o <output> -d <socketfd> -e <effect> -w <frame>
```

- `-b` is field 3 of `title.dat`.
- `-o` is `lcd` or `hdmi`, from the menu's display setting
  (`GET_EMUPARAM_OUTPUT`, `0xf024`; `SdlGame::WindowInit`, `0xdd98`).
- `-d` is one end of a `socketpair(AF_UNIX, SOCK_STREAM, 0)` created in
  `SdlGame::executionGame()` at `0xdfd4`; the child closes the other end.
- `-e` / `-w` are display effect/frame values.
- The cwd is `/usr/astro` (`/etc/init.d/gameapp` does `cd /usr/astro &&
  ./astromenu`).
- `astro`'s option string is `hb:w:e:o:a:s:d:z:v` with long options
  `help,rom-name,wallpaper,effect,display,angle,state,socket-fd,freeze,freeze-save`
  (`/usr/astro/astro`, rodata at `0x108ab0`).
- There is no `/usr/astro/roms/` directory in the stock rootfs; the stock
  `astro` carries its data. A replacement frontend must get its ROM path
  explicitly, which the dispatcher below does.

---

## 2. Exiting to the menu, power, volume, display

### 2.1 Normal exit: child exit is enough

- `SdlGame::executionGame()` (`0xdfd4`) installs a `SIGCHLD` handler and
  forks. On child exit it reaches `SdlGame::ForkComeBack()` (`0xe66c`),
  `SceneMenu::changeScene()` and `SystemCallUtil::GameEnd_ToMenu()`.
- `SystemCallUtil::GameEnd_ToMenu()` at `0xf7bc` closes the socket, calls
  `waitpid(pid, ..., 0)` and resets the globals. `astrocmd_exit(fd, 0)` is
  called from this path at `0xf7e0`.
- **A child exiting with status 0 is sufficient** to return to the game list.
  No special exit code or IPC handshake is required.

### 2.2 Optional pause protocol

The menu also speaks a small protocol over the `-d` fd:

- `astrocmd_send_pause(fd)` at `0xccf8` writes a single `0x00` byte.
- `astrocmd_recv_pause(fd)` at `0xcd3c` polls for 10 s and returns true when
  it reads a `0x00` byte.
- `astrocmd_reset(fd)` at `0xcd98` writes `0x01` and waits for the game's
  reply with low nibble 1.
- `astrocmd_save` / `astrocmd_load` at `0xce24` / `0xcebc` write
  `0x02 | slot<<4` / `0x03 | slot<<4`.
- `astrocmd_exit(fd, mode)` at `0xd02c` is called with mode 1 from
  `SdlGame::executionGame` (`0xe000`) and mode 0 from
  `GameEnd_ToMenu` (`0xf7e0`).

The exact game-side encoding of the exit byte is not yet decoded; `astro` is
stripped. This is not needed for the first integration, because the frontend
can exit on its own (section 5). It is needed only if we want the stock pause
overlay (Resume / Save / Load / Exit) to work inside VF2.

### 2.3 Power

- `/etc/init.d/first-startup` runs `button-detection -t 6`. Return 1 starts
  the factory diagnostic, return 2 runs `/usr/bin/astro-shutdown` (which
  shows a message and powers off), anything else starts the game.
- `/usr/local/conf/button-detection.ini` defines the switch as
  `stage1=0x1-0x74-0x0`, i.e. `EV_KEY` / `KEY_POWER` (116) with value 0
  (release), and `ret=2`.
- During play, `SdlGame::run()` (`0xe7fc`) calls
  `KeyManager::UpdatePowerOffOnly()` at `0xe940` and leaves the run loop when
  it reports the switch. The launcher's shutdown path (`SdlGame::stop()` at
  `0xd550`) tears the game down and calls `system("/sbin/poweroff")`; the
  string `/sbin/poweroff` is present in `/usr/astro/astromenu`.
- Therefore, with the stock menu as parent, **the power switch during VF2 will
  power the console off, exactly as it does for a stock game**. The VF2
  frontend must not try to own that switch and must not call `poweroff`.
  (This is why the earlier release-only power-switch build is no longer
  needed; launcher integration replaces it.)
- Shutdown while a game is running is graceful: the menu is the process that
  receives the key and runs the power-off path.

### 2.4 Volume

- `/etc/init.d/gameapp` sets `amixer -c 1 cset name='Lineout volume control'
  40` once at startup and then runs `astromenu`.
- `astromenu` has `Get/SetSpeakerVolume`; `astro` does not touch ALSA mixer
  controls. `/usr/astro` has no volume sysfs strings.
- The frontend must not call `amixer` or change the mixer; leave volume to the
  menu and to the stock boot scripts.

### 2.5 Display

- `/usr/local/bin/common.env` and `/usr/bin/change_output.sh` define:
  - LCD: framebuffer `720x1280`, scaler `480x800`;
  - HDMI: framebuffer `1280x720`, scaler `1280x720`.
- `astromenu` notifies the `disptrans` daemon after window creation
  (`send_mesgTo_switch(3)`, via `libdisptransMsg.so`); it does not write the
  framebuffer itself. `SystemCallUtil::SetDisplayOutput()` is a no-op.
- `SdlGame::WindowInit()` at `0xdd98`:
  - HDMI/default: view `1280x720`, real `1280x720`, angle 0, scale 1.0;
  - LCD: view `480x800`, real `800x450`, angle 90, scale 0.625.
- The archived VF2 run on this unit used a `480x800` EGL surface with
  `--rotate 270`, on a `480x800` framebuffer with the scaler enabled. It
  rendered correctly.
- Contract for the frontend: build the same view the menu builds
  (`480x800` on LCD, `1280x720` on HDMI), rotate 270 for the LCD panel / 0 for
  HDMI, and **do not** write `/sys/class/disp`, `fb0`, or talk to `disptrans`.
  The stock boot/init and the menu own the panel.

### 2.6 Save data

`/usr/astro/savedata` is a symlink to `../games/save`, mounted from
`LABEL=savedata` by `/etc/fstab` at `/usr/games/save`. The menu's save paths
are `/usr/astro/savedata/%s/%04d.bin` and `.png` (keyed by ROM name and slot).
VF2 manages its own saves; the stock save/load commands work only after the
pause protocol is implemented.

---

## 3. Checksums, signatures, hard-coded counts, UI limits

| Possible blocker | Finding | Source |
| --- | --- | --- |
| `title.dat` checksum/signature | none; plain text parser | `/usr/astro/astromenu` `0x15484` |
| Hard-coded 37 | none; counter-keyed map | `0x15484`, `0x15760` |
| Hard-coded 50 | none; 50 plates are cosmetic | `0x17444`; `images/no_*.png` |
| 17-entry draw window | yes, but it wraps; not a cap | `0x17444` |
| `+0x9c = 32` | initial selected key, not a cap | `0x1497c`, `0x162d8`, `0x14ea4` |
| ROM ID range | none; `%03d` formatting | `/usr/astro/astromenu` strings |
| Line length | no fixed 15-char limit; long strings take the normal heap path | `0x1576c` |
| Extra fields | ignored | parser loop `0x15558` |
| Boot signature on the stick squashfs | none; u-boot `fatload`s it | `tools/acm/USB-BOOT.md` |
| License/data check | `datas/AstroTestLicense_2020_0622a.txt` exists but is not read by the list parser | `/usr/astro/datas/` |

The only real constraints are:

1. `title.dat` must stay comma-separated with the ROM ID and ROM name in
   fields 2 and 3; keep the file newline-terminated.
2. The menu must find the art for the chosen `romID`. Supply the full set for
   ID 50 under all four `images/lang/<n>/` directories.
3. Use a `romName` that the dispatcher can recognise and that no stock game
   uses.

---

## 4. Delivery options

### 4.1 Option A — stick overlay over stock nandd (recommended)

Do not modify nandd. The ACM-CFW boot chain already installed on this console
(nandb bootcmd + the nandc uRamdisk) selects the stick when present and falls
back to `/dev/nandd` when it is absent. The no-stick fallback to the factory
menu has already been observed on hardware.

Existing flow (from `tools/acm/acm-diag-init.sh`, verified on this unit):

1. mount `/dev/sda1` at `/boot_root` (30 retries);
2. if missing: `switch_root /dev/nandd /sbin/init` → factory menu;
3. if present: 256 MiB tmpfs at `/overlay_root`, mount the stick's
   `boot/batocera` squashfs as the lower layer, optional `boot/overlay` image
   copied into the upper, `switch_root` to the squashfs.

New flow for option A — keep the same outer boot chain and add a "stock mode"
branch to the squashfs `/init`. This is the research design; the implemented
version differs in three safety details, documented in
[STOCK-MENU-OVERLAY.md](STOCK-MENU-OVERLAY.md): the stock `/dev/root` fstab
line is kept with `noauto` (not removed), `title.dat` is generated at boot
from the stock file (not shipped), and the dispatcher is bind-mounted over
`/usr/astro/astro` (not copied) so the 75 MB stock binary is not copied into
the tmpfs upper.

1. `mount -t ext4 -o ro,noload /dev/nandd /stock` (never mount nandd rw;
   `noload` avoids journal replay).
2. Use the existing 256 MiB tmpfs (visible as `/overlay` inside the squashfs)
   as the overlay upper; `mkdir /overlay/stockupper`.
3. `mount -t overlayfs overlayfs -o
   rw,lowerdir=/stock,upperdir=/overlay/stockupper /newroot`.
4. Populate the upper with the small deltas (all from the stick):
   - `/usr/astro/astro` — dispatcher shell script, `chmod 0755`;
   - `/usr/astro/datas/title.dat` — stock 37 lines + `38,50,VF2`;
   - `/usr/astro/images/` — VF2 art for ROM ID 50;
   - `/etc/fstab` — stock fstab with the `/dev/root /` line removed (see
     risks);
   - empty `/usr/astro/astro.real` and `/mnt/vf2` mount points.
5. Preserve the stock emulator for the other 37 games:
   `mount --bind /stock/usr/astro/astro /newroot/usr/astro/astro.real`.
6. Expose the stick inside the new root:
   `mount --bind /boot /newroot/mnt/vf2` (the outer init has the FAT at
   `/boot` in the squashfs). The ROM is then
   `/mnt/vf2/roms/vf2.zip` and the VF2 runtime is `/mnt/vf2/vf2/...`.
7. Move `/proc`, `/sys`, `/dev` into `/newroot` and
   `exec switch_root /newroot /sbin/init`.

Stock init then runs normally: `first-startup` → `gameapp` → `astromenu` with
the overlay visible. The list contains all stock games plus VF2. Selecting VF2
runs the dispatcher with the stock argv (`-b VF2 -o lcd -d N -e .. -w ..`).
The dispatcher execs the VF2 launcher (same PID, so the menu's `waitpid` still
works) or `astro.real` for every other ROM name.

Dispatcher (sketch):

```sh
#!/bin/sh
rom=
prev=
for a in "$@"; do
    [ "$prev" = "-b" ] && rom=$a
    prev=$a
done
if [ "$rom" = "VF2" ]; then
    exec /mnt/vf2/vf2/run-stock.sh "$@"
fi
exec /usr/astro/astro.real "$@"
```

`run-stock.sh` keeps the archived working invocation, with stock-root paths:

```sh
#!/bin/sh
home=/mnt/vf2/vf2
export ALSA_CONFIG_PATH=$home/asound.conf
. $home/env.sh
export HOME=/tmp
cd /tmp
exec $home/lib/ld-linux-armhf.so.3 \
    --library-path $home/lib:/usr/lib:/lib \
    $home/vf2-acm /mnt/vf2/roms/vf2.zip \
    --rotate 270 --no-sound-board --detached-audio speaker
```

Stick layout (proposed; the runtime is duplicated out of the squashfs so it is
still visible after `switch_root`):

```
/boot/batocera            bridge squashfs (busybox + /init + glibc 2.36)
/boot/vf2/stock/astro     dispatcher
/boot/vf2/stock/title.dat stock 37 lines + "38,50,VF2"
/boot/vf2/stock/images/   VF2 art for romID 050 (all 4 languages)
/boot/vf2/runtime/        vf2-acm + glibc 2.36 + env.sh/asound.conf/loader
/roms/vf2.zip             user-supplied ROM (not in git)
```

Why the runtime must be bundled: stock nandd is glibc **2.29**
(`/lib/libc-2.29.so`), while the archived frontend runtime is glibc **2.36**.
Run the frontend through its own `ld-linux-armhf.so.3` with a library path
that adds the stock `/usr/lib` and `/lib` for `libMali` and `libasound`
(exactly what the archived `run-vf2.sh` does with `/stock/usr/lib`).

Risks and mitigations:

| Risk | Mitigation |
| --- | --- |
| overlayfs unavailable on the 3.4 kernel | The existing boot chain already mounts an overlay over a tmpfs upper; if it fails, fall back to a chroot of nandd (run stock `astromenu` from the current squashfs) or reuse ROM ID 49's existing art for a first proof. |
| stock `mount -a` restacks `/dev/root` over `/` | Overlay a modified `/etc/fstab` with the `/dev/root /` line removed; the other entries (`/proc`, `/dev/pts`, `/run`, `/var/volatile`, `savedata`, `boot`, `UDISK`) stay. |
| ext4 journal replay writes to NAND | Mount `-o ro,noload`; never mount nandd rw. |
| exec from the vfat stick is blocked (`noexec`) | The outer init mounts the FAT with default options; verify on hardware. If blocked, copy the loader + frontend to the tmpfs upper and keep the libraries on the FAT (or copy the small runtime too). |
| stock init remounts `/` ro | Harmless: the overlay already has its deltas in the tmpfs upper; the menu does not need to write `/`. `/usr/games/save` is a separate partition. |
| dispatcher hides the stock emulator | Bind the original to `/usr/astro/astro.real` before overwriting `/usr/astro/astro`; exec it for every non-VF2 ROM name. |
| fd / IPC assumptions | Keep the inherited `-d` fd open; the first cut ignores the pause protocol and exits on its own. |
| menu waits for a stock game's pause behaviour | Not on the normal exit path: child exit → `SIGCHLD` → `GameEnd_ToMenu`. The pause overlay is phase 2. |

### 4.2 Option B — write nandd

Put the dispatcher, `title.dat`, art and runtime directly into the nandd
rootfs (and optionally the stock emulator aside as `astro.real`).

- Simpler at runtime: no overlay, no mount tricks, the stock boot path is
  unchanged.
- But it requires writing the NAND rootfs, which this task explicitly rules
  out; a bad write can brick the unit and there is no factory recovery path
  unless the nandd backup is restored.
- It also silently changes the stock firmware and must be redone after any
  stock update; the current no-stick factory boot would no longer be pristine.
- Not recommended.

### 4.3 Recommendation

Option A. It preserves the existing, hardware-proven boot selection (stick →
overlay, no stick → factory menu), leaves nandd read-only, and confines all
new files to the stick. Option B buys nothing that A cannot do and loses the
reversibility that the supervisor asked for.

---

## 5. Frontend changes to behave like a stock game

The stock menu is the parent and supplies the environment. The dispatcher can
absorb the stock argv, so the C++ frontend does not have to parse `-b/-o/-d/
-e/-w` if we do not want it to. Minimum changes:

1. **A cabinet-reachable quit.** The current stop condition is
   `active(KEY_ESC) || active(KEY_POWER)` (`src/host/acm_main.cpp:217`), but
   the cabinet has no ESC key. The button log shows A(30), B(48), C(46),
   X(45), Y(21), Z(44), F1(59), F2(60), arrows 103/105/106/108. Add a
   deliberate combo (proposal: hold F1+F2 for ~2 s, Start+Coin) that sets
   `stopping` and exits 0. If the stock pause protocol is implemented later,
   the menu's own Exit item supersedes the combo.
2. **Exit status 0, no `poweroff`.** The frontend just returns from `main`
   after teardown. The stock menu's `SIGCHLD` path then returns to the list.
   Never call `poweroff`/`reboot` and never touch `/sbin/poweroff`.
3. **Do not own power.** The stock menu handles `KEY_POWER` value 0 and
   powers the console off. The frontend may leave its existing ESC/POWER
   check, but it will not see value 0 as a press; do not add switch handling.
4. **Do not change display or audio state.** No `fb0`, no
   `/sys/class/disp`, no `disptrans`, no `amixer`, no brightness writes. The
   menu/`gameapp` set the mixer to 40 and the display scripts set
   `720x1280`/`480x800` (LCD) or `1280x720` (HDMI).
5. **Match the menu's view.** Use `480x800` and `--rotate 270` for `-o lcd`;
   `1280x720` and `--rotate 0` for `-o hdmi`. The dispatcher can map `-o` to
   `--rotate`; the archived known-good run is 480x800/270.
6. **Keep the inherited `-d` fd open.** Ignoring it is fine for the first
   cut; closing it or the menu's end breaks the pause/exit protocol. Do not
   `--release-rom`.
7. **Run with the bundled loader.** Stock is glibc 2.29; use the bundled
   glibc 2.36 `ld-linux-armhf.so.3` with `--library-path
   <vf2>/lib:/usr/lib:/lib`, so `libMali.so`/`libasound.so.2` still come from
   the console. Keep `--no-sound-board --detached-audio speaker`, which is the
   configuration that passed on hardware.
8. **Read the ROM from the stick path** provided by the dispatcher
   (`/mnt/vf2/roms/vf2.zip`); do not assume `/usr/astro/roms/`.
9. **Phase 2 (stock pause menu):** read `0x00` on the `-d` fd, pause the
   machine, reply `0x00`, then honour the menu's command bytes (reset `0x01`,
   save `0x02|slot<<4`, load `0x03|slot<<4`, exit). The menu-side functions
   are decoded (`0xccf8`–`0xd088`); the `astro` side still needs a pass.

---

## 6. Verification plan (when hardware work is authorised)

1. Boot with the new stick, no NAND write: stock `LOADING` then the stock
   menu; VF2 appears as entry 38 with its own art.
2. Launch VF2: `astro -b VF2 -o lcd -d N ...` reaches the dispatcher; the
   frontend starts with the stock display mode and audio path.
3. Quit VF2 with the combo: frontend exits 0; the menu returns to the list
   (not a reboot, not a power-off).
4. Power switch during VF2: stock menu powers the unit off cleanly; no stuck
   child.
5. Launch a stock game (e.g., entry 1): dispatcher execs `astro.real`; stock
   game unchanged.
6. Remove the stick and boot: factory menu unchanged (no VF2 entry, no
   overlay).
7. Reboot twice with the stick: the tmpfs upper is fresh each boot; no state
   is expected to leak except the savedata partition.

---

## Appendix — addresses used

`/usr/astro/astromenu`:

- `SceneMenu::createTitleListData` `0x15484`
- `SceneMenu::DrawEx` `0x17444`
- `SceneMenu::getSelectRomID` `0x14ea4`; `getSelectRomName` `0x14e30`
- `SceneMenu` ctor `0x1497c`; `ChangeSceneInit` `0x162d8`
- `SystemCallUtil::GameStart_New` `0xf1cc`
- `SdlGame::executionGame` `0xdfd4`; `ForkComeBack` `0xe66c`
- `SystemCallUtil::GameEnd_ToMenu` `0xf7bc`
- `SdlGame::run` `0xe7fc` (power check `0xe940`)
- `KeyManager::UpdatePowerOffOnly` `0x12760`
- `SdlGame::stop` `0xd550`
- `SdlGame::WindowInit` `0xdd98`
- `GET_EMUPARAM_OUTPUT` `0xf024`
- `astrocmd_send_pause` `0xccf8`; `astrocmd_recv_pause` `0xcd3c`;
  `astrocmd_reset` `0xcd98`; `astrocmd_save` `0xce24`;
  `astrocmd_load` `0xcebc`; `astrocmd_exit` `0xd02c`

`/usr/astro/astro`: getopt string `hb:w:e:o:a:s:d:z:v` at rodata
`0x108ab0`; long options follow at `0x108ae0`.

Stock text files: `/usr/astro/datas/title.dat`,
`/usr/astro/datas/settingsbase.dat`, `/etc/fstab`,
`/etc/init.d/first-startup`, `/etc/init.d/gameapp`,
`/usr/local/conf/button-detection.ini`, `/usr/local/bin/common.env`,
`/usr/bin/change_output.sh`.
