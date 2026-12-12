#!/usr/bin/env python3
"""Check exact trig-cache results with the real bundled RV32 math library.

Requires an existing qsim CPU source tree and native/RV32 C compilers. Builds
only in --out, records source/tool/command identities, and leaves qsim untouched.
The strict oracle and release-flags candidate are linked together with LTO.
This tests RV32 results, frm/fflags and errno; it is not a Pocket performance or
physical-FPU test. The guest supplies an errno integer instead of OS/TLS startup.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
QSIM_UNITS = ("cpu", "fpu", "cache", "prof", "qelf", "lint")
RESULT_FIELDS = (
    "magic", "comparisons", "failures", "first_input_bits", "first_frm",
    "first_operation", "first_initial_fflags", "first_initial_errno",
    "expected_result_bits", "actual_result_bits", "expected_fcsr", "actual_fcsr",
    "expected_errno", "actual_errno", "reserved", "hits", "misses", "bypasses",
)
NEGATIVE_SOURCE = r"""/* Deliberately broken result-only cache: misses flags on hits. */
#include <stdint.h>
#include <string.h>
#include <math.h>
#undef sinf
#undef cosf
#undef tanf
unsigned ofq2_trig_hits,ofq2_trig_misses,ofq2_trig_bypasses;
static uint32_t key[3],result[3],valid;
void OFQ2_TrigReset(void) { valid=0; ofq2_trig_hits=ofq2_trig_misses=ofq2_trig_bypasses=0; }
static float bad(float x, unsigned op)
{
    uint32_t bits; memcpy(&bits,&x,4);
    if ((valid&(1u<<op)) && key[op]==bits) {
        ofq2_trig_hits++;
        memcpy(&x,&result[op],4);
        return x;
    }
    ofq2_trig_misses++;
    static float (*volatile funcs[3])(float)={sinf,cosf,tanf};
    float y=funcs[op](x);
    key[op]=bits;memcpy(&result[op],&y,4);valid|=1u<<op;
    return y;
}
float OFQ2_Sinf(float x) { return bad(x,0); }
float OFQ2_Cosf(float x) { return bad(x,1); }
float OFQ2_Tanf(float x) { return bad(x,2); }
"""
HOST_SOURCE = r"""/* Non-RISC-V calls keep normal libm routing. */
#include <stdint.h>
#include <string.h>
#include <math.h>
#if defined(sinf) || defined(cosf) || defined(tanf)
#error Native builds must not route float trig to the RISC-V cache
#endif
extern float OFQ2_Sinf(float), OFQ2_Cosf(float), OFQ2_Tanf(float);
int main(void)
{
    float (*volatile original[3])(float) = {sinf,cosf,tanf};
    float (*volatile exported[3])(float) = {OFQ2_Sinf,OFQ2_Cosf,OFQ2_Tanf};
    const uint32_t inputs[] = {0,0x80000000u,0x3f000000u,0x3f800000u,
                              0xbf800000u,0x477fffffu,0x47800000u};
    for (unsigned op=0;op<3;op++)
        for (unsigned i=0;i<sizeof(inputs)/sizeof(inputs[0]);i++) {
            float x; uint32_t a,b; memcpy(&x,&inputs[i],4);
            float av=original[op](x), bv=exported[op](x);
            memcpy(&a,&av,4); memcpy(&b,&bv,4);
            if (a!=b) return 1;
        }
    return 0;
}
"""


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qsim-source", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--source", type=Path,
                        default=ROOT / "src/quake2/openfpga/of_trig.c")
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    parser.add_argument("--cross-cc", default=(
        shutil.which("riscv64-unknown-elf-gcc") or "riscv64-elf-gcc"))
    args = parser.parse_args()
    out, qsim, source = args.out.resolve(), args.qsim_source.resolve(), args.source.resolve()
    out.mkdir(parents=True, exist_ok=True)
    # Keep evidence immutable: reruns must choose a fresh directory.
    if any(out.iterdir()):
        parser.error("--out must be an empty directory")
    sdk = ROOT / "src/sdk"
    math_header = source.parent.parent / "src/common/header/of_mathf.h"
    fast_header = source.parent / "of_trig_fast.h"
    inputs = [source, math_header, Path(__file__).resolve(),
              ROOT / "tools/tests/quake2_trig_oracle.c",
              ROOT / "tools/tests/quake2_trig_runner.c",
              sdk / "musl/lib/libc.a", sdk / "musl/lib/libm.a", sdk / "app.ld",
              fast_header]
    inputs += [qsim / (unit + ".c") for unit in QSIM_UNITS]
    inputs += sorted(qsim.glob("*.h"))
    pins = {str(path): digest(path) for path in inputs}
    commands = []

    def execute(command, check=True):
        commands.append(command)
        result = subprocess.run(command, text=True, capture_output=True)
        with (out / "commands.log").open("a") as log:
            log.write(json.dumps(command) + "\n" + result.stdout + result.stderr)
        if check and result.returncode:
            raise RuntimeError("Command failed; see " + str(out / "commands.log"))
        return result

    for original, name in ((source, "candidate.c"), (math_header, "of_mathf.h"),
                           (inputs[3], "oracle.c"), (inputs[4], "runner.c"),
                           (fast_header, "of_trig_fast.h")):
        shutil.copyfile(original, out / name)
    (out / "negative.c").write_text(NEGATIVE_SOURCE)
    (out / "host.c").write_text(HOST_SOURCE)
    versions = {compiler: execute([compiler, "--version"]).stdout.splitlines()[0]
                for compiler in (args.cc, args.cross_cc)}
    libgcc = Path(execute([args.cross_cc, "-march=rv32imafc", "-mabi=ilp32f",
                          "-print-libgcc-file-name"]).stdout.strip()).resolve()
    pins[str(libgcc)] = digest(libgcc)
    for header in sorted((sdk / "musl/include").rglob("*.h")):
        pins[str(header)] = digest(header)
    host_common = [args.cc, "-O3", "-flto=auto", "-DOF_PC", "-DYQ2_OPENFPGA=1",
                   "-include", str(out / "of_mathf.h")]
    execute(host_common + ["-ffast-math", "-fno-math-errno", "-fno-trapping-math",
                          "-c", str(out / "candidate.c"), "-o", str(out / "host-wrapper.o")])
    execute(host_common + ["-fno-fast-math", "-fno-builtin", "-c", str(out / "host.c"),
                          "-o", str(out / "host-test.o")])
    execute([args.cc, "-O3", "-flto=auto", str(out / "host-wrapper.o"),
             str(out / "host-test.o"), "-lm", "-o", str(out / "host-test")])
    execute([str(out / "host-test")])
    execute([args.cc, "-O2", "-march=native", "-std=gnu11",
             "-fno-strict-aliasing", "-ffp-contract=off", "-fno-fast-math",
             "-fno-math-errno", "-I" + str(qsim), str(out / "runner.c"),
             *[str(qsim / (unit + ".c")) for unit in QSIM_UNITS],
             "-lm", "-o", str(out / "runner")])
    base = [args.cross_cc, "-march=rv32imafc", "-mabi=ilp32f", "-O3",
            "-flto=auto", "-nostdinc", "-I" + str(sdk / "include"),
            "-isystem", str(sdk / "musl/include")]
    results = {}
    for label in ("baseline", "candidate", "negative"):
        objects, definitions = [], []
        if label != "baseline":
            obj = out / (label + "-wrapper.o")
            execute(base + ["-std=gnu11", "-fcommon", "-fno-strict-aliasing", "-fwrapv",
                           "-ffast-math", "-fno-math-errno", "-fno-trapping-math",
                           "-fsingle-precision-constant", "-falign-functions=64",
                           "-falign-loops=8", "-DYQ2_OPENFPGA=1", "-DOFQ2_TRIG_TEST=1",
                           "-include", str(out / "of_mathf.h"), "-c",
                           str(out / (label + ".c")), "-o", str(obj)])
            objects.append(str(obj))
            definitions = ["-DREVIEW_SIN=OFQ2_Sinf", "-DREVIEW_COS=OFQ2_Cosf",
                           "-DREVIEW_TAN=OFQ2_Tanf", "-DREVIEW_CANDIDATE=1"]
        obj = out / (label + "-oracle.o")
        execute(base + ["-fno-fast-math", "-fno-builtin", "-frounding-math"] +
                definitions + ["-c", str(out / "oracle.c"), "-o", str(obj)])
        objects.append(str(obj))
        elf = out / (label + ".elf")
        execute(base + ["-nostdlib", "-static", "-Wl,--gc-sections",
                       "-Wl,--no-warn-rwx-segments", "-Wl,-e,review_test_main",
                       "-T", str(sdk / "app.ld")] + objects +
                ["-L" + str(sdk / "musl/lib"), "-Wl,--start-group", "-lc", "-lm",
                 "-lgcc", "-Wl,--end-group", "-o", str(elf)])
        run = execute([str(out / "runner"), str(elf)], check=False)
        result = json.loads(run.stdout)
        result.update(returncode=run.returncode, elf_sha256=digest(elf),
                      fields=dict(zip(RESULT_FIELDS, result.pop("result"))))
        results[label] = result
    stable = all(digest(Path(path)) == expected for path, expected in pins.items())
    control_ok = all(results[label]["returncode"] == 0 and
                     results[label]["fields"]["failures"] == 0
                     for label in ("baseline", "candidate"))
    control_ok = control_ok and results["baseline"]["fields"]["comparisons"] > 0 and all(
        results[label]["fields"]["comparisons"] == results["baseline"]["fields"]["comparisons"]
        for label in ("candidate", "negative"))
    negative = results["negative"]
    negative_ok = (negative["returncode"] == 1 and negative["trap_cause"] == 3 and
                   negative["fields"]["magic"] == 0x514d4154 and
                   negative["fields"]["failures"] > 1 and
                   negative["fields"]["expected_fcsr"] != negative["fields"]["actual_fcsr"])
    passed = stable and control_ok and negative_ok
    receipt = dict(passed=passed, source_files_unchanged=stable,
                   native_source_and_header_passed=True,
                   negative_control_rejected_for_flags=negative_ok,
                   source_sha256=pins, tools=versions, commands=commands, results=results,
                   limitations=["Pinned qsim RV32 arithmetic; not physical Vexii FPU behavior.",
                                "Real bundled libm with errno integer shim instead of OS/TLS startup.",
                                "Test counters enabled; full-game command/frame parity is separate."])
    (out / "result.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(("PASS" if passed else "FAIL") + ": " +
          str(results["candidate"]["fields"]["comparisons"]) +
          " RV32 trig comparisons; baseline and negative control; " + str(out / "result.json"))
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
