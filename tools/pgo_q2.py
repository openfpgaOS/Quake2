#!/usr/bin/env python3
"""Profile-guided optimization of the Quake II Pocket ELF (GCC -fprofile-generate/-use).

  train    build the instrumented ELF (Makefile PGO=generate), play the
           training workloads on qsim, merge the counters into the .gcda files
           next to the objects under build/pgo/obj and archive them in
           build/pgo/profile
  restore  copy build/pgo/profile back next to the objects
  build    rebuild the optimized ELF (PGO=use) from the archived profile into
           build/pgo/quake2-pgo.elf
  all      train, then build (`make -C src/quake2 pgo`)

Ported from Half-Life's tools/pgo.py. Training never plays the frames
tools/measure_q2.py measures (q2demo1 on demo2, and live play forward from
the demo1 spawn): it plays demo3 twice, with and without the mixer, and the
other two maps with different routes (turning away from the spawn view first),
all live with scripted pad input (qsim --input-script) at the measurement's
fixed 30 Hz game time. A console `wait` chain ends every run with `quit`;
Sys_Quit then calls openfpga/pgo_of.c, which writes the counters to the
console (the libgcov stream `gcov-tool merge-stream` reads, hex-encoded) and
exits.

The instrumented ELF needs only ~1.9 MiB more memory than the normal one
(64 MiB SDRAM, ~44 MiB heap), so one build instruments everything; every run
must still end in exit(0) with no console error or allocation failure.
`train --check NORMAL.elf` also plays the workloads on the normal ELF and
reports every frame the two draw differently. Expect only the console notify
line ("Player died." in demo2_live), whose lifetime is wall-clock time; any
other difference means the profile describes different paths.

The profile-use build is frame-identical to the normal one (pixels, depth,
GPU commands, audio) only because the Makefile compiles both with
-fno-associative-math -ffp-contract=off: under plain -ffast-math, the
profile's different inlining reassociates and fuses float math differently
and every 3D frame moves.
"""
import argparse
import concurrent.futures
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import measure_q2  # noqa: E402  (pak, app profile, common config)

PGO = ROOT / "build/pgo"
OBJ = PGO / "obj"
PROFILE = PGO / "profile"
TRAIN = PGO / "train"
QSIM = ROOT.parent / "Half-Life/build/qsim-gpu/qsim"

# Console waits: each holds the command buffer for at least 16 ms of
# simulated time, about one frame here; the run quits at the end.
WAITS = ('alias w10 "wait;wait;wait;wait;wait;wait;wait;wait;wait;wait"\n'
         'alias w100 "w10;w10;w10;w10;w10;w10;w10;w10;w10;w10"\n')
LIVE = measure_q2.COMMON + "set timedemo 0\nset busywait 0\n" + WAITS

# Pad scripts: frame buttons lx ly rx ry (qsim --input-script). ly<0 walks
# forward, rx turns, ry looks up/down; buttons 0x10 fire (A), 0x40 jump (X),
# 0x800 fire (R2). A route cycles through its steps, one every 30 frames.
WANDER = ((0, 0, -32767, 0, 0), (0x10, 0, -32767, 9000, 0), (0, 12000, -32767, -14000, 0),
          (0x800, 0, -20000, 0, 0), (0, -20000, -32767, 20000, 0), (0x40, 0, -32767, 0, -6000),
          (0x10, 0, -32767, -9000, 6000), (0, 0, 0, 26000, 0), (0, 0, -32767, 0, 0))
TURN = ((0, 0, 0, 30000, 0), (0, 0, -32767, 0, 0), (0, -32767, -20000, 8000, 0), (0x10, 0, -32767, 0, 0),
        (0, 0, -32767, -16000, 0), (0x40, 20000, -32767, 0, 0), (0x800, 0, 0, 12000, -4000),
        (0, 0, -32767, 0, 4000), (0, 0, 32767, -20000, 0), (0x10, 0, -32767, 0, 0))


def route(steps, frames, start=10, period=30):
    lines = []
    for i, frame in enumerate(range(start, frames, period)):
        buttons, lx, ly, rx, ry = steps[i % len(steps)]
        lines.append(f"{frame} {buttons:x} {lx} {ly} {rx} {ry}\n")
    return "".join(lines)


