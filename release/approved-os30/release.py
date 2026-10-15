#!/usr/bin/env python3
"""Verify, stage, reproduce or export the approved Quake2 app; never install it."""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import tarfile
import zipfile

APP_SHA = "10581bdb05e98c87dcd08abb2798549267793920f6c91e1c6be964b0dd9fb636"
CORE_SHA = "7c7021e65b0bf02b5522be9b184bb9e36497f989f403149b9f98fe1ebbe82551"
SOURCE_SHA = "0533dfc53044f1f344fda8b5c493ca93ac94bf3d2bfce1ed34b01e8b5c67f658"
SOURCE_MANIFEST_SHA = "40ce036cdd3ac724868217d4f763185100b5dd445ac28e4a8d7b729c8de9d8a0"
KIT = Path(__file__).resolve().parent
POCKET_INPUTS = {'Assets/quake2/common/os.bin': '054abd4b3d2c57d55b4ecec23f2fcaa3703206db3df14ebe7793c22941d34ef7', 'Cores/thinkelastic.quake2/loader.bin': 'fc1f8d37eb0fb322006b4428f0b59d2801c9b74978bd3f24103f5f9bbfca3c99', 'Cores/thinkelastic.quake2/audio.json': '64993a5e54ccec690f8ef50234a4a2e575f09ea69fd996fbd3852af3776b30da', 'Cores/thinkelastic.quake2/core.json': 'd780a23ad7138584f2eaeca67c072537f8b1df0a9cbf61ee169b5514e9a63af8', 'Cores/thinkelastic.quake2/data.json': '5da965a32d5f6227fd15c01a0c1e61eb174e17e197f31ffa6a84e609c95be20c', 'Cores/thinkelastic.quake2/input.json': 'b3d2157dced73cad5285634e92276566cc11111a9d92cc6a36e83ed8deb4e281', 'Cores/thinkelastic.quake2/interact.json': 'b6e05b85dab955cea6c70921749bb1f57ba417643b57b8d784623418d775a9ca', 'Cores/thinkelastic.quake2/variants.json': '93bedfd28d1160474d79025a1bcaa10cdee8396699851d3ea3d747746a41e3ed', 'Cores/thinkelastic.quake2/video.json': '9b6ad53f1be0cfb7b1d625024f7386bb039b5a19465b462714bcaf935e85a2ed', 'Assets/quake2/thinkelastic.quake2/quake2.json': '4ed13d23c436cfefda723b95451bdd22700e027ba4b0e37e2d4920c351a140cc', 'Assets/quake2/common/quake2.ini': 'bd5f841a032af344687444ff734aad0a4edbba56309c9347b9dc214584860869', 'Platforms/quake2.json': 'e5096bea67d29e47575df908f52ef777acea4eb9dafd1895328f1602792e6320'}

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def require(condition, message):
    if not condition:
        raise ValueError(message)

def safe_path(name):
    path = PurePosixPath(name)
    require(not path.is_absolute() and name == str(path) and ".." not in path.parts,
            "unsafe archive path: " + name)
    return path

