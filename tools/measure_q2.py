#!/usr/bin/env python3
"""Measure the Quake2 ELF in qsim against frozen controls.

The simulator models the standard os30 of SDK 0.9.10 (the Half-Life GPU
profile at 95 MHz): wide geometry, the fragment unit, fan and indexed fetch,
fast textures and the hardware mixer. It rasterizes GPU output, so per-frame
pixel and depth hashes cover the 3D scene.

  measure_q2.py record  --elf CONTROL.elf --out runs/control
  measure_q2.py compare --elf CANDIDATE.elf --control runs/control --out runs/cand

--qsim PATH runs another simulator build (for example a core variant with the
lightmap unit or the material shader); --cvar NAME=VALUE appends "set NAME
VALUE" to every workload's config; --ppm-every K also saves every K-th frame
as out/<workload>/run/ppm/frame_N.ppm for image comparisons.

A candidate passes a workload only when every frame's pixel hash, depth hash
and GPU pixel count match the control, the hardware-mixer and stream PCM
hashes match, the strict memory model finds no coherency hazard and the GPU
ring never overflows. --allow-command-changes permits a different command
stream (word counts and command hashes) as long as all of that holds.
--allow-gpu-work-changes also permits a different GPU pixel count, for a
change that moves drawing between the CPU and the GPU: the frame's pixels
and depth must still be identical.

Reported cost is the mean modelled CPU cycles per frame over the steady
window (frames after the warm-up), at 95 MHz. Differences under about 0.5%
can be code placement.
"""
import argparse
import csv
import hashlib
import json
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
QSIM = ROOT / "build/qsim-os30/qsim"
# The measured demo pak: Q2_DEMO_PAK, or the frozen copy in the openfpgaCore
# checkout next to this one.
PAK = Path(os.environ.get("Q2_DEMO_PAK", ROOT.parent / "openfpgaCore/docs/measurements/quake2-optimize-20261008/demo-screen-v2/data/pak0.pak"))
MHZ = 95.0
WARMUP = 20