def live(map_name, sound, frames, steps, settings=""):
    """Live play on MAP for about FRAMES presented frames, then quit."""
    waits = "w100;" * (frames * 2 // 100)  # about two command-buffer passes per frame
    return dict(config=LIVE + settings + f'set s_initsound {sound}\nalias d1 "map {map_name}; {waits} quit"\n',
                route=route(steps, frames + 200))


WORKLOADS = {
    # demo3 (never measured) with the hardware mixer.
    "demo3_sound": live("demo3", 1, 700, WANDER),
    # demo3 again without sound (the timedemo workloads' configuration), another route.
    "demo3_quiet": live("demo3", 0, 600, TURN),
    # demo1 turned away from the measured live view first.
    "demo1_turn": live("demo1", 1, 600, TURN),
    # demo2 played live (the measured demo replays a recording of this map).
    "demo2_live": live("demo2", 0, 700, WANDER),
    # The world from far to near: the port takes that order only while the CPU
    # waits for the GPU, which never happens in the simulator.
    "demo1_large": live("demo1", 0, 400, WANDER, "set of_mode 2\nset ofgl_order 4\n"),
    "demo3_large": live("demo3", 0, 400, TURN, "set of_mode 1\nset ofgl_order 2\n"),
}
# Models and particles take other loops on a core whose geometry worker reads
# vertices without texture coordinates (GPU status bit 23). Every workload is
# played for both kinds of core. A simulator that does not know the variable
# counts the same paths twice, which changes nothing.
WORKLOADS = {name + suffix: dict(spec, env=env) for suffix, env in
             (("", {}), ("_short", {"QSIM_GEOM_SHORT": "1", "QSIM_TEX_PALETTE": "1"})) for name, spec in WORKLOADS.items()}


def app_profile(elf, cross="riscv64-elf-"):
    """measure_q2's app profile, with the depth buffer pointer's name in ELF.

    LTO may or may not privatize ofgl_zbuf (ofgl_zbuf.lto_priv.N), depending
    on how it partitions the instrumented or optimized program."""
    names = re.findall(r"^\S+ \S (ofgl_zbuf(?:\.lto_priv\.\d+)?)$",
                       subprocess.run([cross + "nm", str(elf)], capture_output=True, text=True).stdout, re.M)
    if len(names) != 1:
        raise ValueError(f"{elf}: depth buffer pointer symbols {names}")
    return measure_q2.APP.replace("*ofgl_zbuf.lto_priv.0", "*" + names[0])
GCOV_TAG_OBJECT_SUMMARY, GCOV_TAG_ARCS = 0xA1000000, 0x01A10000


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def make(mode, args, use_flags=None):
    out = PGO / f"quake2-{mode}.elf"
    command = ["make", "-C", str(ROOT / "src/quake2"), f"-j{args.jobs}", "USE_SDK_CONTAINER=0",
               f"PGO={mode}", str(OBJ / "app.elf")]
    if use_flags is not None:
        command.append(f"PGO_USE_FLAGS={use_flags}")
    print("+", " ".join(command), flush=True)
    log = PGO / f"build-{mode}.log"
    with log.open("w") as stream:
        result = subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT)
    if result.returncode:
        raise SystemExit(f"build failed, see {log}")
    shutil.copy2(OBJ / "app.elf", out)
    return out


def remove_objects():
    """Both modes rebuild every unit: -fprofile-use reads a .gcda only when it compiles."""
    for path in OBJ.rglob("*.o"):
        path.unlink()


def stream(console):
    """Decode the pgo_of.c stream from a console log."""
    begin = console.rfind("Q2_PGO_BEGIN\n")
    end = re.search(r"Q2_PGO_END units=(\d+) bytes=(\d+)", console[begin:]) if begin >= 0 else None
    if not end:
        raise ValueError("no complete Q2_PGO stream")
    body = console[begin:begin + end.start()]
    data = bytes.fromhex("".join(line[7:] for line in body.splitlines() if line.startswith("Q2_PGO ")))
    if len(data) != int(end[2]):
        raise ValueError(f"Q2_PGO stream has {len(data)} bytes, expected {end[2]}")
    return data, int(end[1])


