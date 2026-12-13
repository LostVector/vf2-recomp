#!/bin/ash
set -eu
home_dir=${DAYTONA_HOME:-/run/daytona}
runtime=${ACM_RUNTIME:-/run/vf2/lib}
export ALSA_CONFIG_PATH=${ALSA_CONFIG_PATH:-/run/vf2/asound.conf}

export VF2_GPU_CANVAS=1
export VF2_PIPELINE_RENDER=1
export VF2_CAMERA_PACKETS=1
export VF2_GEOMETRY_WORKER=1
export VF2_TRACK_GEOMETRY_PAGES=1
export VF2_MODULAR_CLOCK=1
export VF2_LAZY_AUX_CLOCKS=1
export VF2_SWAP_INTERVAL=0
export VF2_GLES_BATCHED=1
export VF2_GLES_INDEXED=1
export VF2_GLES_STACK_PACKETS=1
export VF2_GLES_DIRECT_PACK=1
export VF2_PREPARED_DRAWS=1
export VF2_GPU_QUEUE=1
export VF2_SYNC_GPU=1
export VF2_CLIENT_ARRAYS=1
export VF2_DIRECT_PROJECTION=1
export VF2_PROJECTED_STREAM=1
export VF2_COMPACT_CAMERA=1
export VF2_SHARED_CAMERA=1
export VF2_SHARED_CAMERA_COLORS=1
export VF2_COMPACT_PACKETS=1
export VF2_COMPACT_CELL_VERTICES=1
# 2026-12-10: 40-byte batch vertex layout (52 -> 40 B). The per-polygon
# material block is packed into 12 B and decoded in the vertex shader; the
# 28 B uniform-material alternative is dead (a draw holds many material
# tuples). Screen on the accepted PGO binary (ABBA, Beginner in-race
# 3603-5199, Q=400, atlas 8, full draw): fps 51.53/51.28 -> 51.90/51.85,
# p90 21.13/21.27 -> 20.77/20.74, sim 14.53/14.68 -> 14.47/14.44,
# underruns 20/20 -> 18/18; p50 +0.05. Engaged on all 1597 painted frames
# (0 wide fallbacks). Pixels 0 of 384000 differ; hashes, projected stream
# and MIDI identical. Accepted exact.
export DAYTONA_COMPACT40=1
export VF2_SHARED_PACKET_STORAGE=1
export VF2_DIRECT_GEOMETRY=1
export VF2_EARLY_MATERIAL=1
export VF2_ATOMIC_ROW_CLAIMS=1
export VF2_DIRECT_TASK_RANGES=1
export VF2_STAGE_MATERIALS=1
export VF2_OVERLAP_PALETTES=1
export VF2_DUAL_PACK=1
export VF2_FAST_VIEWPORT_BOUNDS=1
export VF2_LIMIT_MIP_SCAN=1
export VF2_ORIGIN_PACKET_FAN=1
export VF2_RETAINED_FANS=1
export VF2_RETAINED_FAN_CELL_BOUNDS=1
export VF2_CELL_INDEX_TRANSFORMS=1
export VF2_NATIVE_REPEAT_MATERIAL=1
# Daytona-accepted byte-exact wins (see tools/acm/DAYTONA.md). The narrow road
# native-repeat route (-0.92 ms p99, byte-identical at busy frames) and the two
# clip micro-opts (-0.4 ms p99, byte-exact). The floor was measured with these;
# the release must ship them. Reversible: delete these three lines to revert.
export VF2_NATIVE_REPEAT_TRACK=1
export VF2_CELL_COL_CLIP=1
export VF2_CELL_CLIP_HOIST=1
# 2026-12-10 clip shortcuts, bit-identical on the Beginner race strip (frames
# 3700/4400/5100, 0 of 384000 pixels differ, and the frame-5200 core/geometry
# hashes match): fused outer clip borrowing the cell points, and wide cell
# columns. In-race arm F vs A: fps 44.41/44.45 -> 44.92, loop p50 21.61/21.68
# -> 21.35, packets 13.2/13.4 -> 12.6 (clip 7.17/7.09 -> 6.76), underruns
# 56 -> 54. The float-clip variants (VF2_CLIP_FLOAT_ALL, VF2_CELL_CLIP_FLOAT)
# are NOT in the set: they are 0.05% of pixels different (rounding at cell
# edges) and add nothing on top of this (EF 44.87 vs F 44.92).
# VF2_CELL_MERGE and VF2_CELL_MERGE_SAFE are much faster (up to -1.4 ms) but
# both repaint the near ground and the car (the car is magnified) - they merge
# cells while still sampling the CLAMP_TO_EDGE atlas tile, so everything past
# the first tile clamps to its border. Do not use; the repeat-page route below
# gets the same merge with the right wrap.
export VF2_BORROW_FUSED_OUTER_CLIP=1
export VF2_BORROW_CELL_POINTS=1
export VF2_WIDE_CELL_COLUMNS=1
export VF2_ATLAS_TILE_EDGES=1
export VF2_HOMOGENEOUS_ATLAS_SHADERS=1
export VF2_ATLAS_PAGE_CACHE=1
# 2026-12-10 (R2): a tile pair resolved in an earlier frame stays valid - the
# atlas never evicts a tile and only a clear re-places pages, and the entry is
# tagged with the epoch of the clear it was made in. It saves the get_pair
# lookups, which are main-thread plan work: plan 2.00/2.00 -> 1.49/1.38 ms,
# packets 14.42/14.41 -> 14.19/14.15, loop 22.27/22.08 -> 22.05/21.95, fps
# 43.56/43.73 -> 43.95/44.00 (D base, ABBA, Beginner in-race, Q=400, atlas 8).
export VF2_ATLAS_PAIR_CACHE=1
# 2026-12-10: any opaque square power-of-two material that wraps both axes
# without mirroring (renderer 2) is drawn from a standalone GL_REPEAT page
# instead of split cells. The direct atlas sampler cannot wrap, so this is the
# only route that both merges the span and stays correct: against the F+R2 base
# (Beginner in-race 3603-5199, Q=400, atlas 8, full draw, ABBA) fps 45.01/45.05
# -> 46.76, loop p50 21.32/21.28 -> 20.52, p90 25.0 -> 23.3, p99 29.6/29.7 ->
# 26.9, packets 11.8/12.1 -> 9.84 (clip 6.73/6.80 -> 5.92, pack 3.47/3.54 ->
# 2.50), underruns 53/52 -> 43. Pixels at frames 3700/4400/5100: mean |delta|
# 0.04/0.67/0.41 of 255, 0.05% of pixels over 48; the machine hashes and the
# projected stream (301186788/416103792 bytes) and MIDI (2151 bytes) are
# identical. The residual is the sub-texel difference between the atlas tile's
# one-texel border and a true repeat at a cell seam. It subsumes the narrow
# VF2_NATIVE_REPEAT_TRACK route.
export VF2_NATIVE_REPEAT_ALL=1
# R7 (VF2_NATIVE_REPEAT_CLAMPED): the same standalone GL_REPEAT page for the
# non-wrapping (arcade filter-clamped) POT materials, which were 91% of the
# remaining split cells. Model 2 still tiles those textures; only the bilinear
# filter clamps at each cell edge, so this changes the sampling only at the
# one-texel seam. Against the F+R2+H+defer base (same window, ABBA) fps
# 47.21/47.06 -> 48.49, loop p50 20.42/20.43 -> 19.82, p90 23.36/23.22 ->
# 22.89, p99 27.45/28.55 -> 26.33, clip 5.94/5.98 -> 5.40, pack 2.72/2.69 ->
# 2.28, underruns 41/42 -> 34; single-threaded clip cells 3344 -> 1884.
# Pixels at frames 3700/4400/5100: mean |delta| 0.089/0.735/0.378, >8
# 0.22/1.70/0.17%, best integer shift (0,0) at all three; machine hashes,
# projected stream and MIDI identical. Accepted after the 8x lane crops
# (the residual is a one-texel edge filter, visible only at 8x).
export VF2_NATIVE_REPEAT_CLAMPED=1
# R7b (VF2_NATIVE_REPEAT_CLAMPED_ALPHA): the transparent rend3 mass, mostly the
# tree/fence/crowd layers. Same cell sampling as R7; the alpha test stays per
# sampled texel (`tx.y<64` in the textured shader), so the repeat page changes
# only the filtered alpha at a seam. The wide rule (width >=128, height >=32)
# takes the three 128x128 layers and the 128x32 band; the 64x64/32x32 pages
# stay split because their page/draw cost was a net loss. Against the R7 base
# (Beginner in-race, ABBA, Q=400, atlas 8): fps 48.51/48.46 -> 48.84/48.92,
# loop p50 19.82/19.81 -> 19.64/19.61, p90 22.86/22.79 -> 22.31/22.40, clip
# phase 5.48/5.60 -> 4.86/4.89, plan 1.56/1.56 -> 1.65/1.67, pack 2.20/2.62 ->
# 1.84/1.74, underruns 34/34 -> 32/31; single-threaded clip cells 1884 -> 1081
# and cell time 11.18 -> 7.66 ms. Pixels at 3700/4400/5100: mean |delta|
# 0.051/0.802/0.415, >8 0.15/1.34/0.35%, best integer shift (0,0); machine
# hashes, projected stream and MIDI identical; 8x crops show only the one-texel
# transparent seam. Accepted by the coordinator.
export VF2_NATIVE_REPEAT_CLAMPED_ALPHA=1
# R16 v2: opaque native-repeat mip chains use the arcade depth-derived LOD.
# Beginner ABBA at Q=400 and atlas 8 MiB: 50.87 -> 52.12 all-interval fps,
# 52.94 -> 54.30 filtered fps, with 21 -> 15 underruns per run.
export VF2_REPEAT_MIPCHAIN=1
# R16b: trilinear translucent chains. Beginner ABBA at Q=400, atlas 8 MiB:
# 52.10 -> 52.95 all-interval fps, 54.27 -> 55.24 filtered, 15 -> 11 underruns.
# Atlas clears 1 -> 0 and refused claims 2 -> 0. Nearest failed crop review.
export VF2_REPEAT_MIPCHAIN_ALPHA=1
export VF2_DIRECT_CHAIN_FAN=1
export VF2_ATLAS_SNAPSHOT_DECODE=1
export VF2_ATLAS_LIMIT_MB=16
export VF2_FIXED_ATLAS_LUMA=1
export VF2_ROTATE_3D_PALETTE=1
export VF2_WIDE_PALETTE_ATLAS=1
export VF2_PACKED_PALETTE_INDEX=1
export VF2_PALETTE_SHADE_CACHE=1
export VF2_CACHE_2D_PENS=1
export VF2_GPU_LINE_SCROLL=1
export VF2_GPU_LINE_SCROLL_OPAQUE_ONLY=1
export VF2_COALESCE_LINE_SCROLL=1
export VF2_CLIP_EMPTY_TILES=1
export VF2_ROTATE_TILE_TEXTURES=1
export VF2_QUADRANT_TILE_TEXTURES=1
export VF2_PACKED_TILE_MAP=1
export VF2_S24_NEON_DECODE=1
export VF2_SOUND_CPU=3
export VF2_SOUND_PRIO=10
# 2026-12-10: the sound core is shared, because it is half idle and cores 0-2
# are the contended ones. The worker keeps the core at FIFO 10 so it always
# wins; the main process (sim, render, pools) uses the blocking ALSA write's
# leftovers. With SIM_PRIO the simulation is FIFO 5 on the shared set, so the
# render pools can never preempt it.
# Gate (Beginner checkpoint 3600, frames 3603-5199, Q=400, atlas 8, full draw,
# binary 6b4a812, ABBA A B C D D C B A): A (excluded) 39.99/42.83 fps, loop
# p50 24.01/22.47, sim p50 22.83/20.21, underruns 83/64; B (+SHARE)
# 43.96/44.04, 21.92/21.84, 20.05/20.06, 59/58; D (B+SIM_PRIO=5)
# 44.34/44.48, 21.74/21.69, 19.78/19.67, 56/56. D v E (D+THREADS=4):
# 44.55/44.62 v 44.20/44.22, so THREADS stays out: it halves packets_cpu
# (11.8 -> 8.4) but the frame period is sim + a ~2 ms render tail, not the
# clip phase.
export VF2_SOUND_CPU_SHARE=1
export VF2_SIM_PRIO=5
# The cooperative i960/TGP FIFO (accepted 2026-12-10): the i960 never spins on
# a FIFO word; the scheduler services the DSP inline, so no pass can be
# stretched by the handshake. Gate: ABBA against the legacy handshake on the
# same checkpoint - loop p50 23.89 -> 22.54, sim wall p50 22.86 -> 20.32, p99
# 31.1 -> 29.0, fps 40.0 -> 42.8, underruns 84 -> 65, visible-change repeat
# share 0.0% and gap histogram 1:1499 in both. The output is byte-identical
# (geometry hash at every one of 1597 frames, projected stream 301186788 /
# 416103792 bytes, 2151 MIDI bytes, captures 0-pixel diffs); only the i960's
# park point and the TGP cycle count differ. VF2_COOPERATIVE_TIMED is worse
# (105.8M i960 virtual wait cycles) and stays off.
export VF2_COOPERATIVE_FIFO=1
# R24 exact Beginner ABBA gained +0.40/+0.44 FPS and reduced sim CPU p99
# by 0.94 ms and exposed sim wait p99 by 2.33 ms, with exact state.
if [ "" != 1 ]; then
    export VF2_TGP_LAZY_SERVICE=1
    # R24c shadow-verified 6.3M arrivals, with CPU p50/p99 down 0.18/0.17 ms.
    export VF2_TGP_FAST_CLOCK=1
