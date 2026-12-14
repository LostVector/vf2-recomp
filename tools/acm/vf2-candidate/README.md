# VF2 candidate on the Astro City Mini

Build the ARM helpers with `sh build-helpers.sh <staging-dir>`. Stage them in
`/run/vf2/candidate` with the qualified PGO frontend as `vf2` and the stock VF2
environment as `env.sh`. The existing stock runtime must supply
`/run/vf2/lib` and `/run/vf2/asound.conf`. The launcher reads the ROM at
`/boot/roms/vf2.zip` by default. Use `ROM` for a different ROM path.

Select a presentation explicitly with `VF2_PRESENTATION=60` (60 Hz, interval
1) or `VF2_PRESENTATION=57.52` (LCD retiming with scanline-based pacing and
interval 0). Both modes enable packed atlas decode, create the simulation thread on CPUs 1–3, and use the stock detached
speaker path. The shell prints the RAM directory containing the clock, LCD,
and MBUS receipts.

The independent clock watchdog verifies 1344 MHz at 1.46 V during the
session. It restores 1200 MHz at 1.32 V on exit, lease expiry or at 74 C.
The MBUS guardian saves the stock priority word before setting CPU priority
bit 0. It restores and verifies that saved word when the game exits or its
lease expires. For the optional LCD mode, a separate guardian restores the
original LCD timing and verifies the display registers.

Keep the stock 1200 MHz launcher available as rollback. The candidate
launcher is separate from the existing menu entry.