# fixedtime pins every frame to 30 Hz of game time, so the picture never
# depends on how fast the modelled CPU is (the demo's first frames and the
# console retraction otherwise follow simulated wall time).
COMMON = "set ofgl_bisect 0\nset cl_showfps 0\nset logfile 0\nset fixedtime 33334\n"
WORKLOADS = {
    # q2demo1 played as fast as the renderer allows, no sound.
    "main": (360, COMMON + 'set timedemo 1\nset s_initsound 0\nalias d1 "demomap q2demo1.dm2"\n'),
    # the same demo with the hardware mixer.
    "sound": (200, COMMON + 'set timedemo 1\nset s_initsound 1\nalias d1 "demomap q2demo1.dm2"\n'),
    # live play from the demo1 spawn, walking forward, fixed 30 Hz steps.
    "live": (160, COMMON + 'set timedemo 0\nset busywait 0\nset s_initsound 1\n'
                           'alias d1 "map demo1; +forward"\n'),
}
APP = """name = Quake2
elf_name = quake2.elf
frame_symbol = r_framecount
slot = 1 os.bin stub:135400
slot = 2 quake2.ini config:quake2.ini
slot = 3 quake2.elf stub:876096
slot = 4 pak0.pak data:pak0.pak
slot = 8 config.cfg data:config.cfg
error_line = unable to allocate|Error:|ERROR:
zbuffer_symbol = *ofgl_zbuf.lto_priv.0
"""
# zbuffer_symbol: hash_z covers clears of the real depth buffer only. Without
# it qsim treats every full-width clear as a depth clear, including colour
# clears, whose stale contents depend on the order buffers are reused.
INI = "[os]\nELF=quake2.elf\nARGS=\n"
FRAME_KEYS = ("hash_px", "hash_z", "gpu_pixels")
COMMAND_KEYS = ("gpu_cmd_words", "hash_cmd")


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def run_one(elf, out, workload, cvars=(), ppm_every=0):
    frames, config = WORKLOADS[workload]
    config += "".join(f"set {k} {v}\n" for k, v in cvars)
    work = out / workload
    if work.exists():
        shutil.rmtree(work)
    (work / "data").mkdir(parents=True)
    (work / "data/pak0.pak").symlink_to(PAK)
    (work / "data/config.cfg").write_text(config)
    (work / "quake2.app").write_text(APP)
    (work / "quake2.ini").write_text(INI)
    shutil.copy2(elf, work / "quake2.elf")
    cmd = [str(QSIM), str(work / "quake2.elf"), "--out", str(work / "run"), "--app", str(work / "quake2.app"),
           "--data-dir", str(work / "data"), "--frames", str(frames), "--profile", "--quiet",
           "--mem", "strict", "--seed-mem", "197", "--gpu-sched", "eager", "--label", workload]
    if ppm_every:
        cmd += ["--ppm-every", str(ppm_every)]
    log = (work / "qsim.log").open("w")
    rc = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT).returncode
    summary = json.loads((work / "run/summary.json").read_text())
    rows = list(csv.DictReader((work / "run/frames.csv").open()))
    steady = rows[WARMUP:]
    cycles = sum(int(r["est_cycles"]) for r in steady) / len(steady)
    words = sum(int(r["gpu_cmd_words"]) for r in steady) / len(steady)
    hw = summary.get("hardware_audio") or {}
    events = {k: hw.get(k) for k in ("starts", "stops", "ends", "rejected", "peak", "sum_peak", "clipped", "errors")}
    result = {
        "workload": workload, "rc": rc, "stop_reason": summary.get("stop_reason"),
        "frames": len(rows), "steady_frames": len(steady),
        "cycles_per_frame": cycles, "ms_per_frame": cycles / (MHZ * 1000.0), "words_per_frame": words,
        "audio_pcm_fnv64": summary.get("audio_pcm_fnv64"), "hw_audio_hash": hw.get("hash"),
        "hw_audio_samples": hw.get("output_samples"), "hw_audio_events": events,
        "mem_hazards": sum(int(r["mem_hazards"]) for r in rows),
        "ring_overflows": summary.get("gpu_sync", {}).get("ring_overflows"),
        "unsafe_textures": {k: v for k, v in summary.get("fast_textures", {}).items() if k.startswith("unsafe")},
        "heap_reserved_peak": summary.get("heap_reserved_peak"), "bss_end": summary.get("bss_end"),
        "console_errors": [l for l in (work / "run/console.log").read_text(errors="replace").splitlines()
                           if "Error:" in l or "ERROR:" in l or "unable to allocate" in l],
    }
    (work / "result.json").write_text(json.dumps(result, indent=1))
    return result, rows


def run_all(elf, out, workloads, jobs, cvars=(), ppm_every=0):
    out.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        done = dict(zip(workloads, pool.map(lambda w: run_one(elf, out, w, cvars, ppm_every), workloads)))
    (out / "manifest.json").write_text(json.dumps({"elf": str(elf), "elf_sha256": sha(elf),
                                                   "qsim": str(QSIM), "qsim_sha256": sha(QSIM),
                                                   "cvars": dict(cvars), "pak_sha256": sha(PAK)}, indent=1))
    return done


