# VF2 candidate on the Astro City Mini

Build the ARM helpers with `sh build-helpers.sh <staging-dir>`. Stage them in
`/run/vf2/candidate` with the measured PGO frontend as `vf2` and the stock VF2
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

The release launcher sets the clock watchdog and MBUS guardian's
`oom_score_adj` to `-1000` after starting them. The LCD guardian sets its
own score before programming the display. If the kernel refuses a score
change, the launcher or guardian logs the failure and continues. The
game's OOM score, priorities, and CPU affinity are controlled as before.

On the RAM-booted Mini, `/run/vf2/run-interactive` selects the staged
57.52 Hz candidate. The R301 staging keeps the prior 57.52 Hz launcher
available at `/run/vf2/run-interactive-pre-r301`. The stock 1200 MHz
rollback is also available. The candidate launcher is separate from the
existing menu entry.

The release launcher uses no trace files. The LCD helper also supports
the qualification harness. Set both R270_PRESENT_CSV and R270_IOCTL_CSV
to collect swap and framebuffer timings, and set R270_EXPECTED_PRESENTS
for a finite trace. R270_PRESENT_CSV also enables diagnostic input
isolation. The interactive launcher clears both trace paths before play.

The clock watcher writes its sampled clock, voltage, temperature and kernel
receipts under the launch RAM directory. The two register guardians expose
a read-only verify command. The VF2 launcher supplies the lease and records
the saved and restored words for each run. See [VF2 performance](../VF2-PERF.md)
for training, staging and the stock 1200 MHz rollback.
