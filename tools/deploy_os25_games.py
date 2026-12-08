#!/usr/bin/env python3
"""Check or install the pinned OS25 SD update; default is read-only checking.

Only the seven named OS25 games are in scope. Each existing file must match
the inspected card snapshot or this package. Unknown versions are rejected.
"""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import stat
import sys
import tempfile


CORE_IDS = {
    "doom": "ThinkElastic.doom", "heretic": "TheDiscordian.heretic",
    "hexen": "TheDiscordian.hexen", "duke3d": "ThinkElastic.Duke3D",
    "quake": "ThinkElastic.quake", "wolfenstein": "thinkelastic.Wolfenstein",
    "secondreality": "FutureCrew.SecondReality",
}
SCOPES = {"os25-games": set(CORE_IDS), "hexen-repair": {"hexen"},
          "duke3d-optimization": {"duke3d"}}
APP_DESTINATIONS = {game: f"Assets/{game}/common/{game}.elf" for game in CORE_IDS}
LAUNCHERS = {"doom": ("Doom.json", "doom.ini"), "heretic": ("Heretic.json", "heretic.ini"),
             "hexen": ("Hexen.json", "hexen.ini"), "duke3d": ("Duke3D.json", "duke3d.ini"),
             "quake": ("Quake.json", "quake.ini"),
             "wolfenstein": ("Wolfenstein 3D.json", "wolf3d.ini"),
             "secondreality": ("SecondReality.json", "secondreality.ini")}
REQUIRED_GUARDS = {
    game: [f"Assets/{game}/common/os.bin", f"Cores/{core}/loader.bin",
           f"Cores/{core}/os25.rbf_r", f"Cores/{core}/core.json",
           f"Cores/{core}/data.json",
           f"Assets/{game}/{core}/{LAUNCHERS[game][0]}",
           f"Assets/{game}/common/{LAUNCHERS[game][1]}"] for game, core in CORE_IDS.items()
}


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def save(path, value):
    with path.open("w") as stream:
        json.dump(value, stream, indent=2)
        stream.write("\n")
        stream.flush()
        os.fsync(stream.fileno())


def checked_path(root, relative):
    """Reject traversal and symlinks even when the final file is absent."""
    parts = PurePosixPath(relative).parts
    if (not parts or str(PurePosixPath(relative)) != relative
            or PurePosixPath(relative).is_absolute()
            or any(p in (".", "..") for p in parts) or "\\" in relative):
        raise ValueError("Unsafe relative path: " + relative)
    path = root
    for part in parts:
        path /= part
        if path.is_symlink():
            raise ValueError("Symlink in path: " + str(path))
    if path.exists() and not path.is_file():
        raise ValueError("Expected a regular file: " + str(path))
    return path


def state(root, relative):
    path = checked_path(root, relative)
    return digest(path) if path.exists() else None


def checksum(value, nullable=False):
    if nullable and value is None:
        return
    if (not isinstance(value, str) or len(value) != 64
            or any(c not in "0123456789abcdef" for c in value)):
        raise ValueError("Expected SHA256 checksum")


def allowed(game, relative):
    if relative == APP_DESTINATIONS[game] or relative in REQUIRED_GUARDS[game][:5]:
        return True
    # SecondReality is a new installation on the inspected card. This is the
    # only game allowed to add its distribution metadata and demo resources.
    return game == "secondreality" and (
        relative.startswith("Assets/secondreality/")
        or relative.startswith("Cores/FutureCrew.SecondReality/")
        or relative in ("Platforms/secondreality.json", "Platforms/_images/secondreality.bin"))


def load_manifest(package):
    manifest = json.loads(checked_path(package, "manifest.json").read_text())
    scope = SCOPES.get(manifest.get("scope", "os25-games"))
    if manifest.get("schema") != 1 or scope is None or sorted(manifest["games"]) != sorted(scope):
        raise ValueError("Game list does not match the declared update scope")
    seen = set()
    guards = manifest["guards"]
    for relative, expected in guards.items():
        checked_path(package, relative)  # syntax and symlink validation
        checksum(expected)
    for row in manifest["files"]:
        game, relative = row["game"], row["destination"]
        if game not in scope or not allowed(game, relative):
            raise ValueError("Out-of-scope update: " + relative)
        key = relative.casefold()
        if key in seen or relative in guards:
            raise ValueError("Duplicate or guarded update destination: " + relative)
        seen.add(key)
        checked_path(package, relative)
        checksum(row["sha256"])
        checksum(row["before_sha256"], nullable=True)
        if row["before_sha256"] is None and game != "secondreality":
            raise ValueError("Only SecondReality can be newly installed")
        source = checked_path(package, row["payload"])
        if digest(source) != row["sha256"]:
            raise ValueError("Package checksum mismatch: " + row["payload"])
    destinations = {row["destination"] for row in manifest["files"]}
    if not {APP_DESTINATIONS[game] for game in scope} <= destinations:
        raise ValueError("Missing OS25 game application")
    for game, requirements in REQUIRED_GUARDS.items():
        if game in scope and not set(requirements) <= destinations | guards.keys():
            raise ValueError("Missing runtime/core guard for " + game)
    return manifest


