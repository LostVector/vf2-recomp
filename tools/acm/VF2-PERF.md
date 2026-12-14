# Virtua Fighter 2 on the Astro City Mini

The VF2 candidate uses fresh Cortex-A7 profile-guided builds, the stock 4x
MSAA setup and detached SCSP speaker audio. The release decision accepts the
measured performance improvement with the strict late-frame gates still open.

## Changes

- VF2 collapses the second texture-uploader timer loop at `0x4cd30` after
  matching its guest instruction sequence. The older `0x4cb7c` match remains.
- The scheduler can skip an inert pass at the same timer head when no
  suspension change is pending and every non-deferred clock is short of a
  cycle at that deadline.
- The candidate enables packed atlas snapshot decode through
  `VF2_ATLAS_SNAPSHOT_DECODE=1`.
- An independent guardian saves the MBUS MAPR word, sets CPU-priority bit 0
  at launch, then restores and verifies the saved word when the game exits
  or the lease expires.
- The simulation thread starts with an affinity mask of `0xe` (CPUs 1–3).
  The launcher applies it in the pthread creation attributes and verifies
  the inherited mask. Rendering, Mali, geometry, row-pool and sound retain
  their existing scheduling priorities.
- The candidate launcher exposes 60 Hz with swap interval 1 and 57.52 Hz
  with the soft-lock pacer at interval 0. For the latter, an independent
  LCD guardian applies the temporary timing at startup and restores the
  saved registers on exit or lease expiry.
- The runtime watchdog checks 1344 MHz at 1.46 V. It stops the game at 74 °C
  or on lease expiry and verifies restoration to 1200 MHz at 1.32 V.

## Mini measurements

The candidate soft-lock results are means across the three 3,000-present
checkpoint runs for each fixture. Simulation p99 is the worst of those
three runs. The other FPS columns each represent one full replay at the
named stock clock or candidate presentation. Stock 1344 uses the
archived stock frontend under the 1344 MHz thermal policy.

| Fixture | Stock 1200 FPS | Stock 1344 FPS | Candidate soft FPS | Soft moderate / severe | Soft sim p99 ms | Candidate 60/I1 FPS | Soft peak C |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 0 | 56.077 | 57.371 | 57.359 | 28.00 / 3.00 | 16.755 | 57.262 | 71 |
| 1 | 56.599 | 57.372 | 57.364 | 31.33 / 6.00 | 16.877 | 57.250 | 71 |
| 2 | 55.557 | 57.363 | 57.383 | 27.67 / 5.67 | 17.403 | 57.257 | 72 |
| 3 | 56.134 | 57.371 | 57.363 | 32.67 / 6.00 | 16.599 | 57.024 | 71 |
| 4 | 55.828 | 57.126 | 57.363 | 16.67 / 7.00 | 17.271 | 57.250 | 73 |
| 5 | 54.602 | 57.367 | 57.359 | 21.00 / 4.33 | 17.402 | 57.371 | 72 |
| 6 | 54.192 | 55.016 | 55.951 | 41.00 / 13.67 | 17.379 | 55.845 | 73 |
| 7 | 53.637 | 56.036 | 56.900 | 17.00 / 12.33 | 17.362 | 56.617 | 73 |
| Dural | 52.550 | 55.458 | 56.344 | 28.33 / 18.67 | 17.744 | 56.668 | 73 |

Soft-lock FPS rose by 0.76 to 3.79 across the nine stock 1200 MHz comparisons.
At the same 1344 MHz clock, the difference ranged from -0.01 to +0.93 FPS.
The clock-matched comparison includes a change in presentation and candidate setup.

Each comparison below reports one cadence replay. Gap counts use the
same absolute interval thresholds. XRUNs are application/kernel counts.
A dash indicates that the replay did not record that measurement.

| Fixture | 60/I1 gaps moderate/severe | 60/I1 sim p99 ms | 60/I1 XRUNs | 60/I1 peak °C | Stock 1200 gaps moderate/severe | Stock 1200 XRUNs | Stock 1344 gaps moderate/severe | Stock 1344 XRUNs | Stock 1344 peak °C |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 0 | 27/15 | 16.753 | 0/0 | 69 | 17/8 | 0/- | 14/10 | 0/0 | 69 |
| 1 | 39/11 | 16.836 | 0/0 | 71 | 15/5 | 0/- | 15/6 | 0/0 | 69 |
| 2 | 24/14 | 17.452 | 0/0 | 72 | 25/9 | 0/- | 10/6 | 0/0 | 70 |
| 3 | 49/32 | 16.667 | 0/0 | 70 | 19/9 | 0/- | 21/13 | 0/0 | 69 |
| 4 | 26/14 | 17.425 | 0/0 | 72 | 13/7 | 0/- | 17/10 | 0/0 | 71 |
| 5 | 19/7 | 17.374 | 0/0 | 72 | 11/6 | 0/- | 12/5 | 0/0 | 70 |
| 6 | 22/10 | 17.366 | 0/0 | 73 | 72/9 | 0/- | 107/15 | 0/0 | 71 |
| 7 | 14/13 | 17.242 | 0/0 | 72 | 44/11 | 0/- | 27/15 | 0/0 | 71 |
| Dural | 16/9 | 17.685 | 0/0 | 72 | 22/11 | 0/- | 13/10 | 0/0 | 69 |