def frames_of(path):
    return list(csv.DictReader(Path(path).open()))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("action", choices=("record", "compare"))
    ap.add_argument("--elf", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--control", type=Path)
    ap.add_argument("--workloads", nargs="+", default=list(WORKLOADS), choices=list(WORKLOADS))
    ap.add_argument("--allow-command-changes", action="store_true")
    ap.add_argument("--allow-gpu-work-changes", action="store_true")
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--qsim", type=Path, help="simulator binary (default build/qsim-os30/qsim)")
    ap.add_argument("--cvar", action="append", default=[], metavar="NAME=VALUE",
                    help="extra 'set NAME VALUE' line for every workload (repeatable)")
    ap.add_argument("--ppm-every", type=int, default=0, metavar="K", help="save every K-th frame as a PPM")
    args = ap.parse_args()
    global QSIM
    if args.qsim:
        QSIM = args.qsim.resolve()
    cvars = tuple(tuple(c.split("=", 1)) for c in args.cvar)
    if any(len(c) != 2 or not c[0] for c in cvars):
        sys.exit("--cvar takes NAME=VALUE")
    elf = args.elf.resolve()
    out = args.out.resolve()
    done = run_all(elf, out, args.workloads, args.jobs, cvars, args.ppm_every)
    if args.action == "record":
        for w, (r, _) in done.items():
            print(f"{w:6} {r['ms_per_frame']:7.2f} ms  {r['words_per_frame']:8.0f} words  "
                  f"hazards={r['mem_hazards']} overflow={r['ring_overflows']} errors={len(r['console_errors'])}")
        return 0
    control = args.control.resolve()
    cmanifest = json.loads((control / "manifest.json").read_text())
    if cmanifest["qsim_sha256"] != sha(QSIM) or cmanifest["pak_sha256"] != sha(PAK):
        sys.exit("control used a different simulator or pak; re-record it")
    keys = FRAME_KEYS + (() if args.allow_command_changes or args.allow_gpu_work_changes else COMMAND_KEYS)
    if args.allow_gpu_work_changes:
        keys = tuple(k for k in keys if k != "gpu_pixels")
    ok_all = True
    report = []
    for w, (r, rows) in done.items():
        c = json.loads((control / w / "result.json").read_text())
        crows = frames_of(control / w / "run/frames.csv")
        diffs = {k: sum(1 for a, b in zip(rows, crows) if a[k] != b[k]) for k in FRAME_KEYS + COMMAND_KEYS}
        # The hardware mixer runs on simulated wall time. When a change moves
        # that time (live play waits on it), the mix covers a different number
        # of output samples and its hash cannot match; then every mixer event
        # (starts, stops, ends, peaks, clipping) must still be identical.
        audio_ok = r["hw_audio_hash"] == c["hw_audio_hash"]
        audio_note = ""
        if not audio_ok and r.get("hw_audio_samples") != c.get("hw_audio_samples") \
                and r.get("hw_audio_events") == c.get("hw_audio_events"):
            audio_ok = True
            audio_note = f" audio timeline {c.get('hw_audio_samples')}->{r.get('hw_audio_samples')} samples, events identical"
        ok = (len(rows) == len(crows) and all(diffs[k] == 0 for k in keys)
              and r["audio_pcm_fnv64"] == c["audio_pcm_fnv64"] and audio_ok
              and r["mem_hazards"] == 0 and r["ring_overflows"] == 0 and not r["console_errors"]
              and not any(r["unsafe_textures"].values()))
        ok_all &= ok
        delta = (r["cycles_per_frame"] - c["cycles_per_frame"]) / c["cycles_per_frame"] * 100.0
        line = (f"{w:6} control {c['ms_per_frame']:7.2f} new {r['ms_per_frame']:7.2f} ms {delta:+6.2f}%  "
                f"words {c['words_per_frame']:6.0f}->{r['words_per_frame']:6.0f}  pass={ok} diffs={diffs}{audio_note}")
        print(line)
        report.append(dict(workload=w, passed=ok, delta_percent=delta, control_ms=c["ms_per_frame"],
                           new_ms=r["ms_per_frame"], frame_diffs=diffs, audio_note=audio_note.strip()))
    (out / "verification.json").write_text(json.dumps({"passed": ok_all, "elf_sha256": sha(elf),
                                                       "control_elf_sha256": cmanifest["elf_sha256"],
                                                       "physical_pocket_verified": False, "results": report}, indent=1))
    print("passed" if ok_all else "FAILED")
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