def play(args, elf, folder, name, frames=None):
    """Run one workload on qsim; return its console text and summary."""
    spec = WORKLOADS[name]
    work = folder / name
    shutil.rmtree(work, ignore_errors=True)
    (work / "data").mkdir(parents=True)
    (work / "data/pak0.pak").symlink_to(measure_q2.PAK)
    (work / "data/config.cfg").write_text(spec["config"])
    (work / "quake2.app").write_text(app_profile(elf))
    (work / "quake2.ini").write_text(measure_q2.INI)
    (work / "input.txt").write_text(spec["route"].lstrip())
    shutil.copy2(elf, work / "quake2.elf")
    cmd = [str(args.qsim), str(work / "quake2.elf"), "--out", str(work / "run"), "--app", str(work / "quake2.app"),
           "--data-dir", str(work / "data"), "--input-script", str(work / "input.txt"), "--quiet",
           "--mem", "strict", "--seed-mem", "197", "--gpu-sched", "eager", "--label", name,
           "--frames", str(frames or 2000), "--max-insns", "200000000000"]
    with (work / "qsim.log").open("w") as log:
        subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, timeout=7200, env={**os.environ, **spec["env"]})
    summary = json.loads((work / "run/summary.json").read_text())
    console = (work / "run/console.log").read_text(errors="replace")
    errors = [l for l in console.splitlines() if "Error:" in l or "ERROR:" in l or "unable to allocate" in l]
    if errors:
        raise ValueError(f"{name}: console errors {errors[:3]}, see {work / 'run/console.log'}")
    if frames is None and "Q2_PGO_END" not in console:
        raise ValueError(f"{name}: no profile dump ({summary.get('stop_reason')}), see {work}")
    return console, summary


def frame_hashes(run):
    return [(r["hash_px"], r["hash_z"]) for r in csv.DictReader((run / "frames.csv").open())]


def gcda_files(root):
    return sorted(p for p in root.rglob("*.gcda") if p.is_file())


def gcda_records(data):
    """(offset, tag, signed length) of each record after the 16-byte header."""
    offset = 16
    while offset + 8 <= len(data):
        tag, length = struct.unpack_from("<Ii", data, offset)
        yield offset, tag, length
        offset += 8 + max(length, 0)  # GCC writes all-zero counters as a negative length


def fix_summaries(files, runs):
    """Give every .gcda the object summary libgcov would have written.

    __gcov_info_to_gcda leaves the summary empty (runs=0, sum_max=0), and GCC
    16's LTO crashes reading such a profile. libgcov's own summary counts the
    runs and the largest arc counter in the whole program, which is the same
    in every file.

    The header's stamp is the instrumented compile's clock tick, and
    -fprofile-use seeds its generation counter from it, which moves code
    around. A stamp derived from the file name makes the optimized build
    depend on the counts alone.
    """
    largest = 0
    images = {path: bytearray(path.read_bytes()) for path in files}
    for data in images.values():
        for offset, tag, length in gcda_records(data):
            if tag == GCOV_TAG_ARCS and length > 0:
                counts = struct.unpack_from(f"<{length // 8}q", data, offset + 8)
                largest = max(largest, *counts)
    for path, data in images.items():
        offset, tag, length = next(gcda_records(data))
        if tag != GCOV_TAG_OBJECT_SUMMARY or length != 8:
            raise ValueError(f"{path}: unexpected .gcda layout")
        struct.pack_into("<II", data, offset + 8, runs, min(largest, 0xFFFFFFFF))
        struct.pack_into("<I", data, 8, zlib.crc32(str(path.relative_to(OBJ)).encode()))
        path.write_bytes(data)
    return largest