Stock CPU estimates measure time between presents. Candidate simulation
p99 uses the simulation thread's clock.

| Fixture | Stock 1200 CPU estimate p99 ms | Stock 1344 CPU estimate p99 ms | Candidate latency p50/p99 ms | Stock 1200 latency p50/p99 ms | Exact states and TGP | 1x bytes | 4x spread | Soft app / kernel XRUNs |
| --- | ---: | ---: | ---: | ---: | --- | --- | --- | ---: |
| 0 | 19.102 | 18.210 | 45.87/56.87 | 45.93/51.72 | pass | pass | pass | 0/0 |
| 1 | 19.333 | 18.213 | 46.65/56.30 | 46.90/50.40 | pass | pass | fail | 0/0 |
| 2 | 19.605 | 18.339 | 49.21/57.74 | 50.12/58.80 | pass | pass | fail | 0/0 |
| 3 | 19.953 | 18.206 | 44.87/53.63 | 44.90/53.36 | pass | pass | fail | 0/0 |
| 4 | 19.255 | 18.668 | 50.26/58.54 | 50.78/54.18 | pass | pass | fail | 0/0 |
| 5 | 19.437 | 18.536 | 47.37/55.96 | 47.99/53.12 | pass | pass | fail | 0/0 |
| 6 | 24.713 | 23.688 | 55.18/62.33 | 54.14/59.84 | pass | pass | fail | 0/0 |
| 7 | 18.989 | 18.584 | 56.47/62.93 | 57.83/64.20 | pass | pass | pass | 0/0 |
| Dural | 19.827 | 18.701 | 54.38/63.17 | 54.64/59.95 | pass | fail | fail | 0/0 |

The strict target is at most five moderate and one severe gap per run on
average, at least 57.3 FPS, simulation CPU p99 at most 17.0 ms and zero
audio underruns. Latency requires the stock p50 and allows one tick
above the stock p99. The table below lists measured misses and
items that the measurements leave unverified.

| Fixture | Measured misses | Unverified items |
| --- | --- | --- |
| 0 | moderate gaps, severe gaps | zero dropped visible-change frames |
| 1 | moderate gaps, severe gaps, 4x repeat spread | zero dropped visible-change frames |
| 2 | moderate gaps, severe gaps, simulation p99, 4x repeat spread | zero dropped visible-change frames |
| 3 | moderate gaps, severe gaps, 4x repeat spread | zero dropped visible-change frames |
| 4 | moderate gaps, severe gaps, simulation p99, 4x repeat spread | zero dropped visible-change frames |
| 5 | moderate gaps, severe gaps, simulation p99, 4x repeat spread | zero dropped visible-change frames |
| 6 | FPS, moderate gaps, severe gaps, simulation p99, latency, 4x repeat spread | zero dropped visible-change frames |
| 7 | FPS, moderate gaps, severe gaps, simulation p99 | zero dropped visible-change frames |
| Dural | FPS, moderate gaps, severe gaps, simulation p99, 4x repeat spread, 1x byte identity | zero dropped visible-change frames |

The R294 4x comparison uses 3–15 stock-versus-stock pairs per fixture from
the same stock binary. The pool includes 1200 and 1344 MHz stock replays.
Stages 0 and 7 fall inside the pooled pixel-count and maximum-channel-delta
limits. Stages 1–6 and Dural exceed at least one limit. After inspecting
the enlarged captures, the release supervisor accepted the 4x differences
as GPU variation. The reviewed crops showed sparse localized changes
without a coherent shift or rendering artifact.

The original Dural 1x PNG differs from stock by six decoded RGB pixels at
x=344–346 and y=144–145. Two repeats of the measured candidate matched
stock byte for byte at the same capture frame. The core, geometry and TGP
signatures match in all runs.

At guest frame 5103, the matching and differing captures had byte-identical
VF2 inputs to GL in the trace. All 12 draw calls, submitted vertex data in
index order, recorded state and texture bindings, and 1,921 tracked
texture-subimage uploads matched, including the 13 atlas tile regions
sampled near the spot. The differing Mali render retained draw 6's color
at canvas texel (50, 276). In the matching render, draw 7 replaced it.
The texel center is 0.0038 canvas pixels from the edge of triangle 140
in draw 7, using zero-based draw and triangle numbers. Bilinear upscale
spread the one-texel difference over six display pixels.

The release supervisor accepted the spot as GPU/driver edge-coverage
variation. Timing changes affected whether it appeared with the same
VF2 GL input. The original byte-identity miss remains in the table.

In Stage 6, the 60 Hz/interval-1 input-to-GPU-completion latency was
55.104 ms p50 and 61.569 ms p99. The soft-lock result was 55.181 ms p50
and 62.334 ms p99. Stock at 1200 MHz measured 54.145 ms p50 and 59.839 ms
p99. Both candidate modes exceed the stock median. Each p99 falls within
one tick of the stock p99 at its presentation rate.

