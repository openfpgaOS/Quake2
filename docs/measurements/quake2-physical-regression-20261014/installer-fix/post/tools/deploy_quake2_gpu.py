#!/usr/bin/env python3
"""Install the explicitly requested experimental Quake2 app/core pair.

Run from the packaged deployment directory or pass --package. Saves, game
data, settings and launch entries are never replaced. The core has known
100 MHz setup failures; this installer does not qualify its timing.
"""
import argparse
import configparser
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile

DESTINATIONS = {
    "quake2.elf": "Assets/quake2/common/quake2.elf",
    "os30.rbf_r": "Cores/thinkelastic.quake2/os30.rbf_r",
    "core.json": "Cores/thinkelastic.quake2/core.json",
}


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def save(path, data):
    path.write_text(json.dumps(data, indent=2) + "\n")


def target_file(target, relative):
    path = target / relative
    # Reject redirected paths, including symlinked parent directories.
    if path.resolve() != path or not path.is_file():
        raise ValueError("Expected existing, unredirected file: " + str(path))
    return path


def check_predecessor(manifest, target):
    """Accept complete known app/core/metadata states, never mixed components."""
    current = {relative: digest(target_file(target, relative))
               for relative in DESTINATIONS.values()}
    package_state = {relative: manifest["files"][name]["sha256"]
                     for name, relative in DESTINATIONS.items()}
    profile_state = dict(package_state)
    profile_state[DESTINATIONS["quake2.elf"]] = manifest["files"]["quake2-gpuprofile.elf"]["sha256"]
    allowed = [package_state, profile_state]
    if "accepted_predecessors" in manifest:
        predecessors = manifest["accepted_predecessors"]
        if not isinstance(predecessors, list):
            raise ValueError("accepted_predecessors must be a list of complete checksum triplets")
    else:
        # Legacy app updates may name their measured application baseline.
        # This never authorizes replacing another core or its metadata.
        baseline = manifest.get("cpu_model_baseline_elf_sha256")
        predecessors = []
        if baseline is not None:
            predecessor = dict(package_state)
            predecessor[DESTINATIONS["quake2.elf"]] = baseline
            predecessors.append(predecessor)
    for predecessor in predecessors:
        if (not isinstance(predecessor, dict)
                or set(predecessor) != set(DESTINATIONS.values())
                or any(not isinstance(value, str) or len(value) != 64
                       or any(character not in "0123456789abcdef" for character in value)
                       for value in predecessor.values())):
            raise ValueError("Each accepted predecessor must contain exactly three SHA256 checksums")
        allowed.append(predecessor)
    if current not in allowed:
        raise ValueError("Installed app/core/metadata do not match a supported predecessor: "
                         + json.dumps(current, sort_keys=True))

def plan(package, target, profile=False, restore=None):
    paths = []
    if restore:
        receipt = json.loads((restore / "receipt.json").read_text())
        if set(receipt["before"]) != set(DESTINATIONS.values()):
            raise ValueError("Backup does not contain the three Quake2 update files")
        for relative, expected in receipt["before"].items():
            source = restore / relative
            if digest(source) != expected:
                raise ValueError("Backup checksum mismatch: " + str(source))
            paths.append((source, target_file(target, relative), expected))
        return paths
    manifest = json.loads((package / "manifest.json").read_text())
    if manifest.get("withdrawn"):
        raise ValueError("Package is withdrawn; use --restore with a saved backup")
    expected_names = {"quake2.elf", "quake2-gpuprofile.elf", "os30.rbf_r", "core.json"}
    if set(manifest["files"]) != expected_names:
        raise ValueError("Unexpected deployment manifest file list")
    for name, entry in manifest["files"].items():
        if digest(package / name) != entry["sha256"]:
            raise ValueError("Package checksum mismatch: " + name)
    for relative, expected in manifest["compatibility"].items():
        if digest(target_file(target, relative)) != expected:
            raise ValueError("OS/loader differs from the tested pairing: " + relative)
    metadata = json.loads(target_file(target, DESTINATIONS["core.json"]).read_text())
    cores = metadata["core"]["cores"]
    if len(cores) != 1 or cores[0]["filename"] != "os30.rbf_r":
        raise ValueError("Current core does not select os30.rbf_r")
    launcher = json.loads(target_file(
        target, "Assets/quake2/thinkelastic.quake2/quake2.json").read_text())
    slots = {x["id"]: x["filename"] for x in launcher["instance"]["data_slots"]}
    if slots.get(2) != "quake2.ini" or slots.get(3) != "quake2.elf":
        raise ValueError("Current launcher does not select quake2.ini and quake2.elf")
    ini = configparser.ConfigParser(interpolation=None)
    ini.read_string(target_file(target, "Assets/quake2/common/quake2.ini").read_text())
    if ini.get("os", "ELF", fallback="").strip() != "quake2.elf":
        raise ValueError("Current OS config does not select quake2.elf")
    check_predecessor(manifest, target)
    for name, relative in DESTINATIONS.items():
        source = package / ("quake2-gpuprofile.elf" if name == "quake2.elf" and profile else name)
        paths.append((source, target_file(target, relative), manifest["files"][source.name]["sha256"]))
    return paths


