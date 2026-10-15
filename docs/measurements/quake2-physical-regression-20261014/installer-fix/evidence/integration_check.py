#!/usr/bin/env python3
"""Exercise deployment predecessor guards and restore using private real-file copies."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def load_module(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def hashes(path):
    return {str(p.relative_to(path)): sha(p) for p in path.rglob("*") if p.is_file()}


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=Path(__file__).with_name("deploy_quake2_gpu.py"))
    parser.add_argument("--package", type=Path, required=True)
    parser.add_argument("--backup", type=Path, required=True)
    parser.add_argument("--card-template", type=Path, required=True)
    parser.add_argument("--baseline-elf", type=Path, required=True)
    parser.add_argument("--legacy-script", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    for key, value in vars(args).items():
        if isinstance(value, Path):
            setattr(args, key, value.resolve())
    args.out.mkdir(parents=True, exist_ok=False)
    installer = load_module(args.source, "checked_installer")
    destinations = installer.DESTINATIONS
    manifest = json.loads((args.package / "manifest.json").read_text())
    backup_receipt = json.loads((args.backup / "receipt.json").read_text())
    expected_before = backup_receipt["before"]
    assert set(expected_before) == set(destinations.values())
    assert all(sha(args.backup / name) == digest for name, digest in expected_before.items())
    assert sha(args.baseline_elf) == manifest["cpu_model_baseline_elf_sha256"]
    fixture_paths = [args.source, args.package / "manifest.json", args.backup / "receipt.json", args.baseline_elf]
    fixture_paths += [args.package / name for name in manifest["files"]]
    fixture_paths += [args.backup / name for name in expected_before]
    template_names = list(manifest["compatibility"]) + [
        "Assets/quake2/common/quake2.ini", "Assets/quake2/thinkelastic.quake2/quake2.json"]
    fixture_paths += [args.card_template / name for name in template_names]
    pins = {str(path): sha(path) for path in fixture_paths}
    for name, expected in manifest["compatibility"].items():
        assert sha(args.card_template / name) == expected
    results = []

    def fixture(name, state="foreign"):
        base = args.out / name
        package, target = base / "package", base / "card"
        package.mkdir(parents=True)
        for filename in manifest["files"]:
            shutil.copyfile(args.package / filename, package / filename)
        private_manifest = dict(manifest)
        private_manifest.pop("withdrawn", None)
        private_manifest.pop("accepted_predecessors", None)
        write_json(package / "manifest.json", private_manifest)
        for filename, relative in destinations.items():
            destination = target / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            source = args.backup / relative
            if state in ("normal", "profile", "baseline"):
                source = package / filename
                if filename == "quake2.elf":
                    if state == "profile":
                        source = package / "quake2-gpuprofile.elf"
                    elif state == "baseline":
                        source = args.baseline_elf
            shutil.copyfile(source, destination)
        for relative in template_names:
            destination = target / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(args.card_template / relative, destination)
        for relative, content in {
            "Assets/quake2/common/data/config.cfg": b"retain settings\n",
            "Assets/quake2/common/data/save/test.dat": b"retain saves\x00\xff",
        }.items():
            destination = target / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            destination.write_bytes(content)
        return package, target, private_manifest

    def check(name, package, target, expected, *, profile=False, check_only=True,
              restore=None, error=None, module=installer):
        before = hashes(target)
        result = module.install(package, target, profile=profile, restore=restore, check=check_only)
        succeeded = bool(result.get("deployed") or result.get("preflight_passed"))
        assert succeeded == expected, (name, result)
        if error:
            assert error in result.get("error", ""), (name, result)
        after = hashes(target)
        if check_only or not expected:
            assert before == after, name
            assert not (package / "backups").exists(), name
            assert not result["changed_files"], name
        else:
            changed = set(result["changed_files"])
            assert changed == set(destinations.values()), name
            assert {key: value for key, value in after.items() if key not in changed} == {
                key: value for key, value in before.items() if key not in changed}, name
            assert all(after[key] == value for key, value in result["intended"].items()), name
            saved = Path(result["backup"])
            assert all(sha(saved / key) == before[key] for key in changed), name
        results.append({"case": name, "passed": True, "result": result})

    package, target, _ = fixture("foreign-check")
    if args.legacy_script:
        legacy = load_module(args.legacy_script, "legacy_installer")
        check("legacy-negative-control-accepts-foreign", package, target, True, module=legacy)
    check("foreign-native6-check-rejected", package, target, False, error="supported predecessor")
    package, target, _ = fixture("foreign-install")
    check("foreign-native6-install-no-writes", package, target, False,
          check_only=False, error="supported predecessor")

    for state in ("normal", "profile"):
        for mode in (False, True):
            package, target, _ = fixture(f"idempotent-{state}-{mode}", state)
            check(f"idempotent-{state}-to-{'profile' if mode else 'normal'}", package, target, True, profile=mode)

    package, target, _ = fixture("legacy-baseline", "baseline")
    check("legacy-baseline-exact-core-metadata-accepted", package, target, True)
    package, target, _ = fixture("legacy-foreign-core", "baseline")
    relative = destinations["os30.rbf_r"]
    shutil.copyfile(args.backup / relative, target / relative)
    check("legacy-baseline-foreign-core-rejected", package, target, False, error="supported predecessor")

    package, target, private_manifest = fixture("declared-native6-upgrade")
    private_manifest["accepted_predecessors"] = [expected_before]
    write_json(package / "manifest.json", private_manifest)
    check("explicit-native6-triplet-upgrade-accepted", package, target, True, check_only=False)

    for component in destinations:
        package, target, _ = fixture("unknown-" + component, "normal")
        relative = destinations[component]
        if component == "core.json":
            metadata = json.loads((target / relative).read_text())
            metadata["core"]["metadata"]["description"] = "different core metadata"
            write_json(target / relative, metadata)
        else:
            with (target / relative).open("ab") as stream:
                stream.write(b"unknown bytes")
        check("unknown-" + component + "-rejected", package, target, False,
              check_only=False, error="supported predecessor")

    for component in destinations:
        package, target, private_manifest = fixture("mixed-" + component)
        private_manifest["accepted_predecessors"] = [expected_before]
        write_json(package / "manifest.json", private_manifest)
        shutil.copyfile(package / component, target / destinations[component])
        check("mixed-supported-components-" + component + "-rejected", package, target, False,
              check_only=False, error="supported predecessor")

    package, target, private_manifest = fixture("explicit-empty-replaces-legacy", "baseline")
    private_manifest["accepted_predecessors"] = []
    write_json(package / "manifest.json", private_manifest)
    check("explicit-empty-does-not-inherit-legacy", package, target, False, error="supported predecessor")

    for name, invalid in (("null", None), ("incomplete", [{destinations["quake2.elf"]: "0" * 64}]),
                          ("bad-hash", [dict(expected_before, **{destinations["quake2.elf"]: "not a hash"})])):
        package, target, private_manifest = fixture("malformed-" + name, "normal")
        private_manifest["accepted_predecessors"] = invalid
        write_json(package / "manifest.json", private_manifest)
        check("malformed-predecessors-" + name + "-rejected", package, target, False)

    for profile in (False, True):
        for check_only in (False, True):
            package, target, private_manifest = fixture(f"withdrawn-{profile}-{check_only}", "normal")
            private_manifest["withdrawn"] = True
            write_json(package / "manifest.json", private_manifest)
            check(f"withdrawn-{profile}-{check_only}-rejected", package, target, False,
                  profile=profile, check_only=check_only, error="withdrawn")
    package, target, private_manifest = fixture("withdrawn-restore", "normal")
    private_manifest["withdrawn"] = True
    write_json(package / "manifest.json", private_manifest)
    check("withdrawn-restore-target-first-denied", package, target, False,
          check_only=False, error="withdrawn")
    check("withdrawn-restore-still-exact", package, target, True,
          restore=args.backup, check_only=False)
    assert all(sha(target / key) == value for key, value in expected_before.items())
    assert all(sha(Path(path)) == expected for path, expected in pins.items())
    report = {"passed": True, "cases": len(results), "source_sha256": sha(args.source),
              "fixture_sha256": pins, "source_fixtures_unchanged": True, "results": results}
    write_json(args.out / "result.json", report)
    print(json.dumps({key: report[key] for key in ("passed", "cases", "source_sha256")}))


if __name__ == "__main__":
    main()
