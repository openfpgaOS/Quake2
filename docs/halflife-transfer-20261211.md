# Quake2: techniques to carry over from the Half-Life port

11 December 2026. Development tree at 29e3b7f (SDK 0.9.10, standard os30 at
95 MHz). This review maps what the Half-Life port (release 0.5.1) learned
onto the Quake2 development tree. It is the plan for the update. The
approved native6 release is out of scope: it needs its own core and treats
command 0x60 differently from the standard os30.

## Where Quake2 stands

- **Frame end is fully serial.** `RI_EndFrame` drains the GPU
  (`OFQ2_Finish`), flips through the kernel, clears and kicks. The HUD and
  console are blitted by the CPU (`ofgl_blit_rect`), which forces another
  drain before the first 2D draw. The CPU and GPU never overlap at frame
  end. `OFQ2_FlipTo` and `of_video_acquire_next` exist but are unused.
- **No software command queue.** Emission writes the SDK staging buffers
  and spins in `_gpu_ring_ensure` when the 16 KB ring is full.
- **No link layout.** No hot/cold ordering, no pinned data, no
  `OF_FASTTEXT`.
- **World:** worker fans (0x59 plus one 0x5B per triangle). There is no fan
  fetch and no per-surface cache. Lightmaps are sampled at vertices, not
  drawn as a texture pass.
- **Alias models:** 0x5D wide packets on the worker. There is no indexed
  fetch.
- **Server, collision and game code** are pristine yquake2. The server
  ticks at 10 Hz and clamps.
- **Sound:** hardware voices, one per channel. `SDL_Update` walks all 32
  channels every frame; looping entity sounds `memset` 4 KB and merge
  O(n²) every frame.
- **File I/O:** pristine `filesystem.c`, no idle hook, no read-ahead.
- **Saves:** `of_savefs.c` writes one deflate archive per slot, ids 10–19.
  **Save 0 sits at datatable entry 9**, which the Pocket can zero at exit
  (the bug Half-Life fixed in 5b6e791).
- **Measurement:** the October bench used a simulator without the wide and
  fragment features, so it cannot measure the current paths. Its inputs
  were in `/tmp` and are gone. Only the public demo `pak0.pak` is local.

## Measured starting point