def stage(source, destination, expected):
    fd, name = tempfile.mkstemp(prefix=".q2gpu-", suffix=".tmp", dir=destination.parent)
    temporary = Path(name)
    try:
        with os.fdopen(fd, "wb") as output, source.open("rb") as input_file:
            shutil.copyfileobj(input_file, output)
            output.flush()
            os.fsync(output.fileno())
        if digest(temporary) != expected:
            raise OSError("Staged checksum mismatch: " + str(destination))
        return temporary
    except BaseException:
        temporary.unlink(missing_ok=True)
        raise


def install(package, target, profile=False, restore=None, check=False):
    result = {"checked_at_utc": datetime.now(timezone.utc).isoformat(),
              "target": str(target), "profile": profile, "deployed": False,
              "timing_qualified": False, "changed_files": []}
    try:
        paths = plan(package, target, profile, restore)
        result["intended"] = {str(dst.relative_to(target)): expected for _, dst, expected in paths}
        readonly = bool(os.statvfs(target).f_flag & os.ST_RDONLY)
        result["session_mount_readonly"] = readonly
        if readonly:
            raise PermissionError("This session sees the SD card as read-only; no files changed")
        if check:
            result["preflight_passed"] = True
            return result
        backup_root = package / "backups"
        backup_root.mkdir(exist_ok=True)
        backup = Path(tempfile.mkdtemp(prefix="before-" + datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ-"),
                                       dir=backup_root))
        result["backup"] = str(backup)
        result["before"] = {}
        for _, destination, _ in paths:
            relative = str(destination.relative_to(target))
            previous = backup / relative
            previous.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(destination, previous)
            if digest(previous) != digest(destination):
                raise OSError("Backup checksum mismatch: " + relative)
            result["before"][relative] = digest(previous)
        save(backup / "receipt.json", result)
        os.sync()
        staged = []
        changed = []
        try:
            # Write and verify every temporary before replacing any live file.
            for source, destination, expected in paths:
                staged.append((stage(source, destination, expected), destination))
            for temporary, destination in staged:
                os.replace(temporary, destination)
                changed.append(destination)
                result["changed_files"].append(str(destination.relative_to(target)))
            os.sync()
            for _, destination, expected in paths:
                if digest(destination) != expected:
                    raise OSError("Installed checksum mismatch: " + str(destination))
        except BaseException:
            result["rollback_attempted"] = bool(changed)
            result["rollback_errors"] = []
            for destination in reversed(changed):
                try:
                    previous = backup / destination.relative_to(target)
                    expected = result["before"][str(destination.relative_to(target))]
                    temporary = stage(previous, destination, expected)
                    os.replace(temporary, destination)
                    if digest(destination) != expected:
                        raise OSError("Rollback checksum mismatch")
                    result["changed_files"].remove(str(destination.relative_to(target)))
                except Exception as error:
                    result["rollback_errors"].append(str(error))
            os.sync()
            raise
        finally:
            for temporary, _ in staged:
                temporary.unlink(missing_ok=True)
        result["deployed"] = True
        save(backup / "receipt.json", result)
    except Exception as error:
        result["error"] = str(error)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", nargs="?", type=Path, default=Path("/run/media/alberto/POCKETDEV"))
    parser.add_argument("--package", type=Path, default=Path(__file__).resolve().parent)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--profile", action="store_true", help="install the optional profiling ELF")
    mode.add_argument("--restore", type=Path, help="restore a backup made by this installer")
    parser.add_argument("--check", action="store_true", help="verify pairing and writable mount without copying")
    parser.add_argument("--receipt", type=Path)
    args = parser.parse_args()
    package, target = args.package.resolve(), args.target.resolve()
    result = install(package, target, args.profile,
                     args.restore.resolve() if args.restore else None, args.check)
    save(args.receipt or package / "last-deployment.json", result)
    print(json.dumps(result, indent=2))
    return 0 if result.get("deployed") or result.get("preflight_passed") else 1


if __name__ == "__main__":
    sys.exit(main())
