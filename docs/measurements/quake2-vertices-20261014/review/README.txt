Independent renderer review — 2026-10-14

No correctness blocker found in the selected alias v2 + emitter reuse v1.
review.json contains the exact scope, source/ELF pins and limitations.

This folder is a small replay source bundle. It deliberately omits generated
executables, 700KB packet traces and SDK/qsim copies. The source snapshot and
qsim/libc pins are recorded in the result JSONs and parent task provenance.
baseline-of_gl1.c is the frozen pre-change renderer. vertex-v2.patch and
combined.patch reconstruct the reviewed candidates from that file. The
production source must hash to 9daf5977fb0fbf037248faea79e50a273fa9bb64e122ec259e196a55f5824fa2
for the archived integrated results to apply unchanged.

Set REVIEW to this folder, REPO to the repository and QSIM to the pinned qsim
source directory (containing cpu.c, fpu.c, cache.c, prof.c, qelf.c, lint.c).
Use fresh --out directories; scripts refuse to overwrite an existing run.

python3 "$REVIEW/run_alias_stress.py" --repo "$REPO" --out /tmp/q2-alias-review
python3 "$REVIEW/run_packet_oracle.py" --repo "$REPO" --qsim-source "$QSIM" --out /tmp/q2-packet-review

Both scripts accept --baseline and --candidate paths. The alias runner also
accepts an optional --combined source. To reconstruct a candidate independent
of later production edits, use the system patch utility, for example:

patch -o /tmp/q2-reviewed-combined.c "$REVIEW/baseline-of_gl1.c" "$REVIEW/combined.patch"

Then pass --candidate /tmp/q2-reviewed-combined.c. Host test needs cc with
ASan/UBSan. Target test needs riscv64-elf-gcc with RV32 ilp32f multilib and the
repository SDK bundled libc. It uses real release math/LTO flags on compared
functions. The final packet_oracle.c also checks preseeded and accrued fcsr,
incorporating the packing agent's independently passing FCSR extension.

renderer_mock.c is a frozen copy of the existing repository renderer test.
The additional fixture compares separate processes so reference draws cannot
refresh the candidate's cache. Broken wrap-clear and UV-invalidation controls
must differ from baseline. This fixture is an evidence replay, not a second
permanent copy of the entire production test suite.