def train(args):
    tool = args.cross + "gcov-tool"
    for path in gcda_files(OBJ):
        path.unlink()
    shutil.rmtree(TRAIN, ignore_errors=True)
    TRAIN.mkdir(parents=True)
    remove_objects()
    elf = make("generate", args)
    frozen = TRAIN / "quake2-generate.elf"
    shutil.copy2(elf, frozen)
    manifest = {"workloads": WORKLOADS, "qsim": str(args.qsim), "qsim_sha256": sha256(args.qsim),
                "pak_sha256": sha256(measure_q2.PAK), "elf_sha256": sha256(frozen), "runs": {}}
    with concurrent.futures.ThreadPoolExecutor(args.runs) as pool:
        results = dict(zip(WORKLOADS, pool.map(lambda n: play(args, frozen, TRAIN, n), WORKLOADS)))
    for name, (console, summary) in results.items():
        data, units = stream(console)
        path = TRAIN / f"{name}.gcfn"
        path.write_bytes(data)
        subprocess.run([tool, "merge-stream", str(path)], check=True, stdout=subprocess.DEVNULL)
        (TRAIN / name / "run/console.log").write_text(re.sub(r"Q2_PGO [0-9a-f]+\n", "", console))
        info = dict(frames=summary["frames"], stop_reason=summary.get("stop_reason"), units=units,
                    stream_bytes=len(data), stream_sha256=hashlib.sha256(data).hexdigest())
        manifest["runs"][name] = info
        print(f"  {name}: {info['frames']} frames, {units} units, {len(data)} bytes", flush=True)
    if args.check:
        check(args, results)
    shutil.rmtree(PROFILE, ignore_errors=True)
    files = gcda_files(OBJ)
    if not files:
        raise SystemExit("no .gcda files were merged")
    manifest["sum_max"] = fix_summaries(files, len(WORKLOADS))
    for path in files:
        target = PROFILE / path.relative_to(OBJ)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, target)
    manifest["gcda_files"] = len(files)
    manifest["gcda_sha256"] = hashlib.sha256(b"".join(
        str(p.relative_to(OBJ)).encode() + b"\0" + p.read_bytes() for p in files)).hexdigest()
    (PROFILE / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"{len(files)} .gcda files in {PROFILE}")


def check(args, results):
    """The normal ELF must draw the frames the instrumented one drew."""
    normal = args.check.resolve()
    folder = TRAIN / "check"
    with concurrent.futures.ThreadPoolExecutor(args.runs) as pool:
        list(pool.map(lambda n: play(args, normal, folder, n, results[n][1]["frames"]), WORKLOADS))
    for name in WORKLOADS:
        a = frame_hashes(TRAIN / name / "run")
        b = frame_hashes(folder / name / "run")
        n = min(len(a), len(b))
        same = sum(1 for x, y in zip(a[:n], b[:n]) if x == y)
        print(f"  check {name}: {same}/{n} frames identical to {normal.name}", flush=True)
        if same != n:
            print(f"  WARNING {name}: the instrumented ELF draws {n - same} frames differently", flush=True)


def restore(args):
    files = gcda_files(PROFILE)
    if not files:
        raise SystemExit(f"no profile in {PROFILE}; run tools/pgo_q2.py train")
    for path in gcda_files(OBJ):
        path.unlink()
    for path in files:
        target = OBJ / path.relative_to(PROFILE)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, target)
    return len(files)


def build(args):
    count = restore(args)
    remove_objects()
    elf = make("use", args, args.use_flags)
    target = PGO / "quake2-pgo.elf"
    shutil.copy2(elf, target)
    out = subprocess.run([args.cross + "size", "-A", str(target)], capture_output=True, text=True).stdout
    sizes = {m[1]: int(m[2]) for m in re.finditer(r"^(\.\S+)\s+(\d+)", out, re.M)}
    fast = sizes.get(".app_fasttext", 0) + sizes.get(".app_fastdata", 0)
    print(f"{target}: {count} profiles, .text {sizes.get('.text')} bytes, BRAM {fast}/14336 bytes")
    if fast > 14336:
        raise SystemExit("OF_FASTTEXT code outgrew the app BRAM")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=("train", "restore", "build", "all"))
    parser.add_argument("--qsim", type=Path, default=QSIM, help="simulator (default: the release-core model)")
    parser.add_argument("--cross", default="riscv64-elf-")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4, help="compile jobs")
    parser.add_argument("--runs", type=int, default=4, help="parallel qsim runs")
    parser.add_argument("--check", type=Path, metavar="ELF",
                        help="train: also play the workloads on this normal ELF and require identical frames")
    parser.add_argument("--use-flags", help="override PGO_USE_FLAGS (build)")
    args = parser.parse_args()
    args.qsim = args.qsim.resolve()
    PGO.mkdir(parents=True, exist_ok=True)
    if args.command == "restore":
        print(f"{restore(args)} profiles restored")
    elif args.command == "all":
        train(args)
        build(args)
    else:
        {"train": train, "build": build}[args.command](args)


if __name__ == "__main__":
    main()