def check_guards(target, guards):
    for relative, expected in guards.items():
        if state(target, relative) != expected:
            raise ValueError("Installed compatibility file changed: " + relative)


def plan(package, target, restore=None):
    for root in (package, target, restore):
        if root is not None and root.resolve() != root:
            raise ValueError("Package, card and backup roots must not be redirected: " + str(root))
    if not target.is_dir() or target.is_symlink():
        raise ValueError("SD card directory is missing or redirected: " + str(target))
    manifest = load_manifest(package)
    if manifest.get("withdrawn") and restore is None:
        raise ValueError("Update bundle withdrawn: " + str(manifest["withdrawn"])
                         + ". Explicit --restore of an existing backup is still available.")
    guards = manifest["guards"]
    rows = {row["destination"]: row for row in manifest["files"]}
    entries = []
    if restore is not None:
        receipt = json.loads(checked_path(restore, "receipt.json").read_text())
        if (receipt.get("schema") != 1 or receipt["guards"] != guards
                or set(receipt["before"]) != set(receipt["after"])
                or not set(receipt["before"]) <= rows.keys()):
            raise ValueError("Backup does not belong to this update")
        for relative, previous in receipt["before"].items():
            row = rows[relative]
            checksum(previous, nullable=True)
            if previous != row["before_sha256"] or receipt["after"][relative] != row["sha256"]:
                raise ValueError("Backup state differs from inspected predecessor: " + relative)
            source = checked_path(restore, relative) if previous is not None else None
            if source is not None and digest(source) != previous:
                raise ValueError("Backup checksum mismatch: " + relative)
            current = state(target, relative)
            if current not in (previous, row["sha256"]):
                raise ValueError("Refusing to restore over an unknown version: " + relative)
            entries.append(dict(source=source, destination=checked_path(target, relative),
                                relative=relative, expected=previous, before=current, game=row["game"]))
    else:
        for relative, row in rows.items():
            current = state(target, relative)
            if current not in (row["before_sha256"], row["sha256"]):
                raise ValueError("Installed version differs from inspected card: " + relative)
            entries.append(dict(source=checked_path(package, row["payload"]),
                                destination=checked_path(target, relative), relative=relative,
                                expected=row["sha256"], before=current, game=row["game"]))
        for game in manifest["games"]:
            group = [entry for entry in entries if entry["game"] == game]
            original = all(entry["before"] == rows[entry["relative"]]["before_sha256"] for entry in group)
            updated = all(entry["before"] == entry["expected"] for entry in group)
            if not (original or updated):
                raise ValueError("Mixed old/new app and runtime for " + game
                                 + "; restore the saved backup before retrying")
    check_guards(target, guards)
    return entries, guards


def stage(source, destination, expected):
    descriptor, name = tempfile.mkstemp(prefix=".os25-", suffix=".tmp", dir=destination.parent)
    temporary = Path(name)
    try:
        with os.fdopen(descriptor, "wb") as output, source.open("rb") as input_file:
            mode = stat.S_IMODE(destination.stat().st_mode if destination.exists() else source.stat().st_mode)
            os.fchmod(output.fileno(), mode)
            shutil.copyfileobj(input_file, output)
            output.flush()
            os.fsync(output.fileno())
        if digest(temporary) != expected:
            raise OSError("Staged checksum mismatch: " + str(destination))
        return temporary
    except BaseException as error:
        try:
            temporary.unlink(missing_ok=True)
        except OSError as cleanup_error:
            error.add_note("Temporary cleanup failed: " + str(cleanup_error))
        raise


def cleanup(temporary, result):
    if temporary is not None:
        try:
            temporary.unlink(missing_ok=True)
        except OSError as error:
            result.setdefault("cleanup_errors", []).append(str(temporary) + ": " + str(error))


