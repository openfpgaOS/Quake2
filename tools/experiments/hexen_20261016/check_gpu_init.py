#!/usr/bin/env python3
"""Exercise actual Raven custom initializers with actual SDK transport helpers.

Extracted functions are compiled with bounded fake MMIO/cache services; only
the RV32 fence instruction is replaced by a host compiler memory barrier.
This is a reset/transport regression test, not an RTL or physical boot test.
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
from pathlib import Path


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def function(source, name):
    match = re.search(r"^static(?: inline)? [^;\n]*\b" + name +
                      r"\([^;]*?\)\s*\{", source, re.M)
    if not match:
        raise ValueError(f"missing function: {name}")
    depth = 1
    end = match.end()
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[match.start():end]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--doom-source", type=Path, required=True)
    parser.add_argument("--candidate-hexen", type=Path, required=True)
    parser.add_argument("--candidate-heretic", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    header_path = args.doom_source / "src/sdk/include/of_gpu.h"
    header = header_path.read_text()
    helper_names = ["_gpu_select_batch_buffer", "of_gpu_use_cpu_ring",
                    "_gpu_flush_cmd_stream", "of_gpu_fence_reached"]
    helpers = "\n".join(function(header, name) for name in helper_names)
    helpers = helpers.replace('__asm__ volatile("fence" ::: "memory");',
                              '__asm__ volatile("" ::: "memory");')
    fixture_path = Path(__file__).with_name("gpu_init_fixture.c")
    fixture = fixture_path.read_text()
    results = []
    for game in ("hexen", "heretic"):
        original = args.doom_source / f"src/{game}/{game}/r_gpu.c"
        candidate = getattr(args, "candidate_" + game)
        fixed = candidate.read_text()
        old = original.read_text()
        variants = [("candidate", fixed, True), ("original", old, False)]
        mutations = {
            "no-transport-select": ("    of_gpu_use_cpu_ring();", ""),
            "no-selection-reset": ("    _gpu_cpu_ring = 0;", ""),
            "stale-fence": ("    _gpu_fence_next = GPU_FENCE_REACHED + 1u;",
                            "    _gpu_fence_next = 1;"),
            "stale-span-header": ("    _gpu_span_hdr_valid = 0;", ""),
        }
        for name, (before, after) in mutations.items():
            if fixed.count(before) != 1:
                raise ValueError(f"mutation {name}: expected exactly one statement")
            variants.append((name, fixed.replace(before, after), False))
        for name, app, expect_pass in variants:
            funcs = helpers + "\n" + function(app, "gpu_caps_cover_range")
            funcs += "\n" + function(app, "gpu_init_for_doom")
            code = fixture.replace("/* FUNCTION_INSERTION */", funcs)
            stem = args.out / f"{game}-{name}"
            stem.with_suffix(".c").write_text(code)
            cmd = [args.cc, "-std=c11", "-O2", "-Wall", "-Wextra",
                   "-Wno-unused-function", "-fno-pie", "-no-pie",
                   "-fsanitize=undefined,address", "-fno-sanitize-recover=all",
                   str(stem.with_suffix(".c")), "-o", str(stem)]
            subprocess.run(cmd, check=True)
            run = subprocess.run([str(stem.resolve())], text=True,
                                 capture_output=True, timeout=15,
                                 env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"})
            stem.with_suffix(".log").write_text(run.stdout + run.stderr)
            if (run.returncode == 0) != expect_pass:
                raise RuntimeError(f"unexpected result {game}/{name}: " +
                                   run.stdout + run.stderr)
            if not expect_pass and "FAIL case" not in run.stderr:
                raise RuntimeError("negative failed for unrelated reason: " + run.stderr)
            results.append({"game": game, "variant": name,
                            "expected_pass": expect_pass, "returncode": run.returncode,
                            "output": (run.stdout + run.stderr).strip(),
                            "generated_source_sha256": sha(stem.with_suffix(".c")),
                            "compile_command": cmd})
    pins = {str(p.resolve()): sha(p) for p in
            [header_path, fixture_path, Path(__file__), args.candidate_hexen,
             args.candidate_heretic] +
            [args.doom_source / f"src/{g}/{g}/r_gpu.c" for g in ("hexen", "heretic")]}
    result = {"status": "PASS", "source_sha256": pins, "results": results,
              "scope": "Actual initializer/SDK transport; modeled MMIO and cache services.",
              "limits": "No RTL, actual cache-coherency, instruction timing or physical boot claim."}
    (args.out / "result.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps({"status": "PASS", "variants": len(results),
                      "result": str(args.out / "result.json")}))


if __name__ == "__main__":
    main()