def verify(kit=KIT):
    manifest = json.loads((kit / "release.json").read_text())
    require(manifest["app_sha256"] == APP_SHA and
            manifest["required_core_sha256"] == CORE_SHA, "unapproved app/core pair")
    actual = {str(p.relative_to(kit)) for p in kit.rglob("*") if p.is_file()}
    require(actual == set(manifest["files"]) | {"release.json"}, "kit file inventory mismatch")
    for name, expected in manifest["files"].items():
        safe_path(name)
        path = kit / name
        require(not path.is_symlink() and sha(path) == expected, "file hash mismatch: " + name)
    require(sha(kit / "app.elf") == APP_SHA, "unapproved app ELF")
    require(sha(kit / "source.tar.gz") == SOURCE_SHA, "unapproved source archive")
    require(sha(kit / "source-manifest.json") == SOURCE_MANIFEST_SHA, "unapproved source manifest")
    sources = json.loads((kit / "source-manifest.json").read_text())["source"]
    with tarfile.open(kit / "source.tar.gz", "r:gz") as archive:
        members = archive.getmembers()
        require(len(members) == len(sources) == 731, "source count mismatch")
        require({m.name for m in members} == set(sources), "source inventory mismatch")
        for member in members:
            safe_path(member.name)
            require(member.isfile(), "nonregular archive input: " + member.name)
            content = archive.extractfile(member).read()
            require(hashlib.sha256(content).hexdigest() == sources[member.name]["sha256"],
                    "source hash mismatch: " + member.name)
            require(member.mode == sources[member.name]["mode"], "source mode mismatch: " + member.name)
    require(manifest['pocket_inputs'] == POCKET_INPUTS, 'Pocket input allowlist mismatch')
    for name, expected in POCKET_INPUTS.items():
        require(sha(kit / 'pocket' / name) == expected, 'unapproved Pocket input: ' + name)
    metadata = json.loads((kit / 'pocket/Cores/thinkelastic.quake2/core.json').read_text())['core']
    require(metadata['metadata']['version'] == '1.0.6-native6', 'wrong core version')
    require(metadata['cores'] == [{'chip32_vm':'loader.bin','filename':'os30.rbf_r',
                                   'id':0,'name':'default'}], 'wrong default variant')
    require(metadata['framework']['dock']['supported'] is True, 'Dock metadata changed')
    launcher = json.loads((kit / 'pocket/Assets/quake2/thinkelastic.quake2/quake2.json').read_text())['instance']
    slots = {entry['id']: entry['filename'] for entry in launcher['data_slots']}
    require(all(slots.get(n) == f for n, f in ((1,'os.bin'),(2,'quake2.ini'),(3,'quake2.elf'))),
            'launcher runtime/app slot mismatch')
    return manifest

def stage(destination):
    verify()
    require(not destination.exists(), "output already exists: " + str(destination))
    destination.mkdir(parents=True)
    with tarfile.open(KIT / "source.tar.gz", "r:gz") as archive:
        for member in archive.getmembers():
            target = destination / safe_path(member.name)
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(archive.extractfile(member).read())
            target.chmod(member.mode)
    return destination

def rebuild(destination, jobs):
    manifest = verify()
    require(jobs > 0, "jobs must be positive")
    compiler = shutil.which("riscv64-elf-gcc")
    require(compiler is not None, "install the recorded riscv64-elf-gcc 15.2.0 toolchain")
    compiler_version = subprocess.check_output([compiler, "--version"], text=True).splitlines()[0]
    require(compiler_version == manifest["compiler"], "compiler version differs from approved build")
    libgcc = Path(subprocess.check_output(
        [compiler, "-march=rv32imafc", "-mabi=ilp32f", "-print-libgcc-file-name"], text=True).strip())
    require(sha(libgcc) == manifest["libgcc_sha256"], "compiler runtime differs from approved build")
    destination = stage(destination.resolve())
    temp = destination / ".build-tmp"
    temp.mkdir()
    env = dict(os.environ)
    for key in ("MAKEFLAGS", "MAKEOVERRIDES", "MFLAGS", "OF_SDK_IN_CONTAINER"):
        env.pop(key, None)
    env.update(SOURCE_DATE_EPOCH=str(manifest["source_date_epoch"]), TMPDIR=str(temp), LC_ALL="C")
    output = destination / ".obj/quake2/app.elf"
    command = ["make", "-C", str(destination / "src/quake2"), "-j" + str(jobs),
               "USE_SDK_CONTAINER=0", "CROSS=riscv64-elf-", "GPU_PROFILE=0",
               "PARTICLE_REFERENCE=0", "TARGET=pocket", str(output)]
    with (destination / "build.log").open("w") as log:
        result = subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT)
    require(result.returncode == 0, "build failed; inspect " + str(destination / "build.log"))
    result_sha = sha(output)
    receipt = {
        "passed": result_sha == APP_SHA, "app_sha256": result_sha, "expected_app_sha256": APP_SHA,
        "source_archive_sha256": SOURCE_SHA, "source_manifest_sha256": SOURCE_MANIFEST_SHA,
        "compiler": compiler_version, "compiler_sha256": sha(Path(compiler)),
        "libgcc_sha256": sha(libgcc), "source_date_epoch": manifest["source_date_epoch"],
        "command": command, "build_log_sha256": sha(destination / "build.log"),
        "no_device_access": True,
    }
    (destination / "rebuild.json").write_text(json.dumps(receipt, indent=2) + "\n")
    require(receipt["passed"], "ELF mismatch; output is not an approved release")
    return receipt

