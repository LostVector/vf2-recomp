# Daytona on the Astro City Mini

The release reduces scheduler stalls and render preparation work while
preserving simulation, audio and rendered pixels. It adds bounded i960
and TGP work, faster sound and cabinet paths, indexed mip-chain drawing,
and deferred atlas decoding. RMP runs render and two row workers at
FIFO 1, the two Mali helpers at FIFO 2, simulation at FIFO 5 on CPUs
1-3, and audio at FIFO 10 on CPU 3. Geometry remains SCHED_OTHER. The
policy activates after startup and uses the single-slot GPU fence.

## Measured release

R231a measured 1200 MHz and R224 measured 1344 MHz. Each value is the
mean of three capture-free status runs per course and build. The interval counts
measure excess over the 17.384 ms arcade cadence, and the severe column
is included in the moderate column. Separate matched runs measured
evdev p50/p99 at each clock.

| Course | Build | FPS | >4.35 ms | >8.69 ms | XRUNs | Evdev p50/p99 ms |
|---|---|---:|---:|---:|---:|---:|
| Beginner | Batch 9, 1200 MHz | 57.336 | 10.00 | 1.67 | 1.67 | 44.034/58.950 |
| Beginner | RMP, 1200 MHz | 57.449 | 0.00 | 0.00 | 0.00 | 43.000/56.489 |
| Beginner | Batch 9, 1344 MHz | 57.455 | 16.33 | 0.33 | 0.67 | 42.918/57.262 |
| Beginner | RMP, 1344 MHz | 57.447 | 4.67 | 1.67 | 0.67 | 42.042/54.868 |
| Intermediate | Batch 9, 1200 MHz | 57.533 | 11.33 | 0.67 | 0.67 | 45.707/56.948 |
| Intermediate | RMP, 1200 MHz | 57.533 | 8.00 | 0.00 | 0.00 | 43.971/53.643 |
| Intermediate | Batch 9, 1344 MHz | 57.534 | 21.00 | 1.00 | 0.00 | 44.233/54.175 |
| Intermediate | RMP, 1344 MHz | 57.532 | 8.67 | 0.00 | 0.00 | 42.618/51.945 |
| Expert | Batch 9, 1200 MHz | 57.039 | 20.33 | 0.67 | 4.33 | 47.364/62.695 |
| Expert | RMP, 1200 MHz | 57.196 | 11.00 | 0.33 | 2.33 | 45.834/59.623 |
| Expert | Batch 9, 1344 MHz | 57.226 | 19.67 | 0.33 | 2.33 | 45.735/59.675 |
| Expert | RMP, 1344 MHz | 57.366 | 6.00 | 0.00 | 1.00 | 44.336/57.312 |

All qualification races delivered their visible ticks and all 26
reference images matched without a pixel shift. Expert still exceeds the
strict limit of one moderate miss per race. The five severe Beginner
misses at 1344 MHz occurred in one of the three runs.

## Curated build check

The fresh profile-use build matched all 26 captures, the Expert state,
geometry, projected stream and timed MIDI endpoints, and the eight-task
RMP policy. VF2 attract and scripted versus matched fork/main pixels
and state payloads on the Mini.

At 1344 MHz, three capture-free Expert runs delivered 57.277 FPS on
average, with 8.67 moderate gaps (6, 8 and 12), zero severe gaps, and
2.00 race audio underruns. The mean moderate count exceeded the R224
acceptance range of 5-7. It falls within the 6-10 moderate gaps
observed across earlier runs with the RMP policy, including R220's 8
and 10, R222b's 6 and 9, and R224's three runs at 6. The existing
RMP release remains the Mini's interactive default.

## VF2 review check

The branch retains fork/main's opt-in profiled DSP regions and cached
entry, fixed-scalar i960 emitter, ROM compaction, 4x MSAA and stock sound
paths. Four paced 600-frame Stage 10 replays at 1200 MHz used the stock
package environment with the sound board held. Core and geometry hashes
matched. Delivered FPS averaged 52.933 on fork/main and 52.484 on the
curated branch, leaving the VF2 performance gate open. The full preset
with detached audio exceeded the RAM available on the development boot
before frame timing began.

The follow-up bisect isolated excess CPU in packet and material
preparation. Gating the Daytona texture-span and clipping variants
returned the VF2 worker CPU to fork/main's range. The subsequent ABBA
averaged 52.779 FPS on fork/main and 52.271 FPS on the gated branch.
The VF2 performance gate remains open.

Stage 10 simulation-only profiles measured an extra 0.370 ms per tick
spread across FIFO reads, i960 dispatch, and the scheduler. Rebuilding
the same fork/main source with `-falign-functions=32` alone added
0.326 ms per tick, showing that code layout can produce a gap of this size.

