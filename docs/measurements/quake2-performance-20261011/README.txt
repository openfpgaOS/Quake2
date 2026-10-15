Quake2 performance evidence, 2026-10-11

The receipt is ../quake2-performance-20261011.json. Lighting is selected;
all other candidates remain unmerged. Negative CPU changes mean fewer modeled
cycles. These measurements do not establish physical Pocket FPS.

comparisons/: exact frozen candidate comparisons and function deltas.
prepared.json: byte-identical accepted Oct8 observer and fixture hashes.
provenance.json: distinct performance/UI observers, source and build identities.
run-evidence.json: capture hashes/sizes and baseline/selected CPU hotspots.
commands.json: actual startup/full invocations with working directories.
frame-metrics.csv: baseline/selected frame costs; exclude frames 0..19 for timing.
verification.json and validation/: checks, lightmap parity and negative control.
diagnostic-overlay.png: synthetic six-line display smoke test, not device timing.
bench.py: exact benchmark source used to produce these results.

The performance observer uses FASTTEX=1, GEOMETRY=0 and fixed 30 Hz flip-based
guest time. Main runs 360 frames; sound/live run 120 each. CPU metrics exclude
20 startup frames. Output comparisons include all frames and trailing commands.
Every command byte/order/frame and complete 320x240 RGB565 CPU framebuffer byte
matches for every tested candidate. The functional GPU does not rasterize 3D;
the separate real-backend lightmap test checks changed texture contents.

To repeat locally, copy bench.py into an empty private directory, then run:
  python3 /absolute/private/bench.py prepare
  python3 /absolute/private/bench.py run baseline /absolute/baseline.elf
  python3 /absolute/private/bench.py run candidate /absolute/candidate.elf
  python3 /absolute/private/bench.py compare candidate
Add --workloads main to run/compare for an initial screen. A label freezes its
ELF and individual workload runs cannot be overwritten. Native builds use:
  make -C CANDIDATE/src/quake2 USE_SDK_CONTAINER=0 GPU_PROFILE=0 \
       OBJ_DIR=/absolute/private/obj /absolute/private/obj/app.elf -j8
The tested compiler was riscv64-elf-gcc 15.2.0.

The exact captured script points CORE at /home/alberto/Repos/openfpgaCore.
Reproduction needs that sibling's retained Oct8 frame-pixels-v2 observer and
demo-screen-v2 public demo fixture; prepare verifies observer binary/source pins.
On another machine adjust CORE in a private copy and record that script hash.
Do not execute prepare directly in this checked-in evidence directory.
No binaries, game PAK or large command/framebuffer traces are checked in.
Their local archive location, hashes and sizes are recorded in provenance and
run-evidence. Per-function attribution may change with LTO inlining/layout;
whole-frame totals are the performance selection criterion.