def export(destination, core=None):
    verify()
    if core is not None:
        require(core.is_file() and sha(core) == CORE_SHA, "core does not match approved app pair")
    require(not destination.exists(), "output already exists: " + str(destination))
    destination.parent.mkdir(parents=True, exist_ok=True)
    # Export the complete component, including corresponding source and notices.
    with zipfile.ZipFile(destination, "x", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for path in sorted(KIT.rglob("*")):
            if not path.is_file():
                continue
            info = zipfile.ZipInfo("quake2-approved-os30/" + str(path.relative_to(KIT)),
                                   (2026, 10, 14, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            archive.writestr(info, path.read_bytes())
    return {"archive": str(destination), "sha256": sha(destination),
            "app_sha256": APP_SHA, "required_core_sha256": CORE_SHA, "no_device_access": True}


def package(destination, core):
    verify()
    require(core.is_file() and sha(core) == CORE_SHA, 'core does not match approved app pair')
    require(not destination.exists(), 'output already exists: ' + str(destination))
    contents = {name: (KIT / 'pocket' / name).read_bytes() for name in POCKET_INPUTS}
    contents['Assets/quake2/common/quake2.elf'] = (KIT / 'app.elf').read_bytes()
    contents['Cores/thinkelastic.quake2/os30.rbf_r'] = core.read_bytes()
    payload_pins = {name: hashlib.sha256(data).hexdigest() for name, data in contents.items()}
    contents['README-Quake2.txt'] = (KIT / 'POCKET-PACKAGE.txt').read_bytes()
    contents['quake2-package.json'] = (json.dumps({
        'component':'approved-os30-quake2-pocket', 'app_sha256':APP_SHA,
        'core_sha256':CORE_SHA, 'payload_sha256':payload_pins,
        'deployed':False, 'user_settings_and_saves_included':False,
        'commercial_game_assets_included':False,
        'source_component':'Source/quake2-approved-os30'
    }, indent=2)+'\n').encode()
    for path in sorted(KIT.rglob('*')):
        if path.is_file():
            contents['Source/quake2-approved-os30/' + str(path.relative_to(KIT))] = path.read_bytes()
    destination.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(destination, 'x', zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name, data in sorted(contents.items()):
            info = zipfile.ZipInfo(name, (2026,10,14,0,0,0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            archive.writestr(info, data)
    return {'archive':str(destination), 'sha256':sha(destination), 'payload_files':len(payload_pins),
            'app_sha256':APP_SHA, 'core_sha256':CORE_SHA, 'no_device_access':True}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="operation", required=True)
    sub.add_parser("verify")
    for name in ("stage", "rebuild", "export", "package"):
        command = sub.add_parser(name)
        command.add_argument("destination", type=Path)
        if name == "rebuild":
            command.add_argument("--jobs", type=int, default=4)
        if name == "package":
            command.add_argument("--core", type=Path, required=True)
        if name == "export":
            command.add_argument("--core", type=Path, help="verify the matching core (not bundled in app ZIP)")
    args = parser.parse_args()
    if args.operation == "verify":
        verify()
        result = {"passed": True, "source_files": 731, "app_sha256": APP_SHA,
                  "required_core_sha256": CORE_SHA}
    elif args.operation == "stage":
        result = {"staged": str(stage(args.destination))}
    elif args.operation == "rebuild":
        result = rebuild(args.destination, args.jobs)
    elif args.operation == "package":
        result = package(args.destination, args.core)
    else:
        result = export(args.destination, args.core)
    print(json.dumps(result, indent=2))

if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, tarfile.TarError, subprocess.SubprocessError) as error:
        raise SystemExit("ERROR: " + str(error))
