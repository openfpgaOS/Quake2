OS25 isolated fitter sweep, 2026-10-15

State: complete. Current result count 3/3.
Current generic OS25 sources; seeds20/21/22 only, unchanged100MHz.
All audio, palette, translucency, controller/Dock and GPU span features retained.
No production core, runtime or saved seed is changed. This is no new FPS result.

Missing generated CPU restored privately from documented Oct1 baseline (bb48dc6a...).
OS25 config and generator patches match the checkpoint; later generator options
retain its defaults. CPU was not freshly regenerated. Current source/QSF differ
from historical fits, so historical timing is not a paired baseline.

Native Quartus25.1std Build1129, four fitter threads, one candidate at a time.
Docker was unavailable; native adapter changes only command execution and working
directory. Standard sweep helper, raw report parser and all20corner checks retained.
GPU acceptance: quiet276/276, delayed277/277. Not a full-system/device test.

seed20: setup-0.323ns hold+0.078ns minimum main Fmax96.87MHz ALMs15490 LABs1802 M10Ks296 DSPs28 100MHz-qualified=False
seed21: setup-1.608ns hold+0.042ns minimum main Fmax86.15MHz ALMs15455 LABs1805 M10Ks296 DSPs28 100MHz-qualified=False
seed22: setup-1.023ns hold+0.040ns minimum main Fmax90.72MHz ALMs15459 LABs1821 M10Ks296 DSPs28 100MHz-qualified=False

Exact source staging (Python3; destination must be new):
  python3 stage_sources.py /tmp/os25-fresh
Then, with Quartus25.1 on PATH, allow roughly25minutes:
  python3 /tmp/os25-fresh/run_native.py
GPU command checks (Verilator/C++ required; output must be new):
  python3 /tmp/os25-fresh/source/tools/check_gpu_target_matrix.py --variant os25 --jobs 1 --output /tmp/os25-fresh/gpu-check

source.tar.gz contains exact core/generatedCPU/test/tool sources and bootROM; no game PAKs.
reports.tar.gz retains original logs/raw all-corner reports and result receipts.
Large Quartus databases and assembled binaries remain only in the recorded /tmp paths.
Native OS30 triangles/truecolor/MD2/particle offload are absent from OS25; preserve
OS30 for matching games. OS25 command DMA is disabled; legacy DMA-only clients
require a compatible CPU-ring SDK rebuild. See capability-audit.json.
