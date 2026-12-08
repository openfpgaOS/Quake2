OS25 game inventory and application alignment trials — 2026-10-15

Doom's Pocket-only 16-to-8-byte alignment trial saves 13,000 bytes of text.
A fresh GCC 16.2 control and the candidate produced identical full-color
frames for the first 240 presentations of each Doom II built-in demo (720
frames total). Over presentations 60–239, scalar-model CPU cycles fell
1.02%, 1.45% and 1.13%. This is an opt-in application trial, not a measured
Pocket FPS improvement. No application source, runtime, core, normal release,
or device in any sibling repository was modified.

All 52,662 GPU commands / 2,501,326 words were audited, including trailing
commands. Headers, order, frame assignments and every non-address word match.
Raw streams differ only in documented texture/framebuffer pointer fields:
BSS moves -16,384 bytes and gpu_fuzz_source_tex moves -13,000 bytes. Both
relocations are independently derived from ELF symbols. The comparator
rejects analogous changes in non-address fields. Every full PPM frame, game
tic, palette/depth hash, command-word count, pixel count and hazard/barrier
field matches. The added read-only command observer reproduced the original
six frames.csv files byte for byte.

The functional qsim requires two compatibility stubs for current Doom:
video_get_timing returns zero counters (the SDK's missing-service fallback)
and video_set_refresh_vtotal is a no-op. Thus these timedemo measurements
exclude physical scanout pacing, contention and audio. Frames 60–239 cover
gametics 56–235. The current-source controls include existing uncommitted
port changes and are not asserted identical to installed releases.

Duke3D's private 64-to-16/8-byte trials save 61,472/71,968 bytes of text.
They reduce executed instructions in the extracted GPU queue fixture by
about 0.71%. Whole-fixture modeled cycles change by approximately -0.33%
and -0.21%; this includes reference and assertion work and is not a game
speed measurement. No local GRP was found. Both candidates remain unselected
for gameplay. The production queue/math host tests pass 20,983,346 command
words, 1,577,358 reserve/kick/staging events, 6,097,904 divisions and 160 GPU
initialization cases. Unmodified Heretic and Hexen native controls also build;
no local IWAD was available for their gameplay validation.

All application flags retain rv32imafc / ilp32f and their existing arithmetic
and optimization settings. No fast-math, LTO, ISA, clock, or SDK change was
introduced. Only the per-game Pocket alignment override differs. A second
fresh build using scripts/build_private.py reproduces the frozen Duke16 ELF
byte for byte. Source/runtime verification checks 1,260 original files and
finds every one unchanged.

Inventory (full hashes, local changes, flags and build/test paths are in
inventory.json):
  Doom, Heretic, Hexen, Duke3D: selected OS25 f6a71e2e525d...
  Quake: OS25 f6a71e2e525d... and optional OS30; separate agent owns trials.
  Wolfenstein, SecondReality: selected OS25 843f2e363d93..., with distinct
    os.bin versions; separate work owns their candidates.
  Diablo, ScummVM: currently select OS20; no automatic OS25 migration.
  SM64: selects OS30 b1083c26b99c...; no OS25 triangle-renderer fallback.
  Diablo64, Diablo64-public, DoomN64: Nintendo 64 projects, not openfpga ports.
  Fly: Raspberry Pi/LEGO robotics project, not an openfpga game.
  SDK: default OS25 f6a71e2e525d...; no SDK repository files changed.

Build isolated controls/trials from the repository root, choosing a new output:
  python3 tools/experiments/os25_20261015/games/scripts/build_private.py \
    --source /home/alberto/Repos/Doom --game doom \
    --out /tmp/doom-os25-control
  python3 tools/experiments/os25_20261015/games/scripts/build_private.py \
    --source /home/alberto/Repos/Doom --game doom --alignment 8 \
    --out /tmp/doom-os25-align8
Use --game duke3d and --alignment 16 or 8 for Duke. Omit --alignment for a
control. Heretic/Hexen controls use the Doom source repository. The script
copies source and bundled libc inputs privately, builds only the exact ELF
target, and records input/compiler/output hashes. It cannot package or deploy.

The frozen benchmark drivers and exact commands are preserved in scripts/
and evidence/. Their --work-dir is the private per-game workspace; the saved
layout has baseline/, baseline-obj/, align8/ and align8-obj/. Doom also needs
inputs/doom.app and inputs/doom.ini.in (provided in fixtures/) plus the user's
own doom2.wad. No WAD/GRP, framebuffer captures or captured game data is included
here. qsim-functional-observer.patch applies to the pinned SDK qsim env.c;
its qualification/source hashes are in evidence/qsim-qualification.json.
The workspace used was /tmp/os25-games-20261015/games. Detailed command and
full-frame evidence remain there; compact audit results are durable here.

manifest.json pins every patch, artifact, source snapshot and result. Trial
ELFs are in build/os25-sweep/games/. They are application-only artifacts:
never replace another core merely because its filename is os25.rbf_r or
os30.rbf_r. Retain the user's actual known-fast app/core/runtime pairing.