`tools/measure_q2.py` runs the ELF in a qsim built for the os30 of SDK
0.9.10 (`build/qsim-os30/qsim`, sha256 `0a430275…`, a copy of the Half-Life
port's `build/qsim-wide-fast/qsim`, built by its `tools/build_qsim.py
--core`) with strict memory and seeded RAM. Workloads: `main` (q2demo1
timedemo, no sound, 340 steady frames), `sound` (the same with the mixer)
and `live` (walking forward from the demo1 spawn). Every workload sets
`fixedtime 33334`: without it the demo's first frames follow simulated wall
time, so any change in CPU speed moved the camera in frames 4–19.

A candidate passes when, in every frame, the pixel hash, the depth hash
(the real depth buffer, named through `zbuffer_symbol`) and the GPU pixel
count match the control, along with the command stream and both audio
hashes, and the strict memory model finds no hazard. Options:
`--allow-command-changes` lets the command stream differ;
`--allow-gpu-work-changes` also lets the GPU pixel count differ, for work
moved between the CPU and the GPU. The hardware mixer follows simulated wall
time: when only the length of its timeline changes (live play), every mixer
event must still match. A repeat run of the control matches exactly.

| Workload | Control ELF 04f0ab35, ms per frame at 95 MHz |
| --- | ---: |
| main | 42.92 |
| sound | 45.22 |
| live | 39.08 |

Steady-window profile (full run minus a 20-frame prefix), main workload:
`R_ApplyGLBuffer` 6.4 ms (with the inlined emitters), `R_RenderView`
3.4 ms, `R_DrawAliasModel` 3.3 ms, `ofgl_emit_ctri` 3.0 ms,
`OFGL_DrawWorldPolys` 2.3 ms, `R_RecursiveWorldNode` 2.0 ms,
`CL_AddEntities` 1.7 ms, `ofgl_project_cvert` 1.4 ms,
`ofgl_cached_tri` 1.4 ms, `ofgl_blit_rect` (CPU HUD) 1.2 ms,
`R_MarkLeaves` 1.0 ms, soft-double trig (`__muldf3`/`__adddf3` under
`sinf`/`cosf` misses) 0.8 ms. In `live`, `CM_RecursiveHullCheck` is
1.7 ms and `R_MarkLights` + `R_MarkSurfaceLights` 2.1 ms.

What this changes:

- **Sound bookkeeping does not show up**: `SDL_Update` and the loop-sound
  merge are outside the top 40 functions in every workload. The Half-Life
  audio fixes would not pay here.
- **Instruction-cache stalls are about 1% of cycles**, so profile-ordered
  layout is worth at most about 0.4 ms.
- **The frame-end drain comes from the CPU HUD, not the flip.** The kernel
  flip does not block (it cleans the draw buffer's cache lines and queues
  the swap). Half-Life also keeps a CPU HUD behind a drain, so porting its
  queued flip alone buys little. Moving the HUD to GPU triangles is what
  would let the CPU and GPU overlap; that goes beyond what Half-Life did.

## Done in this update

| Change | main | sound | live | Exact |
| --- | ---: | ---: | ---: | --- |
| Save 0 moved off datatable entry 9 (placeholder slot id 9) | — | — | — | no ELF change |
| Per-frame `Cvar_Get` lookups cached (`cl_entities.c`, `cl_view.c`) | −0.95% | −0.73% | −0.97% | pixels, depth, commands, PCM |
| HUD blits as GPU triangles (`ofgl_hud_gpu`) | −0.64% | −0.63% | −0.83% | pixels, depth, PCM |
| GPU-queued flips, lazy buffer acquire (`ofgl_async_flip`) | −2.37% | −2.41% | −1.83% | pixels, depth, PCM |
| World fans as fetched command lists (`ofgl_world_fetch`) | −1.23% | −1.02% | −0.64% | pixels, depth, PCM |

| Exact sinf/cosf without soft-double, frustum memo (`of_trig_fast.h`, `gl1_main.c`) | −2.74% | −2.46% | −1.37% | pixels, depth, commands, PCM |
| Collision: client entity bounds skip, brush box rejection (`collision.c`, `cl_prediction.c`) | +2.09% | +1.92% | +0.16% | pixels, depth, commands, PCM |

Each row is measured against the build of the row above it.

**All together** (final ELF `690f0a20`, against the control ELF `04f0ab35`):

| Workload | Control | Final | Change | Words per frame |
| --- | ---: | ---: | ---: | ---: |
| main | 42.92 ms | 40.44 ms | −5.77% | 33,671 → 29,962 |
| sound | 45.22 ms | 42.83 ms | −5.27% | 34,969 → 31,281 |
| live | 39.08 ms | 36.98 ms | −5.37% | 22,954 → 21,091 |

Every frame's pixels and depth are identical to the control in all three
workloads; the mixer events are identical. The final ELF was installed on a
Pocket on 11 December 2026 and the user reported it looks right; frame rate
on the device was not measured.

**Trig.** `of_trig_fast.h` evaluates musl 1.2.5's own sinf/cosf kernels
(same thresholds, reductions and coefficients, including `__rem_pio2f` up to
|x| ≤ 2^16) in integer arithmetic. It answers only in round-to-nearest and
outside 2^-42 of a rounding midpoint, and otherwise falls back to the
existing cached libm path. `tools/check_quake2_trigfast.py` compares it with
musl compiled for the host on all 2^32 inputs for both functions (results
and flags, with a negative control); `tools/check_quake2_trig.py` checks it
against the bundled RV32 libm in qsim. The function sits in the unused BRAM
fast-text region, which keeps the rest of the code at the control's
addresses. `R_SetPerspective` keeps a two-entry memo of its exact frustum
bounds.

**Collision.** Client prediction skips an entity trace when the move stays
more than one unit clear of the entity's box on some axis: exact boxes for
box entities, and for unrotated inline brush models whose collision brushes
were checked at load to lie inside the model bounds. Entity traces fell from
15,889 to 137 over the live run. Brush clips skip a brush more than 0.25
units clear of the swept box (68% of clips), using integer axial boxes kept
in the unused tail of `map_brushsides`. A verification build ran the
original and new code side by side on every query plus 400,000 random
traces per map load: zero differences. Collision's own time in `live` fell
from 4.00 to 3.35 ms per frame. Half-Life's region roots and loop-form hull
walk were also tried and measured under 0.07 ms; they are not included.

**Layout noise.** The collision row shows +2% on `main` and `sound`, where
collision code does not run at all. LTO reorders `.bss`, and the SDK's
32 KiB of GPU command staging (`_gpu_batch_storage`) fills one way of the
2-way D-cache; its offset modulo 32 KiB moved from 0 back to 16 KiB, and the
0x4E triangle emitters lost about 0.4 ms. The collision subagent's study of
six layouts per side put the patch's real effect at −1.25% in `live` and
neutral elsewhere. Half-Life pins its data layout in the linker script; that
does not work here, because LTO merges each partition's `.bss` into one
section, so the staging cannot be placed by name. Pinning it needs the SDK
to give `_gpu_batch_storage` its own named section. Treat differences under
about 2% in a single build as placement until that is fixed.

**GPU HUD.** An opaque, unscaled textured blit (the status bar, numbers,
icons, console text, crosshair) becomes two affine RGB565 triangles reading
a zero-padded power-of-two copy of the texture in fast texture memory. Its
texture coordinates sit a quarter texel inside the texel the CPU blit picks,
so the copy is exact for either sampling convention; the blit replays the
CPU's own float index choices first and keeps the CPU path when they are not
a unit-step copy. Scaled or translucent blits, fills and textures rebuilt
more than four times stay on the CPU. The blits draw under their own 0x60
state (depth ALWAYS, replace); `OFQ2_RestoreFragment` puts back whatever the
3D pass had armed, or control 0, before the next 3D draw and at frame end.
Found on the way: with sub-pixel vertices both x and y are Q12.4.

**Queued flips.** As in Half-Life: `RI_EndFrame` queues `CMD_FLIP` behind
the frame and returns; the first draw of the next frame acquires a free
buffer (`of_video_acquire_next`, which waits only for that flip's fence) and
queues its clear. A frame that draws nothing keeps the previous picture.
One swap is outstanding at a time. The kernel flip's 150 KB cache clean and
its drain go away. The wait at the end of the frame for the GPU's last
raster work, which the CPU HUD used to force, now overlaps the next frame's
game logic and sound on hardware (qsim's eager GPU cannot show that part).

**World command lists.** Each world polygon's hunk storage now also holds
its complete fan command list (0x59 upload and its 0x5B triangles) on its
own cache lines. A surface costs a 3-word 0x65 fetch instead of 20–100
streamed words. The list is rewritten only when the polygon's own vertex
colours, texture coordinates or cull mode change, and only when it was last
fetched in an earlier frame (all of which has retired by the acquire);
otherwise that draw streams the words as before. `Mod_Free` drains the GPU
before freeing a model hunk. The 5-word 0x59 format is kept on purpose: the
0x5F fan fetch reads the wide 6-word format, whose projection rounds
differently from the CPU-clipped neighbours and would not be exact.

## Mapping

Status: **now** = this update; **next** = after the harness shows the
earlier phases are exact; **ask** = needs a decision; **n/a** = does not
apply to Quake2.

### Correctness first

| Half-Life technique | Quake2 | Status |
| --- | --- | --- |
| Saves at datatable entries 10+ (placeholder ids 6–9) | Save 0 at entry 9 | now |
| Acquire before texture bind; order texture MMIO behind completion | Check once async present lands | next |
| Probes that draw pixels before enabling an extension | Q2 trusts `GPU_STATUS` bits | next |

### Measurement

| Half-Life technique | Quake2 | Status |
| --- | --- | --- |
| qsim built with `--core` from the shipped core | Use the os30 0.9.10 model | now |
| Frozen controls: per-frame pixel, depth, pixel-count and command hashes, PCM | New `tools/measure_q2.py` | now |
| Steady window (warm-up frames excluded) | timedemo, sound timedemo, live walk | now |
| Map spawn sweep | Demo has few maps; spawn each | next |

### Build and layout

| Half-Life technique | Quake2 | Status |
| --- | --- | --- |
| Profile-ordered hot text (`link_order.py`) | I-cache stalls ~1% | later |
| Pinned `.rodata`/`.bss` placement | None | later |
| `OF_FASTTEXT` for small hot functions that miss the I-cache | None | later |
| Cold units at `-Os` | Memory is not short in the demo | later |

### Renderer and GPU transport

| Half-Life technique | Quake2 | Status |
| --- | --- | --- |
| Asynchronous present, deferred acquire and clear | The drain comes from the CPU HUD | with GPU HUD |
| HUD and console as GPU triangles (beyond Half-Life) | CPU blit forces a drain, 1.2 ms | ask |
| Software command queue (16K words, 1K pump, timer tick) | Lives only in Half-Life's copy of `of_gpu.h` | ask: upstream to the SDK |
| Fan fetch + clock-hand world cache | Worker fans re-sent each frame | next |
| 0x66 single-pass lightmap unit | Vertex-sampled lightmaps | ask: changes pixels (sharper lighting) |
| Indexed model fetch, packets sharing a reservation | Per-triangle 0x5B | next |
| 0x64 polygon offset for decals and brush models | n/a in Q2 (no decals) | n/a |
| Visibility replay, view cache | `R_RecursiveWorldNode` 4.7% | next |
| Exact caches (cvar lookups) | `Cvar_Get` per frame | done |

### Server and physics

| Half-Life technique | Quake2 | Status |
| --- | --- | --- |
| Hull walk specialized, region roots, trace setup | `CM_RecursiveHullCheck` 3.3% (live) | next |
| `sv_fps 0` / max ticks | Q2 is fixed 10 Hz with clamping | n/a |
| Think spreading | Q2 monsters think on their own 100 ms phase | later |
| Write-barrier entity indexes | Pristine game code | later |
| Typed local snapshots | Loopback still delta-encodes | later |
| Studio, bone, VOX, delta overlays | Half-Life only | n/a |

### Audio

| Half-Life technique | Quake2 | Status |
| --- | --- | --- |
| Used-channel bitset | `SDL_Update` walks 32 channels | not in the profile |
| Loop sounds without per-frame `memset` and O(n²) merge | Present | not in the profile |
| Idle hook keeps audio fed during SD reads | None | next |
| Voice arming order (loop mode last) | Check `snd_of.c` | next |
| Adaptive mix-ahead, 22 kHz mix | Hardware voices already, no CPU mix | n/a |

### Memory and files

| Half-Life technique | Quake2 | Status |
| --- | --- | --- |
| Archive page cache, read-ahead | Pristine `fopen`/`fread` | later |
| Sliced autosave | Q2 saves are small | later |
| Lifetime pools, optional memory | Heap peak 15 MB of 45 MB | n/a for the demo |

### Pacing and input

| Half-Life technique | Quake2 | Status |
| --- | --- | --- |
| `-pocket-realtime-look` | Check Q2's turn clamp | later |
| Early flip, fixed 60, pacing overlay | Needs async present first | later |

## Rules carried over

- Exact or opt-in. Every change keeps per-frame pixels, depth and PCM
  identical to the control, or sits behind a cvar whose off value does.
- Keys hold every input bit; addresses carry generations.
- Fix before optimizing; keep the CPU fallback and `make test` green.
- Report gains as qsim CPU time at 95 MHz, never as device FPS.

## Still open

- **SDK:** a named section for `_gpu_batch_storage` (layout pinning), and the
  software command queue from the Half-Life copy of `of_gpu.h`.
- **Renderer:** about 66 world surfaces a frame still take CPU projection
  (screen-edge and near-plane crossings); alias models outside the worker
  path (`R_DrawAliasModel` 3.3 ms, CPU 0x4E triangles) are the next large
  cost. The 0x66 lightmap unit would replace per-vertex lighting with real
  lightmaps, a visible change that needs a decision.
- **Not worth it here** (measured): Half-Life's sound bookkeeping, region
  roots, profile-ordered code layout (I-cache stalls are about 1%).
- **Device:** the build has been played briefly on a Pocket with no visible
  problem; device frame rate and save slot 0 across a core exit are not yet
  checked. `ofgl_async_flip 0`, `ofgl_hud_gpu 0` and `ofgl_world_fetch 0` in
  `config.cfg` each restore the previous path.
