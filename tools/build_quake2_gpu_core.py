#!/usr/bin/env python3
"""Build the Quake2 geometry-worker Pocket core from pinned sibling sources.

Copies inputs into a new output directory; never modifies the source checkout
or deploys a bitstream. Requires native Quartus Prime Lite 25.1. A successful
exit requires whole-design timing at every reported operating corner.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess

DATA = Path(__file__).resolve().parent / "fpga"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def save(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n")


def prepare(source, output):
    pins = json.loads((DATA / "quake2-geometry-frozen-sources.json").read_text())
    config = json.loads((DATA / "quake2-geometry-config.json").read_text())
    if output.exists():
        raise ValueError("Output must be a new directory: " + str(output))
    for name, expected in pins.items():
        path = source / name
        if not path.is_file() or digest(path) != expected:
            raise ValueError("Source differs from measured build: " + str(path))
    output.mkdir(parents=True)
    for name in pins:
        dest = output / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source / name, dest)
        if digest(dest) != pins[name]:
            raise ValueError("Source changed during copy: " + str(source / name))
    directory = output / "src/fpga/targets/pocket"
    qsf = directory / "ap_core.qsf"
    text = qsf.read_text() + "\n" + (directory / "variants/os30.qsf").read_text()
    for line in (directory / "variants/os30.sources").read_text().splitlines():
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        old, new = line.split()
        pattern = (r"^(set_global_assignment -name (?:VERILOG_FILE|SYSTEMVERILOG_FILE) )"
                   + re.escape(old) + r"$")
        text, count = re.subn(pattern, lambda match: match[1] + new, text, flags=re.M)
        if count != 1:
            raise ValueError("Source override must match exactly once: " + old)
    text = re.sub(r"^set_global_assignment -name (SEED|NUM_PARALLEL_PROCESSORS) .*\n",
                  "", text, flags=re.M)
    text += f"\nset_global_assignment -name SEED {config['seed']}\n"
    text += f"set_global_assignment -name NUM_PARALLEL_PROCESSORS {config['processors']}\n"
    for macro in config["defs"].split():
        text += "set_global_assignment -name VERILOG_MACRO " + macro + "\n"
    text += ("set_global_assignment -name VERILOG_FILE "
             "../../vendor/vexriscv/VexiiRiscv/VexiiRiscv_os30.v\n")
    text += config["qsf_extra"]
    qsf.write_text(text)
    subprocess.run(["patch", "--batch", "--fuzz=0", "-p1", "-i",
                    str(DATA / "quake2-geometry.patch")], cwd=output, check=True)
    core_top = directory / "os30/core_top.v"
    if digest(core_top) != config["core_top_sha256"]:
        raise ValueError("Patched core_top does not match measured build")
    if digest(output / "src/fpga/common/gpu_geometry_worker.v") != config["worker_sha256"]:
        raise ValueError("Patched geometry worker does not match measured build")
    receipt = {"source": str(source), "config": config, "source_hashes": pins,
               "prepared_qsf_sha256": digest(qsf), "returncodes": {},
               "deployed": False, "timing_passed": False,
               "recipe_sha256": digest(Path(__file__)),
               "recipe_data_sha256": {p.name: digest(p) for p in sorted(DATA.glob("quake2-geometry*"))},
               "commands": [],
               "timing_scope": "Constrained paths at every available corner; unconstrained interfaces require separate review."}
    save(output / "build-receipt.json", receipt)
    return directory, receipt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="openfpgaCore source checkout")
    parser.add_argument("output", type=Path, help="new private build directory")
    parser.add_argument("--quartus-bin", type=Path,
                        default=Path("/home/alberto/altera_lite/25.1std/quartus/bin"))
    parser.add_argument("--prepare-only", action="store_true")
    args = parser.parse_args()
    output = args.output.resolve()
    directory, receipt = prepare(args.source.resolve(), output)
    if args.prepare_only:
        print("Prepared:", directory)
        return 0
    quartus_bin = args.quartus_bin.resolve()
    version_command = [str(quartus_bin / "quartus_sh"), "--version"]
    version = subprocess.run(version_command, check=True, capture_output=True, text=True).stdout.strip()
    receipt.update(quartus_version=version, version_command=version_command)
    save(output / "build-receipt.json", receipt)
    if "25.1std.0 Build 1129" not in version:
        raise ValueError("Measured recipe requires Quartus 25.1std.0 Build 1129; found " + version)
    steps = [(phase, [str(quartus_bin / ("quartus_" + phase)), "ap_core"])
             for phase in ("map", "fit", "asm", "sta")]
    steps.append(("corners", [str(quartus_bin / "quartus_sta"), "-t",
                              str(output / "tools/report_core_timing.tcl"),
                              "ap_core", str(output / "timing")]))
    for phase, command in steps:
        print("Starting", phase, flush=True)
        receipt["commands"].append({"phase": phase, "argv": command, "cwd": str(directory)})
        save(output / "build-receipt.json", receipt)
        with (output / (phase + ".log")).open("w") as stream:
            result = subprocess.run(command, cwd=directory, stdout=stream,
                                    stderr=subprocess.STDOUT)
        receipt["returncodes"][phase] = result.returncode
        save(output / "build-receipt.json", receipt)
        if result.returncode:
            print("Failed:", phase, "— see", output / (phase + ".log"))
            return result.returncode
    raw = directory / "output_files/ap_core.rbf"
    reverse = bytes(int(f"{byte:08b}"[::-1], 2) for byte in range(256))
    bitstream = output / "os30.rbf_r"
    bitstream.write_bytes(raw.read_bytes().translate(reverse))
    receipt.update(timing_passed=True, bitstream_sha256=digest(bitstream))
    save(output / "build-receipt.json", receipt)
    print("Built and timing checked:", bitstream)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
