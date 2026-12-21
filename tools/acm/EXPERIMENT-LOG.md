# ACM experiment log

November 27 through December 20, 2026. This backfill groups related iterations whose conclusions share an evidence trail. **VERIFIED** means a measurement receipt, test output, or install readback was examined. **FROM-NOTES** means the result was recovered from an experiment summary, commit description, or Orca conversation. Status applies to the named build or decision at the time. Build paths refer to the Daytona performance worktree unless stated otherwise.

## Current state and what is known to work

- Daytona uses normal cabinet presentation at a fixed 57.52 Hz guest tick, RMP scheduling, and the qualified ordered atlas bank. Keep the [R302 rollback](#daytona-ordered-release) available.
- VF2 uses normal 480 × 800 output with 4× offscreen MSAA and fixed-tick catch-up. Cabinet qualification is bounded by [normal live and Dural results](#vf2-normal-control).
- The installed persistent image and runtime are documented in the [1.400 V NAND configuration](#nand-install) and [voltage-advisory runtime](#voltage-advisory). The later R1b install and the conclusion from the native-framebuffer tests are in [BOOT-SCREEN-FINDINGS.md](BOOT-SCREEN-FINDINGS.md).

## Dead ends — don't retry

- [Daytona LCD soft lock](#daytona-soft-lock) failed its scanout target and reduced application delivery.
- [Daytona MAPR](#daytona-mapr) and [rejected renderer paths](#daytona-rejected) failed repeatability or exactness gates.
- [VF2 DE scaling and third-page scanout](#vf2-scaler) failed eyes-on gameplay. [Phase gates and 16-bit output](#vf2-other-display) stay closed.
- [Boot FRM, PWM and DSI sequencing](#bs9) did not explain sustained flicker. The timed BS10 follow-up favored passive panel settling.
- [Unmodified rebuilt PWM path](#nand-dark) and [install image sizing assumptions](#nand-xz) failed on the stock BSP.

## Daytona performance and release

<a id="daytona-cadence"></a>

### 2026-12-09–10 · Fixed arcade cadence and corrected race gate

**FROM-NOTES · Adopted.** The 5-tick visible race cadence could be authentic or a scheduler artifact. Compared screen/pixel hashes and game clocks with a 57.524160 Hz MAME reference and then reduced the scheduler pass cap. The old cadence was a scheduler artifact. The corrected clock grid is 17.384 ms and new-image lateness is scored against elapsed guest ticks, with repeated images accounted for separately. This separates simulation speed, visible cadence and queueing. Evidence: commits `c5e8d8c`, `1e4e925`; the archived Daytona development log, “Device validation of the pass cap.”

<a id="daytona-adaptive"></a>

### 2026-12-09 · Adaptive draw and Twin color

**FROM-NOTES · Adopted with a fidelity alternative.** Compared CRC `24cb64a6` against the user-approved Twin color CRC `a36470d8` in a 3,000-tick Beginner ABBA, distinguishing repeat from visible drops. Over ticks 1700–2117, the new adaptive build dropped 2–3 of 258 visible updates and logged one underrun. The old Twin build dropped 77–78 visible updates and logged three underruns. Full draw dropped zero visible updates and logged nine underruns in that screen. Work hash matched. Kept the Twin curve and adaptive play policy. Full draw remains useful for exact qualification. Evidence: commit `7da757f`; the archived Daytona development log, “Adaptive-draw real-play qualification” and “Device session.”

<a id="daytona-rejected"></a>

### 2026-12-10 · Core, mip chains and rejected transport paths

**FROM-NOTES · Adopted the exact subset; rejected async Z80, streaming VBO, narrow non-square repeat and R15.** Tested whether moving audio aside or reducing draw state and copy volume bought delivery without changing guest outputs. Native repeat paths were retained for proven opaque and translucent mip chains. Compact40, cooperative FIFO and raw-cycle accounting were carried into the tuned build. Async cabinet Z80 was slower and inexact. Prior VBO tests raised mean time by 0.686 and 1.739 ms. Two-slot render submission failed paired cabinet timing. Evidence: commits `c41e43a`, `11a6519`, `e3cf41a`, `1d6c172`, `f62b39d`, `326f471`, `0f5211c`; the archived Daytona development log, “R15 two-slot submit rejected in ABBA.”

### 2026-12-11 · Corrected Intermediate and Expert replays, CRC 78661451

**VERIFIED · Adopted as qualification fixtures.** Separate Mini visual runs and matched x86 replays confirmed that both courses followed the intended start and progression. Zero wrong-way indicators in 127 sampled x86 images per course. On 3,000 capture-free race ticks, Intermediate delivered 57.312 FPS, 22/3 moderate/severe late intervals and one XRUN. Expert delivered 55.852 FPS, 98/6 and 12 XRUNs. Endpoint hashes matched the paired x86 reference. Evidence: `build/daytona/course-qualified-results/report.md`.

### 2026-12-11 · Batches 2–5, exact sound and renderer work

**VERIFIED · Adopted in successive baselines.** Matched production runs and replay checks tested whether sound ROM spans, quiet-channel/deferred mixing, projection/clip fusion and cached fan data paid for their added complexity. R77 saved 0.942 ms Expert synthesis CPU per tick. Batch 2 moved Expert 55.629 → 56.279 FPS, with long active spans 93.75 → 49.25. Batch 4 CRC `ffcfc5eb` dropped Expert long spans 38 → 27.5. Batch 5 CRC `a0b8f162` dropped 36 → 21 and XRUNs 6.5 → 5 in its own paired comparator. R88 added 0.098 ms synthesis cost and stayed out. These are different controlled comparisons. Evidence: `build/daytona/stock-clock-summary/report.md`, `build/daytona/batch4-results/decision.md`, `build/daytona/batch5-results/confirmation.md`.

### 2026-12-11 · Batches 7–9, atlas decode, reserve pacing and Chain28

**VERIFIED · Adopted as intermediate release baselines.** Tested matched-source PGO, dispatching atlas decode only at sufficient queue depth, bounded audio-aware waits, and compact atlas-chain geometry. R128/Batch 7 launch gains were 4.073–6.620 ms. Batch 8 CRC `d94c6d04` delivered all 3,000 scheduled ticks and all 2,999 new-3D intervals within 54.15 ms per course. Its older Twin latency comparator used the same inputs with a different Expert trajectory, limiting the comparison. Batch 9 CRC `8bd548e5` matched all 26 production captures and ran 57.430/57.534/57.105 delivered FPS on Beginner/Intermediate/Expert at stock CPU clock; moderate misses 6/9/18. Evidence: `build/daytona/batch7-results/status.md`, `build/daytona/batch8-qualification/final-dispatch.md`, `build/daytona/batch9-results/qualification-status.md`.

### 2026-12-11 · Atlas and audio dead ends

**FROM-NOTES · Rejected.** R115 recent-page exclusion caused clears, failed claims and sparse mismatches in all 24 captures. R117 alternative backing replayed 5,168 journal entries and increased severe misses to 10 in both reported comparisons. R120b upload gather reduced GL calls while adding 0.292–0.925 ms submit time. The 1764×3 PCM alternative had averages 56.648 vs 56.750 FPS and 13 vs 12 aggregate XRUNs at equal reserve, so the stock ALSA geometry stayed. Evidence: `build/daytona/stock-clock-summary/report.md`; the archived Daytona development log, R115/R117 and ALSA geometry results.

### 2026-12-12–13 · R224/R226/R231a RMP and curated release

**VERIFIED · Adopted RMP at 1344 MHz; curated relink did not replace it.** Compared three capture-free runs per course and mode, separately measuring evdev-to-presentation. Expert Batch 9 → RMP at 1344 MHz delivered 57.226 → 57.366 FPS, moderate misses 19.67 → 6.00, XRUNs 2.33 → 1.00, and p50/p99 lag 45.735/59.675 → 44.336/57.312 ms. All 26 exact captures matched. Curated source relink returned 57.277 FPS and 8.67 moderate misses on Expert; the existing CRC `38a2c159` stayed the interactive default. Strict ≤1 moderate-miss target remained open. Evidence: commits `78dafe7`, `ded25d5`, `6af4d35`; `tools/acm/DAYTONA-PERF.md`.

<a id="daytona-soft-lock"></a>

### 2026-12-14 · R298 LCD soft lock

**VERIFIED · Rejected as default.** Eight paired Beginner/Expert runs on RMP CRC `38a2c159` tested the VF2-style 57.52 Hz display helper at EGL submission. Game ticks stayed 57.52 Hz and signatures matched. Application FPS fell 56.097 → 55.004 on Beginner and 53.397 → 51.385 on Expert, with 165–460 repeats and 15–146 coalesced pans in the B arms. Kept interval-0 stock LCD timing. Evidence: `build/daytona/r298/report.md`, `build/daytona/r298/receipt.md`.

<a id="daytona-mapr"></a>

### 2026-12-14 · R299 MAPR and native image audit

**VERIFIED · Rejected MAPR default.** Tested whether display-master priority improves adaptive race delivery without harm to other courses. Expert MAPR-on delivered 56.390/56.352 FPS vs 56.064/55.911 off and skipped fewer frames. Beginner did not reproduce that benefit and picked up severe misses in one enabled arm. Kept MAPR 0. Evidence: `build/daytona/r299/decision-b.md`, `build/daytona/r299/native-image-audit.md`.

<a id="daytona-ordered-release"></a>

### 2026-12-14 · R300 and R302 ordered atlas preload

**VERIFIED · Adopted R302 with opt-out.** R300 diagnostic CRC `15d99066` preloaded atlas tiles in confirmed first-use order to remove launch bursts. Intermediate uploads 510 → 238/232, skips 18/16 → 9/9, delivery 57.188/57.226 → 57.361/57.361 FPS. Expert improved versus the faster control by 0.190/0.152 FPS, with one enabled XRUN. R302 production relink CRC `96ee0404` changed the host object only, preserved another 33 profiled objects, verified endpoints, zero severe misses in the qualification runs and 66 °C peak. Default-on launcher `638a43ae`; rollback `38a2c159`. Evidence: `build/daytona/r300/decision.md`, `build/daytona/r302/receipt.md`, commit `7adfd34`.

### 2026-12-15 · R325/326 and R338 Daytona display variations

**FROM-NOTES · Superseded or rejected.** Screened full-resolution/window scissor paths and staged the display-engine port for review. The later shared scaler verdict canceled Daytona R338 when the parent VF2 path failed gameplay presentation. Neither display path replaced the stock release route. Evidence: commit `dbf8205`; `build/daytona/r325/receipt.md`, `build/daytona/r326/R326-PAUSE-OVERLAY.md`, `tools/acm/VF2-NORMAL-FOLLOWUP.md` at `2fd0508`.

## VF2 performance, display and platform

### 2026-11-27 · Mini input and memory baseline

**FROM-NOTES · Adopted baseline.** Matched VF2 Mini arcade button order and recorded a memory-safe atlas budget while keeping exact detached audio and profiled DSP as the base for later work. Earlier trial results remain in the prior handoff. No new timing delta is attached to the control layout change. Evidence: commits `bdc841c`, `97db92a`, `3591d10`, `8c8ca28`; `tools/acm/HANDOFF.md`.

### 2026-12-11 · R99 physical DDR rate

**VERIFIED · Adopted reporting correction.** Paired normal and FEL dev workloads, reading five CCU words and measuring copy/chase behavior, to determine whether the dev 360 MHz readout was a genuine underclock. Two normal attract, two dev-idle and two dev-attract cases all showed 600 MHz physical DDR from the clock tree. The 360000 value was a kernel fallback. Earlier relative tests remain useful; annotate nominal dev readouts accordingly. Evidence: `build/daytona/r99-results/physical-report.md`.


### 2026-12-13 · R244, R249, R255–256 VF2 CPU-side shortcuts

**VERIFIED · Adopted uploader timer collapse and same-head inert specialization; rejected outer handoff batching.** At identical Stage 6 replay endpoints R244 lowered p99 simulation CPU from 24.970 to 19.709 ms and moderate gaps from 82.5 to 30; FPS held near 53.85. Dural was mixed. R249 Dural same-head path saved 0.03593 ms/tick against 0.02886 ms control spread and kept eight replay signatures exact, though the Stage 6 singleton regressed slightly. R256 1344 MHz matched-profile batching regressed both Dural comparisons by 0.3006/0.2852 ms mean and failed field qualification. Evidence: `build/daytona/r244/report.md`, `build/daytona/r249/report.md`, `build/daytona/r256/report.md`, commit `c5fcec2`.

### 2026-12-13 · R263–268 and R278–281 Stage 3 atlas gaps

**VERIFIED · Adopted packed decoder path in the qualified subset; spare rotation stayed off.** Test whether shifting uploads or accelerating decode lowers the repeatable severe events at ticks 3567 and 3764. R266 tied 3567 to about 280 KB freshly decoded and 3764 to spare journal writes. Rotation exceeded same-mode 4× image spread and failed timing. R281 packed serial decode lowered 3567 full swap from 28.33–28.60 to 24.98–25.14 ms and decode CPU from 6.39–6.61 to 2.13–2.37 ms; 3764 remained severe. Upload bytes/order and guest state matched, zero audio XRUNs. Evidence: `build/daytona/r266/report.md`, `build/daytona/r278/report.md`, `build/daytona/r281/report.md`.

### 2026-12-13 · R269–276 VF2 LCD pacing

**VERIFIED · Adopted bounded soft phase lock; rejected hard lock.** R273 raised DSI total lines from 830 to 868 and measured 60.145534 → 57.518330 Hz, restoring all 14 baseline registers. R275 hard vblank lock increased Stage 3 severe gaps from two to 73 and Dural from one or two to 632. R276 interval-0 soft correction narrowed Stage 3 replay repeats to 4–7 and modeled p99 lag improved 3.8–6.0 ms. Dural remained near 55.9 app FPS with 94–95 repeats, and physical tearing was outside the trace. Evidence: `build/daytona/r273/report.md`, `build/daytona/r274/report.md`, `build/daytona/r275/report.md`, `build/daytona/r276/report.md`.

### 2026-12-13 · R284–291 VF2 MSAA, MBUS priority and affinity

**VERIFIED · Kept 4× MSAA; guarded priority and creation-affinity follow-up.** R284 compared 1× vs 4× at matched packet counts; paired simulation p99 savings were +0.742 and −0.309 ms, so no consistent 1× win. R285/R286 screened MAPR in ABBA and reverse order, with eight exact state signatures and zero sampled TCON underflows in 1,213 reads. R290 Stage 0 control severe counts 2/97/2/1 versus RMP 9/7/13/3 implicated episodic affinity trouble without proving a rescue. R291 creation mask 0x6/0xe avoided burst-heavy launches but each topped six severe gaps versus clean-control worst three; keep separate guarded qualification. Evidence: `build/daytona/r284/report.md`, `build/daytona/r286/report.md`, `build/daytona/r290/report.md`, `build/daytona/r291/report.md`.

### 2026-12-13–14 · VF2 integration isolation and PR #12

**VERIFIED · Adopted guarded release; kept the curated renderer gate open.** R297 candidate `57525cce` used 57.52 Hz soft lock with stock-1200 rollback `049f00d6`. Both RAM launchers reached active combat at frame 2450 with shared cold inputs. Separately, curated Daytona integration preserved VF2 pixels and state but Stage 10 reduced mean delivery from 52.933 to 52.484 FPS over four 600-frame runs with sound held. Detached-audio variant exceeded available dev RAM before timing. Evidence: `build/daytona/r297/receipt.md`, commits `097d24d`, `1e66ad7`, `bbe08a1`, `48ca8c6`.

### 2026-12-14 · R294/295 Mali same-build pixel repeat variation

**VERIFIED · Adopted repeat-variation caveat.** Dural guest tick 5103 matched core, geometry and TGP in every compared run, while an early candidate differed at six RGB pixels, maximum channel delta 25. Subsequent trace-mode repeats produced both frame variants from candidate alone. Isolated comparisons must establish same-binary repeat spread before defining pixel-exactness. Evidence: `build/daytona/r294/report.md`, `build/daytona/r295/report.md`.

### 2026-12-14 · R301 OOM-safe restore guardians

**FROM-NOTES · Adopted helper.** Preserve a route to restoring LCD and clock if aggressive allocation exhausts memory. Prioritized the game process for OOM and left small restore guardians protected. Keep stock BusyBox-safe rollback. No failure-rate estimate in the commit. Evidence: `db7780f`, `b974390`, `build/daytona/r301/receipt.md`.

### 2026-12-15 · R329/R330 fixed-tick pacing

**VERIFIED · Adopted R330 correction.** R329 trial replaced speed slowdown with rendering skips. R330 changed catch-up to simulate only due ticks and kept deadlines aligned with the LCD. The modeled R287 Dural run skipped 5/600 with one rebase. The ARM QEMU stall fixture skipped 8/600, reported 57.52 FPS in each 300-frame window and matched endpoints. Production goals still require representative normal gameplay measurements. Evidence: `build/daytona/r329/receipt.md`, `build/daytona/r330/receipt.md`, commits `af7db9a`, `fc69b2f`, `cb34f0a`.

<a id="vf2-other-display"></a>

### 2026-12-15–16 · R332–336 display-path screening

**VERIFIED · Rejected for production where noted.** Audited color formats, scanout modes and reservation, then staged a 384 × 496 native window via the A33 FE/BE with 4× MSAA offscreen and a rotated copy. The projected color-payoff ceiling of the native window was 1.24 MB/frame. Stock EGL used two pages. The third-page canary and 16-bit color or phase-gate alternatives were rejected in the follow-up. R333 MBUS instrumentation was measured separately from gameplay policy. Evidence: `build/daytona/r332/report.md`, `build/daytona/r333/receipt.md`, `build/daytona/r335/receipt.md`, `build/daytona/r336/receipt.md`; `tools/acm/VF2-GOAL.md`.

<a id="vf2-scaler"></a>

### 2026-12-16 · R337 DE scaler and page-ownership wait

**VERIFIED · Rejected; R338 canceled.** Pitch 1536 enabled both native pages, but FE address lagged BE changes until about one refresh. Padded phase-aligned wait removed 268 short-replay conflicts without a timeout or skip, yet live gameplay showed persistent tearing and worse stutter, 229 skips/6,900 ticks, 21 rebases and 108.84 ms peak lag. No TCON FIFO/ECC fault across 12,500 samples on either path. This did not establish a starvation mechanism. Return to normal 480 × 800 renderer. Evidence: `2fd0508`, `13950a3`; `build/daytona/r337/results` receipts `19de303a9002`, `cb1b006320f1`, `ea6d3ea23493`.

<a id="vf2-normal-control"></a>

### 2026-12-16 · Normal renderer reference and stage profiling

**VERIFIED · Adopted baseline; performance target open.** CRC `0acaee74` full Dural 3,000 ticks finished with 272 skips, 598 simulation ticks above 17.39 ms, sim p99 19.099 ms and no rebases. Live sessions yielded 754/23,100 and 643/18,600 skips and roughly 86 ms peak lag. Full-replay input-to-pan 47.98/50.94 ms p50/p95. Full-stage probe attributed 7.673 ms median to packet/material preparation and about 13.5 ms observed GPU fence completion. A 32 × 32 final-window scissor cut traffic without consistent cadence improvement. Evidence: `tools/acm/VF2-NORMAL-FOLLOWUP.md` at `2fd0508` and `608d99e`; receipt `d95e1069927b`.

### 2026-12-16 · MBUS and packet work census

**VERIFIED · Open for targeted optimization.** Normal full replay calibrated mean CPU/Mali/display traffic near 508/597/88 MB/s, close to ordinary play, which left mean bandwidth inadequate to explain the heavier live tail. Packet census on full Dural measured 4.40/1.45/1.72 ms clip/planning/pack medians and about 1,559 projected polygons per drawn tick. Viewport-inside was 99.49%, with UV and LOD boundaries still relevant. Keep instrumentation separate from timed production comparisons. Evidence: `9229418`; `build/daytona/r337/results` receipts `789499d39797`, `97ffe584f1e5`.

### 2026-12-17 · Direct presentation, FIFO, tile arrays and wake branch

**VERIFIED · Opt-in candidates; do not promote from instrumented runs alone.** Post-swap fence CRC `29049844` cut PP jobs from three to two, preserved alternating pages, and reduced tagged common-tick Dural input-to-pan p50 by 5.529 ms. Four controls skipped 96/80/209/116 vs 0/0/0/0 under matched instrumentation. The shipped anchor skipped 99 with PP hooks and 9 without them, so absolute skips are instrument-sensitive. Stage 6 still had a streak of three. Client tile arrays, Mali FIFO and simulation-publication wake remained separately gated. Evidence: `build/daytona/r337/direct-present-findings.md`, receipts `c7f0eded20e2`, `9ea828eea824`; commits `cadb4f4`, `e3770f1`, `e81f2bc`, `582e3d8`.

### 2026-12-17 · Same-binary wake qualification and Arena 7 hitch

**VERIFIED · Wake remained an eyes-on A/B option; hitch narrowed to an upload call.** V3 toggled only publication wake on a fixed post-swap, tile-array and FIFO-6 binary. Median input-to-pan improved 2.649/3.524/3.860 ms on Dural/6/7 with zero skips and underruns in both arms. Adjacent pan tails grew and modeled repeats rose; optical behavior remained open. Separately, CRC `7d345fff` reproduced a 59.084 ms render with a 44.130 ms `glTexSubImage2D` on an existing 4 × 18 region, without shader compilation or a new texture allocation. Internal driver behavior remained unmeasured. Evidence: `build/daytona/r337/post-swap-tile-client-fifo6-wake-eyes-on-v3/results/wake-qualification.md`, `build/daytona/r337/r337-hitch/findings.md`, receipt `09f686c656f6`.

### 2026-12-17–18 · VF2 PCM accounting and thermal guard

**VERIFIED · Adopted forward correction for continued qualification; rejected boundary silence as an exact fix.** Boundary stop on CRC `67453223` retained the 44.1 kHz, 1,764-frame period and 7,056-frame buffer with 136/147/148 ms modeled queue delay; ran through one excess ring-wrap report with no logged EPIPE. Kernel silence could clear samples that had yet to play. Forward-mode CRC `5c62c25c` corrected one verified 7,056-frame discrepancy. Post-correction queue read 5,253 vs 5,262 expected frames. The two-hour soak produced 120/120 exact replays, zero XRUNs or EPIPEs, and two isolated frame skips; peak 76 °C. Continuity of analog sound was unmeasured. In an unrelated eyes-on exit, a kernel advisory audit stopped the game within 115 ms of the warning, while PCM reported no underrun. Synthetic coin worked with both audio modes. Evidence: `build/daytona/r337/pcm-guard-findings.md`, `build/daytona/r337/eyes-on-lockup/findings.md` and receipts `d205b92aaf5b`, `8f0fc0058aff`.

## Stock launcher, controls and save routing

### 2026-12-14 · R303 dual-title overlay and controls regression

**VERIFIED · Overlay routing adopted; original controls superseded.** Built a 74-file overlay with VF2 `57525cce` and Daytona `07592686`. RAM quit test reached tick 2100 in both games, peak RSS 135,108/137,272 KiB, and restored LCD, MAPR and 1200 MHz/1.32 V. Those scripted quits did not exercise physical controls or owner menu round trip. The follow-up physical reports identified panel mapping and audio/selection errors. Evidence: `build/daytona/r303/receipt.md`, `build/daytona/r303/ram-smoke.json`, PR 15 worktree notes.

### 2026-12-14 · R304–306 panel controls, volume and menu ownership

**VERIFIED · Adopted restoration path.** R304 main-based control fix `6311add` reproduced archived VF2 port inputs and four distinct Daytona camera pulses. Offline mixer fixture reproduced 40 → 40 → 46 → 40; physical R305 revealed stock codec set 55 before ALSA reported 1, and overlay reapplied 1. R306 uses the last codec write from the current menu lifetime, falls back to firmware volume levels 0/32/45/55/60/63, and leaves gain/routing ownership to the stock menu service on return. Cause of silent stock VF was not established by the Daytona gain trace. Evidence: `build/daytona/r304/receipt.md`, `build/daytona/r305/receipt.md`, `build/daytona/r306/receipt.md`; commits `6311add`, `5aded55`.

### 2026-12-14–15 · R307/308/321–323 steering, selector and launch return

**VERIFIED · Adopted guarded selector and eased wheel response; stock cursor restore open.** Separate guest course and mission states with four neutral ticks before rearm and 48/24-tick repeat. The rebound test advanced only Beginner → Intermediate at 417 and Expert at 445. The menu uses the cabinet's existing racing icon. Stock menu restart frees RAM and returns to the initial title; no supported highlighted-title handoff was found. Saturn '95 steering eased by 1/7 toward target with a separate half-step filter. Native pedal 32→224 step reached full guest input in three ticks vs 13 for the shipped ramp, but did not make the car faster in the archived standing-launch trial. Retained the ramp direction; R323 documented separate Saturn throttle and brake rates. Evidence: `build/daytona/r308/receipt.md`, `build/daytona/r323/receipt.md`; commits `c0b5c93`, `6875dad`, `ed115ce`, `398bb58`.

### 2026-12-15 · R324 Daytona audio dropout attribution

**VERIFIED · Adopted telemetry; root cause open in that run.** Correlated detached frame counts, kernel XRUN and display warnings against cabinet uptime. One XRUN at 77.041 s, 29.94 s after game launch. All 6,402 detached blocks generated with zero reported software drops. Closest preceding display timeout was 2.512 s earlier; no exact causal screen or queue state was recoverable. Evidence: `build/daytona/r324/receipt.md`; commit `94e0baa`.

### 2026-12-15 · R327–330 pause and USB checkpoints

**VERIFIED · Adopted checkpoint routing in branch; game-owned pause UI remained research.** Stock Start+Coin opens pause immediately, while the overlay had a two-second quit chord. Stock pause protocol identified separate reset/save/load/display verbs and two slot names. The checkpoint line added detached sound state, palette restoration, atomic temporary-file publication, and streaming zstd. Keep slot staging and native protocol separate from any later custom UI release. Evidence: `build/daytona/r328/receipt.md`; commits `6fa7715`, `06fc678`, `5638cfb`, `c40af53`, `acb1d3a`.

## USB boot, nandc, undervolt and boot screen

### 2026-12-06–07 · Persistent USB wait and early factory fallback

**VERIFIED · Adopted nandc-only early-exit init.** Initial short ACM-CFW wait missed the USB storage node. A 30-attempt wait tolerated storage binding but delayed no-stick startup. The early-exit variant `18fbe274` checked class 08 at uptime 5 s. One cabinet timeline showed hub 2.28 s, stick 2.54 s, storage driver 5.13 s and sda1 6.14 s. After the authorized nandc-only install, the next-day no-stick test reached factory menu without the 30-second wait and USB reached VF2. Power-switch behavior was a separate issue. Evidence: `tools/acm/USB-BOOT.md`, “Early-exit nandc init”; commit `c4f35d2`.

### 2026-12-14–15 · R310–317 status screen and stale/cleared framebuffer

**VERIFIED · Superseded status helpers.** R310 redesigned the visual treatment. The R314 reproduction ran the exact ARM binary with injected framebuffer records and real mmap. It drew 384,000 pixels in the two accepted 480 × 800 orientations, but exited before mmap on an inherited 720 × 1280 mode. R315 restored mode negotiation; hardware opened the panel at 2.933 s, negotiated 480 × 800 at 2.938 s and first drew at 2.951 s. Its repeated full visible clears were removed in R317. Later tests still saw a localized flicker, so a stale or clearing helper was not the whole explanation. Evidence: `build/daytona/r310/fel-install-retry.log`, `build/daytona/r314/receipt.md`, `build/daytona/r317/receipt.md`; commits `42a4f5a`, `f941f8e`, `aee3430`.

### 2026-12-17 · R337 RAM undervolt

**VERIFIED · Adopted 1.400 V at 1344 MHz for persistent proposal.** Measured exact hashes, thermal plateau, rail and frequency under repeated Dural. 1.320 V passed 600.81 s per-core stress and 15/15 exact replays, peak 64 °C, zero extra transitions. 1.400 V passed 19/19 exact, zero extra transitions, peak 67 °C. Its raw slope was inconclusive at cutoff; replay-phase matched slope was 0.31 °C/min. Earlier 1.46 V reached 76 °C with throttling. Selected 1.400 V for margin. At idle the setting was 1200 MHz and 1.320 V. 1.44 V copy was not transferred. Evidence: `build/daytona/r337/undervolt/RESULTS.md`, `build/daytona/r337/stick-A/DVFS.md`.

<a id="nand-dark"></a>

### 2026-12-18–19 · #31 reconstruction and dark-screen PWM fix

**VERIFIED · Adopted archive-matched PWM.** The shipping nandc kernel is #31; the RAM development baseline is #18. An ARISC initialization override applied 1.400 V at the 1344 MHz row, preserving 1.320 V at 1200. The rebuilt image initially had panel power but a dark screen. Comparison with archived #31 identified PWM polarity/duty behavior, error-handle handling and retry changes. Restoring that behavior recovered the screen. Logo A v5j gave a visible menu, clean VF2 quit and 51/51 gameplay samples at 1.400 V, peak 49 °C and one override. Evidence: `build/daytona/r337/kernel-1400-n31/INSTALL-PLAN.md`, `build/daytona/r337/kernel-1400-n31/v5j-diag`, `tools/acm/BOOT-SCREEN-FINDINGS.md`.

<a id="nand-xz"></a>

### 2026-12-19 · Logo A XZ and fixed FAT

**VERIFIED · Adopted XZ; superseded 4.5 MiB logical FAT proposal.** The physical partition is 8 MiB and the existing logical FAT12 volume is 4 MiB. The uncompressed-logo kernel exceeded the FAT limit by 152 clusters. The XZ self-decompressing kernel `26e8841c`, 2,747,448 bytes, retained the outer U-Boot comp=none header and fit the original FAT geometry. Five ARM QEMU decode tests had medians 290 ms gzip/529 ms XZ, which are host-emulated times. Exact userspace boot gate completed 20 startup scripts. Evidence: `build/daytona/r337/kernel-1400-n31/INSTALL-PLAN.md`, `build/daytona/r337/kernel-1400-n31/install-staging/fixed-fat-installer-verification.txt`.

<a id="nand-install"></a>

### 2026-12-19 · Installed 1.400 V nandc

**VERIFIED · Adopted.** Both 8 MiB preinstall reads matched `faea3e3f`; approved NANDC-only install wrote fixed-FAT image `da8256ab`; both independent postinstall readbacks matched. Normal VF2 gameplay on the pre-advisory gate ran 45.97–146.26 s and quit with rc 0, at 47 °C, with successful restore. Installed URAMDISK remained `d612f6b0`. Exact rollback is the verified preinstall image. Evidence: `build/daytona/r337/kernel-1400-n31/INSTALL-PLAN.md`, `build/daytona/r337/kernel-1400-n31/install-staging/nandc-comparison.txt`.

<a id="voltage-advisory"></a>

### 2026-12-19 · DCDC3 voltage-advisory runtime

**VERIFIED · Installed; subsequent normal-play validation tracked separately.** Replaced enforced voltage equality with advisory recording so a stale or unavailable rail sample cannot abort otherwise correct gameplay. ARM fixture accepted 1400/1460/1320 mV and unavailable voltage, and rejected wrong frequency and cooling state. Staged stick readback identified launcher `8f012dcb`, watcher `685f54d8`; prior pair retained for rollback. Evidence: `build/daytona/r337/kernel-1400-n31/install-staging/voltage-advisory/README.md`, `watcher-test.txt` in that directory, and the install plan's execution record.

### 2026-12-19–20 · BS1–BS6 logo, routing cycle and USB early capture

**VERIFIED · Adopted center crop; superseded forced routing design.** Approved 640 × 480 center crop on an 800 × 480 visible canvas. BS6 UIMAGE `b069a56c` and RAM `56459e52` showed the crop correctly but flicker persisted. The 1 ms PWM trace showed seven changes confined to routing and stable output afterward. Early sysfs missed the stick even though it enumerated at 2.597 s; BS6 fell back to stock. Routing itself closed and reopened LCD around 2–3 s and changed PWM duty 10.8% → 21.4%. Evidence: `tools/acm/BOOT-SCREEN-FINDINGS.md`, `build/daytona/r337/kernel-1400-n31/install-staging/vf2-diag-bs6`.

### 2026-12-20 · BS7 USB kernel-log fallback and FRM test

**VERIFIED · Adopted detection and USB label; rejected FRM change.** A kernel enumeration message by the 5 s deadline extends grace to 8 s; class-08 mass storage gives the storage deadline at 33 s. The FRM-off RAM test booted from USB, class 08 at 5.23 s and mounted at 6.24 s. Register reads confirmed FRM off across boot and the user still reported flicker. Restored stock dither. Status text became “Starting from USB...” in the following build. Evidence: `build/daytona/r337/kernel-1400-n31/install-staging/diag-bs7-frm-off`; Orca `msg_b8bd8abd586b`.

### 2026-12-20 · BS8 read-only boot/menu comparison

**VERIFIED · Superseded candidate DSI explanation.** UIMAGE `b069a56c`, RAM `3109d5ae`. Compared snapshots with the same FRM enable, PLLs, scan timing and PWM. Boot layer 1280 × 720/pitch 5120 versus menu 480 × 800/pitch 1920, and DSI jump map HSD → HSTX. BSP h2009 ESD read/reopen supplies a plausible HSTX path and receive-flag change. Two snapshots cannot establish the first writer. This run supplied no new eyes-on flicker observation. Evidence: `build/daytona/r337/kernel-1400-n31/install-staging/diag-bs8/analysis.md`.

<a id="bs9"></a>

### 2026-12-20 · BS9 labeled hold and geometry intervention

**VERIFIED · Adopted native geometry direction; rejected DSI mode as the sustained flicker explanation.** RAM `a7e27f73`; LINK A from 3.0–4.7 s, LINK B from 4.7–22.6 s, RX edge at 4.755 s, then verified 480 × 800 framebuffer geometry. Cabinet observation favored LINK B / 480 while the preceding LINK B interval still flickered. The same DSI start map was present across the geometry change. The BSP exposes separate output size, layer size and stride; physical fetch and flicker mechanism are unmeasured. Evidence: `build/daytona/r337/kernel-1400-n31/install-staging/diag-bs9/kmsg.txt`; Orca `msg_1ae86ede35e9`.

<a id="native-boot"></a>

### 2026-12-20 · Native 480 × 800 initial framebuffer

**VERIFIED offline · Rejected as a flicker fix on the cabinet.** UIMAGE `fb10194b`, RAM `251ff318`. Kernel paints before BE layer enable, with native 1920-byte pitch and preserved 7,372,800-byte backing for later mode switches. The release-style init keeps the USB kernel-log fallback and removes LCD routing toggles, mode changes and diagnostic holds. Exact ARM QEMU userspace gates passed both paths and stock menu entry; 884,736 bytes remain in the unchanged FAT layout. The approved RAM-only listener was armed at 11:05:58 PST and all six FEL steps completed at 11:11:46 PST. Two cabinet runs still showed flicker. The later BS10 run separated the live mode change from elapsed time. Evidence: `build/daytona/r337/kernel-1400-n31/install-staging/boot-native-confirmation/README.md`.

## Coverage and provenance

Reviewed Git histories and working notes for daytona-perf-codex, daytona-perf, daytona-acm-perf, daytona-atlas-preload, daytona-ordered-preload, daytona-r325-de-render, vf2-r333, vf2-r335, vf2-r336, vf2-r337, vf2-r338, vf2-normal-followup, vf2-acm-perf, vf2-guardian-oom, vf2-wake-pr-prep, acm-panel-controls, stock-menu-daytona, usb-release and vf2-audio-migration. No separate vf2-r334 worktree was present; the numbered R334 receipt was read from the Daytona build archive. Reviewed Daytona batch/course reports and device-job receipts, targeted numbered trial directories and the available Orca history. Earlier November history remains in `tools/acm/HANDOFF.md`; boot detail remains in `tools/acm/BOOT-SCREEN-FINDINGS.md`.

## Stock-menu slot screen (2026-12-20)

- **Slot screen art for VF2 (050) and DAYTONA (051).** VERIFIED on the stick copy; the cabinet check is OPEN.
  - Problem: the user saw an empty slot screen. The overlay shipped near-transparent placeholder overview, control-panel and new-game PNGs.
  - Fix: v3 assets in the native layout. They use the stock lever/cap positions, Source Han Sans JP Bold matched to the native VF card, original short overview text with one hint line, and the title screen as the New Game picture. English is used in all four language folders.
  - Install: 18 PNGs replaced on the stick with the same names and dimensions; the image count stays 40. The old files are backed up on the PC (`build/daytona/r337/save-slot-audit/v3/stick-backup-before-v3/`), and each written file was hash-checked. The art lives only on the stick and PC, not in git.
  - Open: save slots still show "No data". The stick dispatcher drops the `-s` argument, and R325 Daytona lacks `--resume-slot`. This is tracked separately.
- **v3 cabinet check: "almost there".** The quit chord is COIN first, then START. v3.1 changes only the hint line, to "Hold COIN+START 2 s: menu". It replaced 8 overview PNGs on the stick; the v3 files are backed up in `save-slot-audit/v3.1/stick-backup-before-v3.1/`, and each copy was hash-checked. The image count stays 40.

## Daytona selector freeze (2026-12-20)

- **Initial diagnosis and R325b approach.** The failed cabinet retest below superseded this diagnosis.
  - The cabinet log shows mode 18 with selector state 11 (Circuit) over 18 presses and state 14 (Mission) over 4 presses, with ADC held at 128 and the cursor at 0.
  - R308 `30a1a77` only classified state 15 (Circuit) and 2 (Mission). R320 `6875dad` freezes the wheel in any unrecognized mode-18 state.
  - An early credit reaches 15/2 and works, which matches the earlier cabinet-verified sessions. A credit inserted late in attract reaches 11/14 and freezes.
  - Exact ARM R321 and R325 late-credit traces are byte-identical and both freeze. The voltage-advisory runtime and daytona.env are unrelated.
  - Fix: classify 11/15 as Circuit and 14/2 as Mission. Evidence: `build/daytona/r337/selector-audit/report.md`.
  - Missed by testing: the replays only inserted the credit early. Add a late-credit case to the release gate.
- **R325b selector fix (daytona-acm SHA `10608920`, CRC `e8d820db`).** VERIFIED offline; the cabinet check is OPEN.
  - Change: only the mode-18 classifier, 11/15 → Circuit and 2/14 → Mission.
  - Results: 16/16 early and late evdev cases passed. All 6 course × transmission pairs committed correctly on each route. All 2,480 full-panel rows were identical to R325, and the gain and 2 s quit receipts were identical.
  - The late-credit case is now a permanent part of the release gate (`tools/acm/check-daytona-release.py`).
  - Link hypothesis: both routes reproduce standalone (link ID 0, M2COMM all zero), so a link is not required. The game's original reason for the two routes is unknown.
  - Installed on the stick with R325 backed up (`build/daytona/r325b/stick-backup-before-r325b/`).
- **R325b cabinet check: FAIL.** FROM-NOTES. With the credit inserted during the Expert attract demo, the selector was still stuck. The state whitelist approach is incomplete. Next: base detection on the guest's own cursor routine/flag, traced from the code, and prove it with a full attract-cycle coin sweep before any cabinet run.
- **Root cause traced: the "screen" byte was the sound-command queue index.** VERIFIED offline.
  - The byte used by the host was the read index of a sound-command queue. Its value at credit time depends on attract audio traffic.
  - The replacement follows the active guest task and distinguishes the Circuit and Mission cursor handlers.
  - R325c (SHA `e7cfad4b`, CRC `0b4b2035`) gates on the live cursor handler.
  - Results:
    - 265 cold starts over two attract cycles: 262/262 accepted credits moved both cursors and committed correctly.
    - The Expert cabinet replay at queue index 9 now moves the cursor.
    - 16/16 ARM selector cases passed; 2,480/2,480 panel rows matched R325.
  - Lesson: base host-side game detection on traced guest code, not on observed byte values.
- **R325c installed on the stick** (`e7cfad4b`; R325b backed up in `build/daytona/r325c/stick-backup-before-r325c/`). The 16-case gate covers all six course × transmission pairs on early and late routes.
- **R325c cabinet check: PASS** (user, 2026-12-20). The selector works after a late or attract-phase credit.
- **Commits:** R325c selector fix and release gate `9f44984` (branch daytona-live-cursor-task; rebuilds `e7cfad4b` byte-for-byte when relinked with the archived R325 objects). Shipped launcher pair `0400e46` (stock-menu-daytona; run-overlay-game LF bytes = `8f012dcb`, clock-watch rebuild = `685f54d8`). Both changes reached main through PRs #16 and #15.

## Daytona Beginner rolling-start surface dropout

**Verified offline.** A one-frame road and wall dropout should appear in consecutive captures if it is in the frame data; the decision was whether the same frame and missing draw reproduced across releases and alternate raster paths.

The exact shipped R325c ARM binary (`e7cfad4b`) reached the interval in QEMU with the stick `daytona.env`, disposable NVRAM, and `daytona-race-beginner-corrected.txt` from a cold start. The ARM Mali fixture cannot serve as the pixel oracle. The 496 × 384 software EGL capture ranged from frames 1270 through 1740 with every frame drawn. At 1508 the countdown switches from 3 to 2, the road and right rock wall disappear, and the grass shows below the car and HUD. The road returns at 1509. GO begins around 1628, about two seconds later in this replay. Over 55.5% of pixels changed by more than 32 RGB levels going into the flash and 61.3% leaving it. The left road region measured 0%, 57.7%, 0% green across the triplet.

Native builds of the exact sources behind R325c and `6489e75a` produced byte-identical frame 1508 images with SHA-256 `fd278c619ed351c3120fe96803fd99e7d1fdd1156530f98e253bb41364b6fea5`. The archived R299 and R325 native builds match the same bad frame. R299 is the earliest tested reproduction. The first affected pre-R299 revision and real Mali pixel output are unverified.

The 3D draw input already lacks the near road and wall at 1508. In the raw camera records using the road texture (sheet 1, 0:512), the closest vertex moves from Z −2.162 at 1507 to Z +133.629 at 1508, then to Z −4.675 at 1509. The counts were 15, 107 and 55, and all these records survived projection on all three ticks. Frame 1507 has a road polygon covering about 65,840 raster pixels. At 1508 the largest projected polygon is the 7,211-pixel car shadow. This is a near-world geometry dropout in the input to rendering. The same pixels reproduce with direct geometry disabled, compact vertex storage disabled, fused projection disabled, the reference camera clipper enabled, and camera packets plus their worker disabled. Atlas residency, the fast clipper, and presentation timing do not account for this frame. The original producer of the transient road/wall list still needs identification against an independent board/emulator trace.

A narrow visual workaround to qualify is holding the last complete 3D picture for the single incomplete rolling-start tick while still advancing simulation, controls, audio and HUD. Trigger it on the race phase and missing foreground coverage rather than the literal replay frame. Leave that workaround out of the release until the producer is identified or verified against an independent reference. For the pixel gate, capture every frame 1497–1519 on the same cold Beginner replay with the normal render cadence and run `python tools/acm/check-daytona-beginner-rolling-start.py <capture-prefix>`. The gate currently fails at 1508. Use `build/daytona/beginner-glitch` for commands, PNGs, the montage and projected/raw trace.

## USB save write windows

**Verified on a disposable FAT image.** The live supervisor reported “USB save directories could not be initialized” with `/mnt/vf2` read-only. The stock symlink `/usr/astro/savedata -> ../games/save` is inherited from NAND. The supervisor creates the title directories and per-title absolute symlinks in the lower layer of the stock save view. The dispatcher forwards only title and slot. The launcher requires the expected visible title symlink and a mounted FAT directory; ordinary read-only state no longer disables the save action.

Commit `8064824` serializes the boot mkdir, save, and recovery windows with a common lock in RAM. Game publication syncs the pair and volume, then restores and verifies read-only state. The supervisor restores read-only state after an uncatchable kill, then repairs any pending transaction in a new window. A real loop-mounted FAT fixture exercised boot mkdir and the visible stock link, save and overwrite, game and shell SIGTERM, denied remount, and SIGKILL immediately after the PNG rename. The previous pair was restored and `fsck.vfat -n` passed. The fixture uses the modern overlayfs workdir syntax and scoped GNU `sync -f` to flush that same test volume. Evidence is in `build/daytona/beginner-glitch/usb-save-gate/result-final.log`.

### Independent MAME reference

**Verified on two releases.** Debian MAME 0.251 and 0.289 each verified the local Daytona ROM set. Each headless run began with new configuration and NVRAM. The Lua replay gives coin at 350, Start at 380, gas pulses at 420 and 510 and then holds gas from 690. The countdown transition is the alignment marker. MAME reaches 3→2 at capture tick 1505 and this project reaches it at 1508. The literal frame counters are offset across emulators.

```sh
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy DAYTONA_CAPTURE_DIR=/replay/snap \
  /usr/games/mame daytona -rompath /replay/roms -video none -sound none \
  -nothrottle -skip_gameinfo -nvram_directory /replay/nvram-cold \
  -cfg_directory /replay/cfg-cold -autoboot_delay 0 \
  -autoboot_script /replay/beginner.lua -seconds_to_run 33
```

Both MAME versions drop the near-world road and right wall at 1505, with the car, HUD and rolling-start banner still visible. Both restore them at 1506. The same pixel gate reports 0%, 57.0%, 0% green on ticks 1504–1506. The adjacent triplets are in `build/daytona/beginner-glitch/mame-reference/mame-dropout-comparison.png`. The match with an independent documented Model 2 driver strongly supports original-game behavior. A physical arcade-board capture remains unverified. There is no observed i960/TGP mismatch to fix for this event.

If a visual workaround is desired, qualify one held 3D picture only on Beginner when the rolling-start countdown changes from 3 to 2 and near-world road coverage drops. Keep the current 2D countdown, input, sound and guest tick. Limit the hold to a single presented tick and only use a complete prior 3D picture. Use relative game phase and coverage, with no fixed frame number in the runtime. A qualified workaround must pass the existing pixel gate, preserve core and geometry hashes, and leave the rest of the rolling-start frame sequence unchanged. The shipped presentation remains native until that gate is approved.

The reference script is `tools/acm/check-daytona-mame.lua` (copied as `beginner.lua` for both local runs). See the [MAME Lua screen snapshot API](https://docs.mamedev.org/luascript/ref-devices.html#screen-device).

### Final Arm A offline receipt

The live-environment PGO recipe at `d448ce9` and save plumbing at `8064824` produced ARM SHA-256 `6efc3f31a6a970bcfe90698d6bf8b1547733cfcba57dfce79c3f11c93aea2b6a`. The 640-frame closed-menu replay matched installed Arm A state and the save-at-30, resume-to-160 slot round trip matched continued play. A full Dural replay run while other CPU-bound work was running dropped 453 detached sound ticks and is excluded from timing and state conclusions. The isolated repeat from frame 2100 through 5103 matched the installed Arm A core and geometry hashes (`84b0ad5f8818062f` and `3db57aa964b9a72e`). QEMU elapsed time was 23.261 versus 22.578 seconds, shipped versus candidate. The p95 swap interval was 9.113 versus 8.757 ms. Real Mali and ALSA remain outside this fixture. Receipts are in `build/daytona/save-ui-fec47a3/release-builds/arm-a`. This is an offline build for handoff.

### Daytona Beginner rolling-start board and culling follow-up

Hypothesis and decision criterion: if the visible-list discontinuity comes from the guest camera handoff, advancing or retarding i960, TGP, FIFO service and vblank should leave the cell discontinuity on the same guest script tick, and supplying the omitted cells to the draw walk should restore the foreground.

The owner-supplied cabinet video, extracted locally as 1080×1920 VP9 at 30 fps using yt-dlp format 313 and FFmpeg passthrough, shows retained foreground pavement, right wall and player during the first sampled countdown 2 at PTS 28.900 s. Left-side trees and scenery shift and fill back in at 28.934 s. The prior sample is countdown 3 at 28.867 s. This partial appearance occupies one upload sample. The upload clocks cannot exclude an intervening 57.52 Hz board refresh. The contact sheet aligns the samples by countdown and car/camera pose to R325c 1507–1509 and MAME 0.289 1504–1506. Both software baselines lose the near road and right wall for one tick (~17.39 ms). The earlier MAME agreement is evidence of shared behavior and does not establish cabinet parity.

i960 mode writer 0x6af4 sets 0x5014a4 from 1 to 0 at script 0x02806c78 tick 446. The culling routine reads that word at 0x61f4 and switches reference math. On MAME 1505 the mode-0 position fields are still (0,0), so the culling reference moves from (-257.95,-4.85) to (-17.75,+10.07), moving the origin from cell 75 to 87. Cell walk 0x17a80 receives list 87 88 77 78 89 79 68 69, excluding cells 75 and 76. At 1506 the position is populated and cell 76 returns. Course-grid decode puts 17 right-wall polygon records in cell 75 and 10 road/42 wall records in cell 76. The active guest draw list omits those cells before projection.

The offline instrumented native binary was built and run using the saved timing/build.sh, timing/run.sh and timing/batch.sh, with original cold input repeated for each arm. The script-tick-446 eight-cell list persisted under i960 and TGP ±5%, ±4096-cycle vblank phase, IRQ versus geo-parse order with 4096-cycle separation, FIFO watermark 4/8, a depth-4 scheduled FIFO, and +32 DSP-cycle timed TGP outputs. The visible-list event was frame 1507 at fast i960, 1509 at slow i960, 1510 at scheduled FIFO depth 4, and 1508 in the other arms. This sweep did not identify a timing perturbation that removed the discontinuity.

In disposable MAME Lua probes, returning mode 1 only at the cull read restored the old list and foreground. Appending cells 75 and 76 only for the draw walk at 0x17a88 restored near pavement and right wall while preserving the new eight-cell list in guest state. This demonstrates the foreground dependency and yields a partial-drop candidate. Exact distant-object parity and the physical cause of the cabinet difference remain unverified. The runtime and release were not modified. Local receipts are under build/daytona/beginner-glitch/timing and build/daytona/beginner-glitch/hardware-ref. Keep footage and extracted frames local.

### Daytona board presentation mechanism follow-up

Hypothesis and decision criterion: if Model 2 presents a completed 3D page one or more refreshes behind the live 2D HUD, the unmodified guest lists should reproduce the cabinet sequence when sampled at the upload PTS, and the emulator state should match a zero-lag control. The fixture is diagnostic until the original board's page latch is measured.

The wider cabinet audit found the left-side treeline/barrier gap at upload PTS 28.834 and 28.867 (countdown 3), and 28.900 (first sampled 2). At 28.934 the trees and barrier refill and the row of cones and the small red traffic shape visible in adjacent samples are absent or indistinct. They are visible at 28.967. The near road, right wall and player persist in each of these samples. Native geometry 1503–1507 already has the left-side gap, and 1509 already has the recovered treeline with cones and distant traffic absent for one refresh. The previous three-frame table obscured these states by using the countdown to align both layers. The 30 fps upload cannot resolve individual distant vehicles or all of the intervening refreshes.

An i960 interpreter run of the exact host fixture using timing/run-interp.sh, --i960-coverage and the same cold replay captured the camera RAM accesses with virtual scheduler timestamps. The camera routine reads mode at PC 0x6d68. While mode is 1, it explicitly stores zero in the camera X/Y/Z fields at PCs 0x6ee0/44/48. Later in the same tick PC 0x6af4 writes mode 0. Cull PC 0x61f4 reads the new mode 9,320 emulated i960 cycles later. PCs 0x6258/5c read the zero X/Z 28,457 cycles after the corresponding stores. The first nonzero X/Z stores are 408,509 cycles after those reads, in the next guest tick. The same camera routine now takes its mode-0 path and copies the player structure at PCs 0x6e34–0x6e48. The next cull reads the copied coordinates 27,684 cycles after the stores. The i960 performs these writes based on its earlier mode read. No DMA, IRQ callback or parallel TGP result writes these coordinates. The FIFO trig responses construct the offset that the cull adds to those RAM values.

The corrected raw geometry capture reads 32-bit words from the byte-addressed backing store immediately before parse. Frame 1507 consumes bank 0x10000 with OBA 0x804927 and 0x804a5e. Frame 1508 consumes bank 0x00000 with neither. Both lists contain 56 object commands and end at relative offset 0x119c with command 0x0f. Frame 1509 switches back to 0x10000 with 51 object commands, includes OBA 0x804a5e and ends at relative 0x10d0. The i960 issues the end command at 0x17f0c, then publishes the read bank at 0x17f10 two cycles later. Video control is zero over these samples. The command RAM retains untouched words, but each published list is complete with an explicit terminator. Reading a stale tail cannot explain the retained road. This trace says nothing about the separate raster framebuffer's latch timing on the original cabinet.

The scratch binary from timing/build-handoff.sh was run with timing/run-display.sh as display-control and display-delay PROBE_DISPLAY_DELAY=1. Both use the same native guest, cold input, no audio and minimal software-renderer configuration. The delay arm uses the existing whole-3D-page history uniformly, with no game assist, added cells or modified guest branch. Both reached 1540 frames with core hash fda1953523001042 and geometry hash 50641696638c25be. Baseline foreground green coverage was 56.54% at 1508 and 0% at 1509. Delayed coverage was 0% at 1508 and 56.90% at 1509. In the delayed arm, HUD 1508 shows the road with the left scenery gap, 1509 shows the full dropout, 1510 has the recovered trees without the cone row and visible distant traffic, and 1511 restores cones and traffic. The upload times admit a sample sequence through 1504, 1506, 1508, 1510 and 1511, skipping 1509. The sampling script scans 1,000 phase offsets for each candidate HUD frame and also admits two refreshes of 3D delay. Same-refresh 3D and HUD cannot reproduce the observed ordering in this fixture.

Decision. An independent 3D page age reproduces the observed feature sequence without changing guest timing, though exact pixels, distant-object parity and the original board's page age are unverified. MAME's renderer notes describe independent double buffering from the later Model 2B manual, which makes the mechanism plausible and does not specify original Model 2 scanout timing. The stock runtime has no change. To qualify a hardware model, measure the original board's 2D-versus-3D phase over every refresh and another geometry transition, or obtain documentation of the original rasterizer's swap event. All footage and runnable diagnostics remain local under build/daytona/beginner-glitch. The expanded comparison is hardware-ref/board-page-latch.png.

### Second Daytona cabinet capture

Hypothesis and decision criterion: if the stock board briefly displays the missing-road picture near the countdown handoff, a second independently phased recording may sample that picture or its scan boundary, whereas intact pavement throughout a conclusively captured dropout refresh would contradict the page-age explanation.

The second reference is the Sega Daytona USA Twin cabinet clip at https://www.youtube.com/watch?v=a101qgl8Ncs. No listed format offers 60p. yt-dlp format 135 and FFmpeg passthrough extraction preserve the 640×480 H.264 stream at 30000/1001 fps. All decoded source frames around the transition and PTS are local under build/daytona/beginner-glitch/hardware-ref/video2. The inferred display refresh phase is kept separate from the upload PTS.

At PTS 102.435667 the countdown shows 3 and near pavement is present. At 102.469033 the first sampled 2 still has pavement and the left-side scenery gap. At 102.502400 grass replaces the lower foreground road across the display, below a boundary that becomes approximately horizontal after rectifying the CRT. The upper road, right wall and player remain visible. At 102.535767 the pavement fills the foreground again. In the rectified left foreground, the lower ROI is 81.7% saturated green at 102.502400 and 0% in neighboring samples. The upper ROI remains 0% green. This is affirmative cabinet evidence of pavement disappearing. It does not establish that the whole original board picture is missing the road simultaneously. The upper recovered scene and lower dropout are consistent with a camera exposure spanning two CRT refreshes. A hardware swap during scanout remains possible without synchronized measurement.

The four-column comparison uses actual zero-, one- and two-refresh render outputs with the same cold replay, and illustrates one alignment by countdown and scene. The new two-refresh arm used the same scratch binary path, timing/build-handoff.sh and timing/run-display.sh display-delay-two PROBE_DISPLAY_DELAY=2. It ended at frame 1540 with core fda1953523001042 and geometry 50641696638c25be, matching the controls. Phase enumeration at 57.52 Hz with the measured timestamps keeps both page ages viable when the split sample can straddle 3D pictures 1508 and 1509. For latch 1 these pictures present at HUD 1509/1510. For latch 2 they present at HUD 1510/1511. The clip does not contain a sample that cleanly shows intact road throughout the predicted dropout refresh under either model. The missing-road band supports a real board dropout and the source cannot distinguish one refresh of page age from two or determine where the scan boundary originates. No release change.

### Cabinet VF2 pause restart and USB receipt

Hypothesis and criterion. The cabinet checkpoint loads before the failure, and the process aborts on its first LCD guardian handshake. The shipped ARM executable must load the original slot in the live audio configuration, reproduce 134 when the old handshake is refused, and the revised launcher handshake must arm, restore stock timing, and arm again after a Load exit without a late game-process fork.

The cabinet supervisor snapshot includes “R274 display guardian did not arm” immediately after MSAA. That diagnostic is emitted at the first swap, which follows the restore receipt in the frontend. The supervisor's snapshot keeps only the last 30 game log lines, so its missing restore line did not identify a checkpoint failure. Copied the 1,202,447-byte cabinet slot to the offline ARM QEMU fixture. Shipped VF2 SHA-256 33030053a9b791848ec8341acbb00bd85ba3a3b643c3c9fdcf957630c677ce2d loaded frame 8885 with 565214 raw sound/pens bytes and 1743774455 sound CPU cycles. Launcher argv was ROM, --rotate 270, --no-sound-board, --detached-audio speaker and --resume-slot. The fixture uses Arm A environment, the ARM SCSP implementation, mocked EGL/evdev and the ALSA null device. Shipped code ran beyond frame 10085. Fault injection with a guardian that exits 6 after exec reproduced first-swap rc 134 under the old preload and gave rc 77 plus explicit diagnostics under the new preload. The stock-timing fallback ran from 8885 to 8915 with the original save. Missing acknowledgement on the new launcher handshake also returned 77.

The original cabinet log does not record whether fork, exec, register mapping or acknowledgement failed. Stock registers were already reported verified before the restart. The revised launcher starts a fresh waiting LCD guardian before releasing VF2, then signals first-swap readiness without a fork in the loaded game. It waits for that exact child to finish before verifying stock registers and releasing the clock lock. A subsequent launch gets a new request and acknowledgement in its own job directory. Restart uses the normal 57.52 Hz timing path. The fallback attempts stock 60 Hz panel timing once after verified cleanup, keeps the existing resume argv and reports prominently in the supervisor. The early startup process and cleanup ordering eliminate the late fork and the overlap between old and new guardians. Cabinet hardware confirmation still requires a paired deployment of launcher, guardian and preload.

The extended tools/acm/release/qualify-slots.sh VF2 gate builds the actual guardian against file-backed register pages. ARM VF2 uses the actual preload with fork deliberately denied, plus real detached speaker and SCSP code against ALSA null. The gate saved at frame 30, ran the in-game Load route to exit 74, waited for stock restore, then resumed and rearmed the new guardian. The save and resume matched through frame 160 with core e53965ff85339407 and geometry 402ef542c93ff49c. The original cabinet slot passed the same guardian gate through frame 8915. The final ARM frontend SHA-256 is cf7b927515f2268bf23fc9025cc82a98c52db1d7082e7824b38e0bbfbdc36425. Daytona's legacy muted slot gate still passes (core e382da546c4c9bd2, geometry 243306611d4af383).

The input replay builds on ee97588. In the cherry-picked implementation Punch arriving on the first post-close poll was added to the held mask and produced port ff. The revised close snapshots the actual physical keys in the final menu poll. While Left and Guard remain held from closing with A, first-poll Punch now gives fe, the next Right gives bf, and Guard re-press gives fb. Neighboring release polls read ff.

The 209170 ms entry is uptime, not an elapsed write interval. The cabinet BusyBox ash unsets the subshell function's local variables before its EXIT trap. A 100 ms simulated write under the cabinet BusyBox reproduced an empty operation, uptime as duration and an empty remount device. The corrected subshell keeps the operation, device and start time, logged operation=log duration_ms=120 rc=0 in that test, and checked the mock mount was read-only after the write. The launcher verifies the actual vfat mount is read-only when entering play. C++ Save restores and verifies read-only or exits to the supervisor instead of returning to play. No live mount trace was available to prove the old session stayed read-only. PC-only receipts and the staged ARM helpers are under build/daytona/save-ui-native-4766499/cabinet-20261221. No cabinet files were modified.

## 2026-12-21: cabinet test of the save menu (stick package save-ui-native 4766499)

- **Installed:** VF2 33030053 (arm A + stick save windows + cabinet-styled pause screens), Daytona 37095ec9, plus the window-aware launcher, supervisor and overlay scripts.
- **Save:** works. The supervisor mounted the USB savedata view, and VF2 slot 0 was written to the read-only-mounted stick through a write window (0000.bin 1,202,447 B).
- **In-game Load:** the supervisor restarted VF2 with slot 0. The resume aborted after about 5 s (rc 134, SIGABRT) before "Resumed checkpoint", three times, then the stock menu returned. The live save carries the detached sound board and the arm A environment, which the offline slot gate did not exercise.
- **Input:** the user felt dropped inputs while playing Wolf. One cause found in code: after the menu closed, all panel input was ignored until every key was released. Fixed in ee97588 so that only keys held at the close are masked. Whether drops also happen without using the menu is still unknown.
- **Next:** reproduce the abort with the cabinet save in QEMU and extend the slot gate to the live configuration. Gate the re-arm fix with a held-input replay.

## 2026-12-21: cabinet retest of in-game Load (stick package save-ui-native a743bd7)

- **Installed:** VF2 8ae35a3c and Daytona 7c1ca362 (release recipes from save-ui-native a743bd7), plus the b797374 launcher, supervisor and overlay scripts, lcd-guardian bc6cf05e and lcd-pace.so 7895216f. Offline gates passed first: slot save, Load exit 74, guardian re-arm, exact resume, held-key re-arm replay, and closed-menu replays for both games.
- **Result:** the user reports that in-game Load now works on the cabinet. Pending: confirmation of input after the menu closes, whether drops occur without the menu, and Daytona save/load.