fi
# Pass cap: 400 us measured flat 100->1000 us, 1000 loses the race cadence.
export DAYTONA_TGP_QUANTUM_US=400
export VF2_LINEOUT=20

# Z80 fast path: both flags are in the release set (coordinator, 2026-12-09).
# INSN: sim CPU p99 -1.3..-1.5 ms, every hash identical. BLOCK: sim CPU p99
# -0.8..-1.0 ms further, light-tick p50 4.85 -> 2.23 ms, underruns 65/59/57,
# every hash identical; 1200 MHz ABBA n=3000 Begin, binary 70491847:
# ctl 31.26 / insn 30.35 / block 29.49 (sim CPU p99).
# Gate: Beginner full-race hash, Intermediate route int4 (work/core/geometry
# hashes and save-state core+geometry bytes identical at frames 700 and 1100),
# no input-latency change (input poll fixed at 90.6% of the frame), no
# Z80-driven outputs emulated. The three serial/delay flags stay selectable
# but out of the release set (block never fires their batches).
export DAYTONA_Z80_FAST_INSN=1
export DAYTONA_Z80_FAST_BLOCK=1
# 2026-12-09 release set (accepted, not yet deployed; P1 batch decides when).
# Step B repeat render skip: exact on every skipped frame; B-1 uses the
# repeat-aware cadence metric (err to the tick grid, repeats ignored):
# visible-change err p90 5.9 -> 1.3 ms, p99 8.1 -> 4.4, no >8.69 ms; new-image
# spacing <=54.15 ms 58% -> 87-89%; 618/2200 frames skipped in the race run.
export VF2_SKIP_REPEAT_FRAMES=1
# 2026-11-23 scheduler shortcut stack: exact (same hashes); clean ABBA
# (p2-c3c) sim CPU mean -0.31 ms, sim CPU p99 -0.8 ms, interval p99 -0.88 ms,
# presented on-time +1.1 pp. Scheduler passes unchanged; it trims per-visit
# cost (i960/TGP visits -21% when an inert early head is skipped).
export VF2_SYNC_TIMER_FAST=1
export VF2_FAST_HALT_DELIVERY=1
export VF2_FUSE_FIFO_HALT=1
export VF2_SKIP_INERT_HANDOFFS=1
export VF2_FRAME_BUDGET_DIVISION=1
# S5 (2026-12-10): the 2026-11 i960 recompiler set, re-tested on the in-race
# checkpoint under the playability bar. Five flags: bus-addressed loads and
# stores, predecoded bursts, lazy PC exits, direct branches, register cycles.
# Against the R8 base (Beginner in-race, ABBA, Q=400, atlas 8, full draw) fps
# 48.80/49.02 -> 50.20/50.34, loop p50 19.64/19.62 -> 18.82/18.80, sim
# 18.49/18.40 -> 16.60/16.66, underruns 32/31 -> 25/25. Core and geometry
# hashes, projected stream, MIDI and all three captures identical (0 pixels).
# The 2026-11 gate could only see work/sim; the playability run shows the gain
# survives R7/R7b and pays on underruns.
# R23 uses guarded direct handlers for Daytona's hot scalar geometry and FIFO ports.
export VF2_REC_DAYTONA_PORTS=1
export VF2_REC_BUS_ADDRESS=1
export VF2_REC_PREDECODED_BURSTS=1
export VF2_REC_LAZY_PC=1
export VF2_R48_COLD_STUBS=1
export VF2_R50_PAGE_BASES=1
export VF2_REC_ROTATED_PAGE_GUARD=1
export VF2_R50_PAGE_MASK=1
export VF2_R51_SHARED_CALLS=1
export VF2_R51_SHARED_PORTS=1
export VF2_R56_PAGE_MAP=1
export VF2_REC_DIRECT_BRANCHES=1
export VF2_REC_REG_CYCLES=1
# S6 (2026-12-10): five exact sim flags. i960 native arithmetic/scalar32 plus
# the three TGP paths that actually execute on Daytona's microcode: packed
# handler dispatch, the stable mapped program pointer, and the contiguous
# internal-RAM read window. Against the accepted S5 base (Beginner in-race,
# ABBA, Q=400, atlas 8): fps 50.31/50.30 -> 50.40/50.47, loop p50 18.83/18.79
# -> 18.64/18.60, sim 16.75/16.73 -> 16.35/16.22, underruns 25/24 -> 24/24.
# Pixels 0 of 384000 at 3700/4400/5100; hashes, projected stream and MIDI
# identical. Engagement counts (VF2_TGP_ENGAGE/VF2_REC_ENGAGE): 323 native
# i960 arithmetic sites (233 narrow); 6,373,436 packed/stable/read-window TGP
# slices. The other 12 TGP native flags (matrix, rotation, translation, 4a,
# command32/37, fused intake, resume dispatch) never execute on Daytona's TGP
# program - do not add them. PORT_STORES emits 0 stores and MODULAR_SOUND
# cannot engage with the detached board plus cooperative FIFO: both rejected.
export VF2_REC_NATIVE_ARITHMETIC=1
export VF2_REC_SCALAR32=1
export VF2_TGP_PACKED_HANDLERS=1
export VF2_TGP_STABLE_PROGRAM=1
export VF2_TGP_READ_WINDOW=1
# Cabinet Z80 deferral: exact; heavy-tick Z80 host time 4.3-4.5 -> 2.4-2.6 ms,
# sim CPU p50 19.6 -> 17.6 ms, visible-change cadence neutral (p99 3.6-4.5 ms).
export DAYTONA_DEFER_CABINET_Z80=1

# Opt-in on the stocked ARM Mali driver. The game verifies both helper tasks.
if [ "${DAYTONA_MALI_FIFO:-0}" = 1 ]; then
    export DAYTONA_MALI_FIFO=1
fi
if [ "${DAYTONA_RMP_FIFO:-0}" = 1 ]; then
    export DAYTONA_RMP_FIFO=1
fi

if [ "${DAYTONA_FULL_DRAW:-0}" != 1 ]; then
    export DAYTONA_ADAPTIVE_DRAW=1
else
    unset DAYTONA_ADAPTIVE_DRAW
fi

exec "$runtime/ld-linux-armhf.so.3" \
    --library-path "$runtime:/stock/usr/lib:/stock/lib" \
    "$home_dir/daytona-acm" "$home_dir/daytona.zip" --rotate 270 \
    --no-sound-board --detached-audio speaker --nvram "$home_dir/cabinet.nv" "$@"
