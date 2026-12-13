#!/usr/bin/env python3
"""Exhaustively compare the integer sinf/cosf (of_trig_fast.h) with musl.

Compiles the unmodified musl 1.2.5 sources (sinf.c, cosf.c, __sindf.c,
__cosdf.c, __rem_pio2f.c, __rem_pio2_large.c) for the host with renamed
symbols and a minimal libm.h shim, then runs all 2^32 inputs for both
operations in parallel. Host doubles are IEEE binary64 with round-to-nearest
and no contraction, which is what libgcc soft-double computes on rv32imafc.
"""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
# musl 1.2.5 sources: OF_MUSL_SRC, or the openfpgaCore checkout next to this one.
MUSL = Path(os.environ.get("OF_MUSL_SRC",
                           ROOT.parent / "openfpgaCore/src/firmware/musl/build/musl-1.2.5"))
FILES = ("sinf.c", "cosf.c", "__sindf.c", "__cosdf.c", "__rem_pio2f.c",
         "__rem_pio2_large.c")
SHIM = r"""#include <float.h>
#include <stdint.h>
/* No <math.h>: the renaming macros would collide with glibc's declarations. */
typedef double double_t;
#define M_PI_2 1.57079632679489661923
double scalbn(double, int);
double floor(double);
#define GET_FLOAT_WORD(w,d) do { union {float f; uint32_t i;} __u; __u.f=(d); (w)=__u.i; } while (0)
#define FORCE_EVAL(x) do { volatile float __y = (x); (void)__y; } while (0)
#define predict_false(x) __builtin_expect(x, 0)
float __sindf(double), __cosdf(double);
int __rem_pio2f(float, double *);
int __rem_pio2_large(double *, double *, int, int, int);
"""
RENAME = ["-Dsinf=musl_sinf", "-Dcosf=musl_cosf", "-D__sindf=musl___sindf",
          "-D__cosdf=musl___cosdf", "-D__rem_pio2f=musl___rem_pio2f",
          "-D__rem_pio2_large=musl___rem_pio2_large"]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--musl", type=Path, default=MUSL)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--cc", default=os.environ.get("CC", "cc"))
    args = ap.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    (out / "libm.h").write_text(SHIM)
    math = args.musl / "src/math"
    for name in FILES:
        print(name, hashlib.sha256((math / name).read_bytes()).hexdigest(), flush=True)
    objs = []
    for name in FILES:
        obj = out / (name + ".o")
        subprocess.run([args.cc, "-O2", "-fno-fast-math", "-ffp-contract=off",
                        "-fno-builtin", "-frounding-math", "-I", str(out)] + RENAME +
                       ["-c", str(math / name), "-o", str(obj)], check=True)
        objs.append(str(obj))
    header = ROOT / "src/quake2/openfpga/of_trig_fast.h"
    print(header.name, hashlib.sha256(header.read_bytes()).hexdigest(), flush=True)

    def build(name, defines):
        exe = out / name
        subprocess.run([args.cc, "-O2", "-fopenmp", "-fno-fast-math", "-ffp-contract=off",
                        "-I", str(header.parent)] + defines +
                       [str(ROOT / "tools/tests/quake2_trigfast_exhaustive.c")] + objs +
                       ["-lm", "-o", str(exe)], check=True)
        return exe

    # Negative control: without the rounding margin some inputs must fail,
    # proving the comparison can see a wrong answer.
    print("negative control (margin 0, must FAIL):", flush=True)
    negative = subprocess.run([str(build("trigfast_negative", ["-DOFQ2_TRIG_MARGIN=0"]))])
    print("candidate:", flush=True)
    result = subprocess.run([str(build("trigfast_exhaustive", []))])
    if negative.returncode == 0:
        print("FAIL: negative control was not rejected")
        return 1
    return result.returncode


if __name__ == "__main__":
    sys.exit(main())
