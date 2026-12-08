OS25 sweep and selected game source updates

Full report: docs/os25-sweep-20261015.txt (from the Quake2 repository root).

Selected updates in updates/:
  Doom: Pocket code alignment, simulated CPU improvement1.02–1.45%.
  Quake: framebuffer/texture coherency fixes, original alignment retained.
  SecondReality: one bulk palette commit, border-only clear, contiguous copy.

No new FPGA core is selected: all three fitted seeds fail100MHz setup timing.
No physical FPS claim is made. Existing Quake2/SM64 OS30 releases are preserved.
Heretic/Hexen/Wolfenstein builds passed without a selected source change.
Duke3D candidates remain unselected without a full-game GRP test.

Check all selected source files first, from this directory:
  python3 apply_updates.py --repos-root /path/to/Repos

Apply only these seven pinned source files with backups:
  python3 apply_updates.py --repos-root /path/to/Repos --apply \
    --backup /path/to/new-os25-backup

This session cannot write the sibling repositories. The helper is intended
for execution in the user's writable session; it does not deploy anything.
It rejects changed sources, validates all targets before writing, preserves
original bytes/modes, and supports idempotent reapplication. Rebuild changed
games using fresh object directories; do not rely on older cached objects.

Useful checks:
  python3 check_updates.py
  python3 check_secondreality.py --baseline /path/to/original/Graphics.cpp \
    --candidate updates/files/SecondReality/src/secondreality/Graphics/Graphics.cpp \
    --output /tmp/secondreality-host-check-new
  python3 secondreality_benchmark.py --help

Reproduction/evidence:
  core/README.txt — native three-seed FPGA sweep, all raw timing checks.
  games/README.txt — inventory, Doom/Duke trials, Heretic/Hexen controls.
  quake/README.txt — selected fixes and strict schedule/memory qualification.
  secondreality_benchmark.py — isolated presentation-code model comparison.