## Build

Use the ARM prerequisites in [README.md](README.md), including the
Mini's runtime libraries and an ARM hard-float toolchain. ROM, checkpoint,
microcode, profile and binary inputs belong in ignored directories.
The AOT target reads the generated includes from build/daytona/gen
or the directory selected by DAYTONA_TGP_GEN.

To generate those includes, build daytona-acm and daytona-tgp-dump
with build-frontend-arm.sh. Save a Daytona checkpoint after the game
initializes the TGP, with no detached audio. Run daytona-tgp-dump with
dump-tgp, the owned ROM ZIP, that checkpoint and an output binary. Run
generate-tgp.py with the resulting 4096-word binary and
build/daytona/gen/vf2_tgp.inc as the arguments.

~~~sh
sh tools/acm/build-frontend-arm.sh daytona-acm-tgp
sh tools/acm/build-pgo-daytona.sh generate
python tools/acm/train-daytona-pgo.py expert --rom roms/daytona.zip
sh tools/acm/merge-pgo-daytona.sh expert
sh tools/acm/build-pgo-daytona.sh use
~~~

Train on a RAM development session with the runtime staged. The trainer
uses a scratch launcher with an 8 MiB atlas to fit the instrumented
binary in memory. Qualify the resulting build with the 16 MiB release
atlas. Beginner and Intermediate can also be trained, one at a time, and merged
with Expert. Generation and profile use have separate object trees.
The staged release binary 38a2c159 was assembled from several profiled
object groups. Clean retraining can change its checksum. The Expert
reference timed MIDI fingerprint is a38490af313d5261 with
DAYTONA_VERIFY_MIDI=1.

## Offline cabinet selector gate

Run [check-daytona-release.py](check-daytona-release.py) on the exact ARM release
binary before staging it. Supply the owned Daytona ROM, the release
`daytona.env`, the ARM loader and the colon-separated ARM runtime and stock
library paths. The harness uses QEMU user mode with a synthetic evdev device
and writes its logs, NVRAM and checkpoints to a fresh PC directory.

~~~sh
python3 tools/acm/check-daytona-release.py build/daytona/selector-gate \
  --binary build/daytona/arm-bin/daytona-acm-tgp --rom roms/daytona.zip \
  --loader "$ACM_RUNTIME/ld-linux-armhf.so.3" \
  --libraries "$ACM_RUNTIME:$ACM_STOCK_LIBS" --daytona-env "$DAYTONA_ENV"
~~~

The gate tests early and late credits from attract mode. It checks guest
cursor movement in both directions, confirms all three courses with both
transmissions through guest checkpoints, and verifies the held-entry and
48/24-tick repeat cases. Use a fresh output directory for each candidate.

## RAM deployment

Stage the [qualified launchers](daytona-release/) as executable files in
/run/daytona. Keep Batch 9 at daytona-acm and put RMP at rmp/daytona-acm.
Put run-candidate in rmp and link rmp/daytona.zip to the owned Daytona ZIP
in the parent directory. Use run-game-base for the trial directory.
Copy run-interactive-rmp-1344 to run-interactive to select it as the
default. The runtime and ALSA configuration are in /run/vf2.

The default requests 1344 MHz at runtime, verifies the 1460 mV rail,
and stops at 74 C. Exit restores 1200 MHz and 1320 mV. Keep
run-interactive-1200 and run-interactive-1344-batch9 for rollback.
R113 and Batch 8 can be staged with their original launchers and ROM
links. On the idle Mini, restore Batch 9 at 1344 MHz with:

~~~sh
/stock/bin/busybox cp -p /run/daytona/run-interactive-1344-batch9 /run/daytona/run-interactive.rollback &&
    /stock/bin/busybox mv -f /run/daytona/run-interactive.rollback /run/daytona/run-interactive
~~~

A power cycle clears the RAM release. Keep ROMs and benchmark artifacts
on the PC. Use --release-rom only with a disposable copy.

## Closed experiments

- Two render-target slots lowered fence wait but failed repeatable cadence qualification.
- Texture preload reduced upload bursts but changed pixels and missed the cadence gate.
- Additional clip bounds and UV quotient reuse left the recurring Expert misses in place.
- Opaque ordering was pixel-exact but lowered delivered FPS in the 1344 MHz crossover.
- Overlapping geometry prep was byte-exact but increased normal-queue misses and audio underruns.
- Mali ran at 384 MHz. The rare severe drains did not recur in the IRQ windows, leaving the GPU versus queue and notification split unresolved.
