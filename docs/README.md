# Quake2 release and optimization notes

The [OS25 sweep](os25-sweep-20261015.txt) covers the separate OS25 games and
staged source updates. Quake2 and SM64 retain their OS30 releases.
The earlier seven-game SD bundle is withdrawn. The
[Hexen repair review](hexen-review-20261016.txt) covers its startup failure,
rendering fixes, selected optimizations and replacement package.
The [Duke3D review](duke-review-20261016.txt) records a separate app-only
optimization trial, measured gameplay gains and a CPU/GPU drawing-order fix.

Current approved Pocket component: [release/approved-os30](../release/approved-os30/README.txt).
Its exact app is `10581bdb...`, paired with restored I64/D64 OS30 core `7c7021e6...`.
Use `make approved-verify`, `make approved-rebuild` and `make approved-export` from
this repository. Those commands are self-contained and do not use the live SDK
or the older development renderer. The user confirmed I64 performance recovery.

All entries below are historical experiment records. Phrases such as “latest
staged” describe that report's date, not the current approved release. The
`quake2-other-20261014` package is withdrawn; rejected I32, RAM-repacking,
cache-size and queue-depth experiments are not shipping defaults. The working
source and existing evidence are preserved for later reviewed development.

## Historical optimization notes

These dated reports record the selected changes, rejected experiments and
validation limits for each pass. Older artifact names are relative to the
corresponding evidence directory in the sibling `openfpgaCore` checkout;
the Oct11 receipts are stored here.

| Report | Evidence directory |
| --- | --- |
| [SM64 findings transferred to Quake2](sm64-os30-transfer-20261006.txt) | [quake2-sm64-transfer-20261006](../../openfpgaCore/docs/measurements/quake2-sm64-transfer-20261006/) |
| [Renderer and os30 update](quake2-os30-optimization-20261008.txt) | [quake2-optimize-20261008](../../openfpgaCore/docs/measurements/quake2-optimize-20261008/) |
| [Triangle preparation, pass 2](quake2-optimization-pass2-20261008.txt) | [quake2-optimize-pass2-20261008](../../openfpgaCore/docs/measurements/quake2-optimize-pass2-20261008/) |
| [Comprehensive optimization pass](quake2-comprehensive-optimization-20261008.txt) | [quake2-comprehensive-20261008](../../openfpgaCore/docs/measurements/quake2-comprehensive-20261008/) |
| [Batch preparation and GPU memory audit](quake2-batch-memory-optimization-20261008.txt) | [quake2-batch-memory-20261008](../../openfpgaCore/docs/measurements/quake2-batch-memory-20261008/) |
| [Pocket menus and input](quake2-menus-20261011.txt) | [menu receipt](measurements/quake2-menus-20261011.json) |
| [Local game pacing](quake2-local-pacing-20261011.txt) | [pacing receipt](measurements/quake2-local-pacing-20261011.json) |
| [Redundant lightmap maintenance](quake2-performance-20261011.txt) | [performance receipt](measurements/quake2-performance-20261011.json) |
| [GPU world geometry migration](quake2-gpu-20261011.txt) | [GPU receipt](measurements/quake2-gpu-20261011.json) |
| [Experimental GPU deployment and next bottlenecks](quake2-gpu-next-20261011.txt) | [deployment and profile receipt](measurements/quake2-gpu-next-20261011.json) |
| [Rejected submission batching experiments](quake2-submission-20261012.txt) | [experiment evidence](../tools/experiments/quake2_submission_20261012/) |
| [Exact trig reuse and next CPU bottlenecks](quake2-cpu-20261014.txt) | [CPU optimization receipt](measurements/quake2-cpu-20261014.json) |
| [Vertex-cache lookup and triangle preparation](quake2-vertices-20261014.txt) | [vertex optimization receipt](measurements/quake2-vertices-20261014.json) |
| [Lighting, particles and remaining optimization trials](quake2-all-20261014.txt) | [combined optimization receipt](measurements/quake2-all-20261014.json) |

CPU percentages describe scalar-model work, not measured Vexii execution time
or Pocket FPS. GPU replay results describe the documented fixture and arrival
schedule; they omit full CPU/audio/display memory contention. Rendering
comparisons and regression checks establish their stated equivalence, while
Pocket performance still needs measurement in matching scenes.

The latest normal build (`GPU_PROFILE=0`) is staged in the local Quake2
package. Its lightmap change reduces modeled CPU work by 1.07–1.87% in the
three tested workloads. The earlier [copy attempt](measurements/quake2-performance-deployment-20261011.json)
saw a read-only mount and was blocked before modifying the card,
so this build has not been deployed. The [previous SD deployment receipt](measurements/quake2-deployment-20261011.json)
records the Oct11 menu/pacing build. Latest staged SHA-256 identities:

| Artifact | SHA-256 |
| --- | --- |
| `quake2.elf` | `325145993d027d237bb8be872bed540f8998094145d78cb8fe99ea8298155183` |
| `os30.rbf_r` | `b1083c26b99c063684b411af1299e3b820c69f025ce6ee0003f6d7d4ab93a8e4` |

The GPU migration is staged separately in `build/experimental/quake2-gpu-20261011`.
It moves eligible world transform/projection work to the geometry worker and
reduces modeled CPU work by 2.40–4.64%. Application and RTL tests pass, but no
new FPGA build meets 100 MHz timing: the best trial still has -1.038 ns setup
slack. The normal package remains unchanged, and no GPU-enabled core has been
deployed. Installing the experimental app alone does not enable the offload.
The user subsequently requested deployment with this known limitation. A
checksum-verified experimental app/core installer is now prepared under
`build/experimental/quake2-gpu-20261011/deployment`. The user reports the card
is writable locally, but this assistant session exposes its mount as read-only
and cannot write outside the repository or `/tmp`. The [deployment preflight](measurements/quake2-gpu-next-20261011/deployment-attempt.json)
therefore stopped before modifying the card. The follow-up report gives the
local install command and the measured next performance targets.

The trig application update is staged in
`build/experimental/quake2-cpu-20261014/deployment`, with the same experimental
core. Exact trig result reuse reduces modeled CPU cost by 3.18–4.83%, using
2,624 bytes of existing BSS padding. All workload outputs and four GPU RTL
color/depth samples match the fresh control. A larger UV cache was rejected
after saving under 1%. The [Oct14 report](quake2-cpu-20261014.txt) records the
tests, installer command and remaining vertex/triangle bottlenecks. The card
path is currently absent from this session; this update has not been deployed.
It retains the known FPGA timing limitation and needs a physical FPS check.

The preceding update is in `build/experimental/quake2-vertices-20261014/deployment`.
It retains the trig change and reduces modeled CPU cost by another 1.43–2.15%
through cheaper alias cache hits and reused triangle calculations. Exact
workload, targeted cache/math and four GPU color/depth checks pass. See the
[vertex report](quake2-vertices-20261014.txt) for the installer command and
evidence. It uses the same experimental core and has not been deployed.

The lighting/particle update is in `build/experimental/quake2-all-20261014/deployment`.
It adds exact lightmap sample updates and direct particle preparation, saving
another 5.35–9.23% of modeled CPU work. All five remaining areas were tested;
redundant vertex work, clipping deferral, floor assembly and two GPU wait
variants were rejected after measurement. Sixteen sanitizer groups, target
light arithmetic and four GPU color/depth comparisons pass. See the
[combined report](quake2-all-20261014.txt) for evidence and installation.
The core retains its known timing failure. The card path is absent in this
session, so this package has not been deployed.

The `quake2-other-20261014` update is **withdrawn after a physical slowdown**.
Its installer replaced an already installed `1.0.6-native6` app/core with the
older `1.0.2-gpu` pair. The CPU figures in the optimization report used an
older staged baseline, so they do not establish an improvement over the
installed game. The exact previous app, core and metadata are verified in
the deployment backup. See the [recovery report](quake2-physical-regression-20261014.txt)
for the restore command and the installer guard repair. Restore the complete
saved pair; the release should not be installed again. Future optimization
must use the actual native6/tiny-audio baseline.

Earlier reports retain the deployment state and artifact identities recorded
when they were written. Staging a package does not supersede a device deployment
receipt or establish a measured FPS gain. Generated binaries, full traces,
replay outputs and backups remain in local build/evidence directories.
The refreshed timing build is `build/diagnostics/quake2-gpuprofile.elf`;
the [performance report](quake2-performance-20261011.txt) explains how to collect
GPU wait measurements on the Pocket. It is separate from the normal package.

Focused checks, run from the Quake2 repository root:

```sh
python3 tools/check_release_packaging.py
python3 tools/check_quake2_deployment.py
python3 tools/check_quake2_renderer.py
python3 tools/check_quake2_geometry.py
python3 tools/check_quake2_textures.py . --report /tmp/q2-textures.json
python3 tools/check_quake2_gpu_profile.py . . /tmp/q2-gpu-profile-tests
```

The profiling check uses the current SDK header as both inputs to verify that
its disabled and enabled instrumentation preserves recorded polling/state
order. It does not replace the historical paired performance measurements.