def install(package, target, apply=False, restore=None):
    result = dict(schema=1, target=str(target), checked_at_utc=datetime.now(timezone.utc).isoformat(),
                  deployed=False, preflight_passed=False, changed_files=[], rollback_errors=[])
    staged, changed, created_dirs = [], [], []
    backup = None
    try:
        entries, guards = plan(package, target, restore)
        result["guards"] = guards
        pending = [entry for entry in entries if entry["before"] != entry["expected"]]
        result["before"] = {entry["relative"]: entry["before"] for entry in pending}
        result["after"] = {entry["relative"]: entry["expected"] for entry in pending}
        result["preflight_passed"] = True
        result["session_mount_readonly"] = bool(os.statvfs(target).f_flag & os.ST_RDONLY)
        if not apply:
            return result
        if not pending:
            result["deployed"] = True
            return result
        if result["session_mount_readonly"]:
            raise PermissionError("This session sees the SD card as read-only; no files changed")
        backup_root = package / "backups"
        if backup_root.is_symlink():
            raise ValueError("Backup directory is redirected")
        backup_root.mkdir(exist_ok=True)
        backup = Path(tempfile.mkdtemp(prefix="before-" + datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ-"), dir=backup_root))
        result["backup"] = str(backup)
        for entry in pending:
            if entry["before"] is not None:
                previous = backup / entry["relative"]
                previous.parent.mkdir(parents=True, exist_ok=True)
                temporary = stage(entry["destination"], previous, entry["before"])
                os.replace(temporary, previous)
        save(backup / "receipt.json", result)
        os.sync()
        for entry in pending:
            destination = entry["destination"]
            if entry["expected"] is not None:
                missing = []
                parent = destination.parent
                while not parent.exists():
                    missing.append(parent)
                    parent = parent.parent
                for directory in reversed(missing):
                    directory.mkdir()
                    created_dirs.append(directory)
                temporary = stage(entry["source"], destination, entry["expected"])
            else:
                temporary = None
            staged.append((temporary, entry))
        # Catch a changed card, save editor, or stale package before publishing.
        check_guards(target, guards)
        for entry in pending:
            if state(target, entry["relative"]) != entry["before"]:
                raise ValueError("Target changed during staging: " + entry["relative"])
        for temporary, entry in staged:
            if temporary is None:
                entry["destination"].unlink()
            else:
                os.replace(temporary, entry["destination"])
            changed.append(entry)
            result["changed_files"].append(entry["relative"])
        os.sync()
        for entry in entries:
            if state(target, entry["relative"]) != entry["expected"]:
                raise OSError("Installed checksum mismatch: " + entry["relative"])
        check_guards(target, guards)
        result["deployed"] = True
        save(backup / "receipt.json", result)
    except BaseException as error:
        result["error"] = str(error) or type(error).__name__
        result["deployed"] = False
        result["rollback_attempted"] = bool(changed)
        for entry in reversed(changed):
            temporary = None
            try:
                if entry["before"] is None:
                    entry["destination"].unlink()
                else:
                    temporary = stage(backup / entry["relative"], entry["destination"], entry["before"])
                    os.replace(temporary, entry["destination"])
                if state(target, entry["relative"]) != entry["before"]:
                    raise OSError("Rollback checksum mismatch")
                result["changed_files"].remove(entry["relative"])
            except BaseException as rollback_error:
                result["rollback_errors"].append(entry["relative"] + ": " + str(rollback_error))
            finally:
                cleanup(temporary, result)
        if changed:
            os.sync()
        if backup is not None:
            try:
                save(backup / "receipt.json", result)
            except OSError as receipt_error:
                result["receipt_error"] = str(receipt_error)
    finally:
        for temporary, _ in staged:
            cleanup(temporary, result)
        if not result["deployed"]:
            for directory in reversed(created_dirs):
                try:
                    directory.rmdir()
                except OSError:
                    pass
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", nargs="?", type=Path, default=Path("/run/media/alberto/POCKETDEV"))
    parser.add_argument("--package", type=Path, default=Path(__file__).resolve().parent)
    parser.add_argument("--apply", action="store_true", help="install after checking; creates backups")
    parser.add_argument("--restore", type=Path, help="check/restore a backup (also requires --apply)")
    args = parser.parse_args()
    result = install(args.package.absolute(), args.target.absolute(), args.apply,
                     args.restore.absolute() if args.restore else None)
    print(json.dumps(result, indent=2))
    return 1 if "error" in result else 0


if __name__ == "__main__":
    sys.exit(main())