The first soft-lock capture in each fixture showed the intended arena
and active combat. The native frontend reached the attract sequence
and test menu in offline smoke tests. Cabinet EEPROM persistence
across launches remains unqualified. A fresh PGO rebuild produced a
different digest from the measured frontend. The staged frontend
uses the measured binary.

Measured frontend SHA-256:

`0ce17a28d07538f6955199e2dea08b0fb3540b5b29ef097b588e5f24714eae32`


Application FPS uses successful swap intervals. The moderate column counts
gaps over 4.35 ms late, including the severe gaps over 8.69 ms late.
The stock release at 1200 MHz is the input-to-GPU-completion latency reference. Calibration and
latency instrumentation run separately from the scored cadence passes.
Capture comparisons use the same combat checkpoint without a pixel shift.
A successful application swap and the estimated LCD scanout are reported
separately. The passive latch model estimates coalesced requests. It
cannot identify which coalesced frames changed visible pixels.

## Experiments left out

| Trial | Finding |
| --- | --- |
| R256 TGP batching | Both Dural pairs took about 0.29–0.30 ms more simulation CPU per frame. Stage 6 also regressed. |
| R264/R268 atlas rotation and idle-spare synchronization | Texture replays became cheaper at some targeted frames, while overall cadence gains failed to repeat. The R264 4x difference exceeded control spread despite an exact 1x pair. |
| R275 hard vblank lock | The synchronous wait reduced coalescing and added severe stalls. Stage 3 reached 73 severe gaps and Dural reached 632 in the first locked runs. |
| R284 1x MSAA screen | The simulation CPU p99 difference changed direction across the two adjacent comparisons. The release uses 4x. |
| R290 full RMP | RMP launches started with simulation away from CPU 0, leaving rescue of a CPU-0 launch untested. Clean controls had fewer severe gaps. R291 selected the creation-time affinity intervention alone. |

## Build

Use the ARM hard-float toolchain, stock Mali and ALSA libraries, and zlib
described in [README.md](README.md). Generate the VF2 TGP includes under
`build/gen` from the owner's ROM. Keep ROMs, generated TGP data, checkpoints,
profiles and binaries in ignored build or input directories.

~~~sh
sh tools/acm/vf2-candidate/build-profile.sh generate
~~~

Stage the instrumented frontend in a RAM development session using the
stock rendering and detached-speaker configuration. Run the Stage 0,
Stage 3, Stage 6 and Dural combat fixtures separately, each for 3,000
presented ticks. Enable packed snapshot decode for the training runs.
After each run exits, copy the five `.gcda` files from the profile
directory on the Mini to a per-fixture PC directory, CRC-check the
copies and clear the temporary Mini profile files before the next run.

~~~sh
arm-linux-gnueabihf-gcov-tool merge build/acm/training/stage-0 build/acm/training/stage-3 -o build/acm/training/merge-a
arm-linux-gnueabihf-gcov-tool merge build/acm/training/stage-6 build/acm/training/dural -o build/acm/training/merge-b
arm-linux-gnueabihf-gcov-tool merge build/acm/training/merge-a build/acm/training/merge-b -o build/acm/vf2-candidate-profiles
sh tools/acm/vf2-candidate/build-profile.sh use
sh tools/acm/vf2-candidate/build-helpers.sh build/acm/vf2-candidate-payload
~~~

The profile-use frontend and SHA-256 are under
`build/acm/vf2-candidate-use/bin`. The helper build produces the ARM
guardians, pacer, affinity helper and launcher. Build layout and profile
changes can change the binary digest. The measurement manifest identifies
the exact frontend used for the release benchmarks.

## RAM staging and rollback

Keep the shared runtime and ALSA configuration in `/run/vf2`. Place the
candidate helpers, launcher, profile script, measured frontend as `vf2`,
and the stock VF2 `env.sh` in `/run/vf2/candidate`. Stage
`run-stock-1200`, the archived stock frontend as `vf2`, and its stock
`env.sh` in `/run/vf2/stock-1200`. Use the owner's ROM path through
`ROM`. Keep the game ZIP out of the staging payload.

Choose the presentation explicitly for a candidate launch:

~~~sh
VF2_PRESENTATION=60 ROM="$OWNED_VF2_ROM" /run/vf2/candidate/run-vf2
VF2_PRESENTATION=57.52 ROM="$OWNED_VF2_ROM" /run/vf2/candidate/run-vf2
~~~

To roll back, exit the candidate, wait for the clock and register
restoration receipts, and launch the archived stock binary:

~~~sh
ROM="$OWNED_VF2_ROM" /run/vf2/stock-1200/run-stock-1200
~~~

The staging paths are separate from the menu's launch configuration.
A power cycle clears RAM staging. Candidate and rollback launchers
open the specified ROM directly. Candidate launch receipts stay in the
`/run/vf2/candidate-job.*` directory printed at startup. Keep benchmark ROM
copies, checkpoints and captures on the PC after the active run.
