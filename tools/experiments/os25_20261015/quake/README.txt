Quake / OS25 review and isolated sweep, 2026-10-15

Selection: coherency.patch only. Keep the existing 64-byte loop alignment.
No sibling source, installed release, FPGA bitstream or SD card was changed.

The initial four-way alignment screen used current Quake source, current SDK
qsim, native riscv64-elf GCC 16.2.0, bundled SDK libc and the pinned RV32 libgcc.
All configurations retain the engine's existing O3, LTO and fast-math flags.
Original demo1 modeled cycle changes versus default were -0.84% for loop16,
-1.21% for loop8 and -0.85% for function16/loop8. These did not establish a
safe release: the broader matrix exposed pre-existing cache/ordering defects.
An identical original ELF repeats its fx2 failure exactly; this was not host
timing noise. The legacy gate excludes reference-racy frames, so its PASS was
not accepted as unconditional equivalence.

The selected five-file patch fixes three concrete ownership boundaries:
  * Replace the render-stack water target with a dedicated cache-line-aligned
    target. GPU and CPU rasterizers write through its uncached alias. Before
    the CPU warp reads it, retire pending GPU commands and invalidate only
    this dedicated cached readback range.
  * Retire color-only GPU work before CPU particles, even when the separate
    pending-depth-write flag is already clear.
  * Retire outstanding texture references and invalidate the GPU texture cache
    before the allocator moves or frees cached pictures.
The existing ready/pending guards avoid unconditional GPU waits when idle.
No broad surface-cache tracking rewrite, arithmetic change, rendering quality
reduction, default effect change or GPU ABI change is included.

Water storage is 320*200 = 64,000 bytes (62.5 KiB), not 64 KiB. The patch moves
that allocation from each render call's stack to permanent aligned BSS. In
these exact LTO builds net BSS grows 55,872 bytes because section padding also
changes: 6,349,220 -> 6,405,092 bytes. Text changes 538,464 -> 537,248 bytes.
The OS loader initializes BSS through the uncached alias; there is no dirty
cached initialization left to overwrite the first GPU writes.

Full fixed64/fixed8 qualification:
  demo1, demo2, demo3, effects-enabled demo2 (fx2), and scripted live play1;
  eager-lint, lazy-lint, eager-strict, lazy-strict, and seeded eager-lint;
  25 paired runs / 25,935 paired frames / 51,870 total frames.
All complete color, depth and palette hashes agree between fixed64 and fixed8.
Each fixed ELF also agrees across all five execution/memory modes. Actual
coherency hazards and ring overflows are zero, with zero reference exclusions.
The unchanged 928 conservative advisory texture observations are disclosed in
strict-gate.json; they are not actual hazards and were not counted as zero.
GPU command-word hashes differ because ELF-dependent addresses differ.

The normal demo1/demo2/demo3/play1 eager outputs match the original byte-buffer
hashes on every frame. Effects-enabled fx2 deliberately corrects 20 eager-lint
frames; original fx2 already records 272,741 actual coherency hazards there.
Its strict-mode and delayed-execution defects are larger. The fixed result is
independent of all tested schedules, cache semantics and initial-memory seed.
These are complete-buffer hashes, not a retained byte-for-byte pixel archive.

Final fresh profiling pins the same heap for original, fixed64 and fixed8.
Values below are modeled CPU cycles in the measurement window, excluding boot:
                  fixed64 vs original     fixed8 vs fixed64
  demo1                 -0.170%                  +1.211%
  demo2                 -0.244%                  +0.879%
  demo3                 -0.642%                  +1.723%
  fx2                   -2.096%                  +0.744%
  play1                 +0.143%                  +0.645%
The default-workload shifts are mostly within layout noise. The smaller-loop
variant is rejected because it regresses every final workload. Initial gains
must not be added to the coherency-fix result. fx2 timing compares corrected
behavior to faulty behavior, so it is not an equal-image speedup claim.

Selected tested ELF:
  /tmp/os25-quake-20261015/obj-fixed64/app.elf
  SHA256 62e7f54943f575f04f82ca1d69b1ed097e908642f93600ec67b505ce796f1f1e
Selected private source: /tmp/os25-quake-20261015/fixed-source
Its private Makefile has an empty-by-default alignment experiment variable;
that addition is not part of the selected five-file patch.

Reproduction (requires user-supplied registered PAK0.PAK and PAK1.PAK):
  python3 reproduce.py --source /path/to/Quake \
    --qsim-source /path/to/openfpgaSDK/tools/qsim \
    --data-dir /path/to/id1 --out /tmp/new-quake-os25-run --jobs 2 --profile
The helper verifies all 667 source and 92 qsim input pins, copies them privately,
builds all six configurations without invoking release/copy, runs the complete
fixed-pair gate and optionally profiles all five workloads. Source generation
and patch application were independently replayed and reproduce tested bytes;
the helper's full build orchestration was not rerun after packaging. Actual
component commands, output hashes and profile summaries are retained here.
Build timestamps may change future ELF hashes; qsim normalizes the displayed
build-date string. A different compiler/source requires fresh qualification.

check_gate.py is stricter than the SDK gate: it checks all 65 A/B and cross-mode
comparisons directly, accepts no reference races and rejects actual hazards.
It passed the fixed matrix and rejected the original matrix as a negative
control. preservation.json verifies all original source/release pins intact.

Limits: qsim estimates CPU instructions, caches and branch prediction; its
GPU scheduling extremes and cache model test software ownership, not FPGA
place-and-route timing, physical display pacing, real audio underruns or device
FPS. It models OS25 palette/span semantics and the current CPU cache setup.
No new core was built or claimed qualified by this experiment. SM64 remains
on its approved OS30 core because OS25 lacks required triangle capabilities.
