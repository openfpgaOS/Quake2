Independent lighting v3 correctness review, October 14, 2026.

No remaining source blockers after the integer-bit nonfinite guard and dynamic-light axis guards were added. review.json records coverage and limits. Source hashes identify the reviewed private candidate; the parent combined source may have unrelated emitter changes.

Reproduce the actual target oracle against the reviewed or integrated source:
  python3 run.py --repo /path/to/Quake2 --qsim-source /path/to/pinned/qsim --out /tmp/fresh-lightmap-oracle
Requires riscv64-elf-gcc, native cc, and the repository bundled RV32 libc. The output directory must not exist. The original receipt pins compiler command arguments, qsim sources and library bytes; it is not a hardware FPS measurement.

To reproduce the meaningful negative control, apply negative-axis.patch to a private source copy and run the same command with a new output directory. It must fail, as recorded at trial 32.

The guard_host.c fixture is retained only as an attempted test: the host sanitizer negative control did not distinguish deletion of the bit guard. It is NOT qualification evidence. The separate NV experiment was also rejected because accrued flags are not this renderer API contract. No broader new test requirement is implied.
