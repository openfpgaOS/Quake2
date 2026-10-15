#!/usr/bin/env python3
"""Offline release guards and relocatable export checks; never touch a device."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]
KIT = ROOT / "release/approved-os30"

def run(root, core=None):
    results = []
    def command(label, kit, arguments, success):
        result = subprocess.run([sys.executable, str(kit / "release.py"), *arguments],
                                capture_output=True, text=True)
        assert (result.returncode == 0) == success, (label, result.stdout, result.stderr)
        results.append({"name": label, "passed": True, "exit_code": result.returncode})
        return result
    command("approved-kit", KIT, ["verify"], True)
    exported = root / "app.zip"
    command("portable-export", KIT, ["export", str(exported)], True)
    command("refuse-overwrite", KIT, ["export", str(exported)], False)
    with zipfile.ZipFile(exported) as archive:
        archive.extractall(root / "relocated")
    relocated = root / "relocated/quake2-approved-os30"
    command("relocated-kit-verifies", relocated, ["verify"], True)
    command("stage-source", relocated, ["stage", str(root / "source")], True)
    command("stage-refuses-existing", relocated, ["stage", str(root / "source")], False)
    manifest = json.loads((KIT / "source-manifest.json").read_text())["source"]
    for name, entry in manifest.items():
        assert hashlib.sha256((root / "source" / name).read_bytes()).hexdigest() == entry["sha256"]
    results.append({"name": "all-731-staged-source-pins", "passed": True})
    wrong_core = root / "wrong.rbf_r"
    wrong_core.write_bytes(b"not the approved core")
    command("wrong-core-refused", KIT, ["export", str(root / "wrong-pair.zip"),
                                      "--core", str(wrong_core)], False)
    assert not (root / "wrong-pair.zip").exists()
    for filename in ("app.elf", "source.tar.gz", "source-manifest.json"):
        private = root / ("tampered-" + filename.replace(".", "-"))
        shutil.copytree(KIT, private)
        with (private / filename).open("ab") as stream:
            stream.write(b"tamper")
        command("reject-tampered-" + filename, private, ["verify"], False)
    extra = root / "extra"
    shutil.copytree(KIT, extra)
    (extra / "unreviewed.bin").write_bytes(b"not inventoried")
    command("reject-extra-input", extra, ["verify"], False)
    command("package-wrong-core-refused", KIT, ["package", str(root / "bad-pocket.zip"),
                                               "--core", str(wrong_core)], False)
    assert not (root / "bad-pocket.zip").exists()
    metadata_bad = root / "metadata-bad"
    shutil.copytree(KIT, metadata_bad)
    relative = "pocket/Cores/thinkelastic.quake2/core.json"
    metadata = json.loads((metadata_bad / relative).read_text())
    metadata["core"]["cores"][0]["filename"] = "os25.rbf_r"
    (metadata_bad / relative).write_text(json.dumps(metadata))
    changed_manifest = json.loads((metadata_bad / "release.json").read_text())
    changed_manifest["files"][relative] = hashlib.sha256((metadata_bad / relative).read_bytes()).hexdigest()
    (metadata_bad / "release.json").write_text(json.dumps(changed_manifest))
    command("metadata-repin-cannot-change-approved-core", metadata_bad, ["verify"], False)
    if core is not None:
        pocket = root / "pocket.zip"
        command("complete-pocket-package", relocated, ["package", str(pocket), "--core", str(core)], True)
        command("pocket-refuses-existing-output", relocated,
                ["package", str(pocket), "--core", str(core)], False)
        with zipfile.ZipFile(pocket) as archive:
            names = set(archive.namelist())
            package_manifest = json.loads(archive.read("quake2-package.json"))
            for name, expected in package_manifest["payload_sha256"].items():
                assert hashlib.sha256(archive.read(name)).hexdigest() == expected
            assert len(package_manifest["payload_sha256"]) == 14
            assert not any(name.startswith("Saves/") or name.endswith(".pak") for name in names)
            assert not any("Assets/quake2/common/" + name in names
                           for name in ("config.cfg", "autoexec.cfg", "quake2.sav", "bank.ofsf"))
            core_meta = json.loads(archive.read("Cores/thinkelastic.quake2/core.json"))["core"]
            assert core_meta["metadata"]["version"] == "1.0.6-native6"
            assert core_meta["cores"][0]["filename"] == "os30.rbf_r"
            assert core_meta["framework"]["dock"]["supported"] is True
            source_prefix = "Source/quake2-approved-os30/"
            for path in KIT.rglob("*"):
                if path.is_file():
                    assert archive.read(source_prefix + str(path.relative_to(KIT))) == path.read_bytes()
        results.append({"name": "all-pocket-payload-and-source-bytes-exact-no-user-data", "passed": True})
    # Default publication must stop before the legacy build or any gh call.
    result = subprocess.run(["make", "-s", "release", "CORE=quake2", "TARGET=pocket"],
                            cwd=ROOT, capture_output=True, text=True)
    assert result.returncode != 0 and "approved-export" in result.stdout
    results.append({"name": "legacy-pocket-publication-refused", "passed": True})
    return {"passed": True, "cases": len(results), "results": results,
            "app_sha256": hashlib.sha256((KIT / "app.elf").read_bytes()).hexdigest(),
            "release_manifest_sha256": hashlib.sha256((KIT / "release.json").read_bytes()).hexdigest(),
            "helper_sha256": hashlib.sha256((KIT / "release.py").read_bytes()).hexdigest(),
            "test_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
            "no_device_or_network_access": True}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--core", type=Path)
    args = parser.parse_args()
    assert not args.output.exists(), "output must be new"
    args.output.mkdir(parents=True)
    with tempfile.TemporaryDirectory(prefix="fixtures-", dir=args.output) as temporary:
        receipt = run(Path(temporary), args.core)
    (args.output / "result.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps({"passed": True, "cases": receipt["cases"]}))

if __name__ == "__main__":
    main()
