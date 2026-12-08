#!/usr/bin/env python3
"""Test the actual Duke release using temporary card and repository fixtures."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import tempfile

ROOT = Path(__file__).resolve().parents[3]
APP = 'Assets/duke3d/common/duke3d.elf'
MATH = 'src/duke3d/Engine/src/fixedPoint_math.c'


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def sha(data):
    return hashlib.sha256(data).hexdigest()


def snapshot(root):
    return {str(p.relative_to(root)): (p.read_bytes(), p.stat().st_mode & 0o777)
            for p in root.rglob('*') if p.is_file()}


def pinned_input(choices, expected):
    for path in choices:
        if path.is_file():
            data = path.read_bytes()
            if sha(data) == expected:
                return path, data
    raise AssertionError('No available pinned input for ' + str(choices[0]))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--package', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--guard-root', type=Path, action='append', default=[],
                    help='Optional read-only card snapshot containing exact pinned guards')
    args = ap.parse_args()
    source_package = args.package.resolve()
    previous = ROOT / 'build/os25-sweep/sd-update-20261015'
    duke = ROOT.parent / 'Duke3D'
    control = ROOT / 'build/duke-review/control/source'
    guard_roots = list(args.guard_root)
    prior_test = ROOT / 'build/os25-sweep/deployment-audit/real-package-test.json'
    if prior_test.is_file():
        # The earlier actual-card test preserved the inspected metadata, which
        # can differ from a newer sibling distribution. Every byte is pinned.
        guard_roots.append(Path(json.loads(prior_test.read_text())['fixture']) / 'card')
    manifest = json.loads((source_package / 'manifest.json').read_text())
    source_manifest = json.loads((source_package / 'updates/updates.json').read_text())
    assert manifest['scope'] == 'duke3d-optimization'
    assert manifest['games'] == ['duke3d']
    assert len(manifest['files']) == 1
    app = manifest['files'][0]
    assert app['destination'] == APP and app['game'] == 'duke3d'
    assert source_manifest['files']
    assert all(r['repository'] == 'Duke3D' for r in source_manifest['files'])
    inputs = {}

    with tempfile.TemporaryDirectory(prefix='duke-release-') as temporary:
        fixture = Path(temporary)
        package, card, repos = (fixture / name for name in ('package', 'card', 'repos'))
        shutil.copytree(source_package, package)
        deploy = module('deploy_actual_duke', package / 'deploy.py')
        sources = module('apply_actual_duke', package / 'apply_sources.py')

        def put(relative, data):
            target = card / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)

        for relative, expected in manifest['guards'].items():
            origin, data = pinned_input([
                previous / 'payload' / relative,
                duke / 'dist/Duke3D' / relative,
                duke / 'runtime/pocket' / Path(relative).name,
            ] + [root / relative for root in guard_roots], expected)
            inputs[str(origin)] = expected
            put(relative, data)
        origin, before = pinned_input([
            previous / 'payload' / APP,
            ROOT / 'build/duke-review/control/obj/app.elf',
        ], app['before_sha256'])
        inputs[str(origin)] = sha(before)
        put(APP, before)
        preserved = {
            'Assets/duke3d/common/DUKE3D.CFG': b'preserve user configuration\n',
            'Assets/duke3d/common/game0.sav': b'preserve saved game\0\xff',
            'Assets/duke3d/common/duke3d.grp': b'preserve user GRP data\0\xff',
            'Assets/duke3d/common/DUKE.RTS': b'preserve user sound data\n',
            'Assets/hexen/common/hexen.elf': b'preserve another game application\n',
            'Assets/hexen/common/Hexen0.hxs': b'preserve another game save\n',
            'Cores/ThinkElastic.quake/os25.rbf_r': b'preserve another core\n',
        }
        for relative, data in preserved.items():
            put(relative, data)
            (card / relative).chmod(0o640)
        original = snapshot(card)
        checked = deploy.install(package, card, apply=False)
        assert checked.get('preflight_passed') and not checked['deployed'], checked
        assert 'error' not in checked and snapshot(card) == original
        assert not (package / 'backups').exists()

        # Exercise each real runtime/loader/core/launcher pin independently.
        for relative in manifest['guards']:
            target = card / relative
            data = target.read_bytes()
            target.write_bytes(data + b'changed')
            changed = snapshot(card)
            rejected = deploy.install(package, card, apply=True)
            assert 'compatibility file changed' in rejected.get('error', ''), rejected
            assert not rejected['deployed'] and not rejected['changed_files']
            assert snapshot(card) == changed and not (package / 'backups').exists()
            target.write_bytes(data)
        assert snapshot(card) == original

        target = card / APP
        target.write_bytes(before + b'unknown app')
        changed = snapshot(card)
        rejected = deploy.install(package, card, apply=True)
        assert 'Installed version differs' in rejected.get('error', ''), rejected
        assert snapshot(card) == changed and not (package / 'backups').exists()
        target.write_bytes(before)
        installed = deploy.install(package, card, apply=True)
        assert installed['deployed'] and installed['changed_files'] == [APP], installed
        assert sha(target.read_bytes()) == app['sha256']
        assert target.stat().st_mode & 0o777 == original[APP][1]
        assert {k: v for k, v in snapshot(card).items() if k != APP} == {
            k: v for k, v in original.items() if k != APP}
        backup = Path(installed['backup'])
        assert (backup / APP).read_bytes() == before
        assert json.loads((backup / 'receipt.json').read_text())['changed_files'] == [APP]
        current = snapshot(card)
        backup_dirs = set((package / 'backups').iterdir())
        again = deploy.install(package, card, apply=True)
        assert again['deployed'] and not again['changed_files'], again
        assert 'backup' not in again and snapshot(card) == current
        assert set((package / 'backups').iterdir()) == backup_dirs
        restored = deploy.install(package, card, apply=True, restore=backup)
        assert restored['deployed'] and restored['changed_files'] == [APP], restored
        assert snapshot(card) == original

        for row in source_manifest['files']:
            origin, data = pinned_input([control / row['path'], duke / row['path']],
                                        row['before_sha256'])
            inputs[str(origin)] = row['before_sha256']
            target = repos / row['repository'] / row['path']
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            target.chmod(0o640)
        untouched = repos / 'Duke3D/src/untouched.txt'
        untouched.write_text('preserve unrelated source\n')
        source_before = snapshot(repos)
        changes = sources.plan(package / 'updates', repos)
        assert len(changes) == len(source_manifest['files'])
        assert snapshot(repos) == source_before
        # Modify the last row: planning must validate all inputs before any write.
        victim = changes[-1][0]
        original_bytes = victim.read_bytes()
        victim.write_bytes(original_bytes + b'changed')
        changed = snapshot(repos)
        try:
            sources.apply(package / 'updates', repos, fixture / 'rejected-backup')
        except ValueError as error:
            assert 'Source changed' in str(error), error
        else:
            raise AssertionError('Modified source was accepted')
        assert snapshot(repos) == changed and not (fixture / 'rejected-backup').exists()
        victim.write_bytes(original_bytes)
        applied = sources.apply(package / 'updates', repos, fixture / 'source-backup')
        assert applied['applied'] == len(changes)
        for target, old_bytes, new_bytes, row in changes:
            assert target.read_bytes() == new_bytes
            assert target.stat().st_mode & 0o777 == 0o640
            assert (fixture / 'source-backup' / row['repository'] / row['path']).read_bytes() == old_bytes
        assert untouched.read_text() == 'preserve unrelated source\n'
        current = snapshot(repos)
        again = sources.apply(package / 'updates', repos, fixture / 'unused-backup')
        assert again['applied'] == 0 and again['already_current'] == len(changes)
        assert snapshot(repos) == current and not (fixture / 'unused-backup').exists()

    selected = ROOT / 'build/duke-review/clearbyte-v1/source' / MATH
    combined = ROOT / 'build/duke-review/combined/source' / MATH
    packaged = source_package / 'updates/files/Duke3D' / MATH
    assert selected.read_bytes() == combined.read_bytes() == packaged.read_bytes()
    # All source/runtime inputs were read only, including real sibling files.
    assert all(sha(Path(path).read_bytes()) == expected for path, expected in inputs.items())
    report = {
        'passed': True, 'elf_sha256': app['sha256'],
        'manifest_sha256': sha((source_package / 'manifest.json').read_bytes()),
        'source_manifest_sha256': sha((source_package / 'updates/updates.json').read_bytes()),
        'checker_sha256': sha(Path(__file__).read_bytes()),
        'guard_count': len(manifest['guards']), 'source_file_count': len(changes),
        'guard_inputs': inputs,
        'fixed_point_postimage': {'identical_selected_combined_packaged': True,
                                 'sha256': sha(selected.read_bytes())},
        'checks': ['actual pinned guard bytes', 'read-only app/source preflight',
                   'each runtime/core/launcher guard rejects changes before writes',
                   'unknown application refusal', 'single-app install with original backup',
                   'config/save/GRP/other-game/core byte and mode preservation',
                   'app install idempotence', 'exact application backup restore',
                   'last source mismatch refuses all writes',
                   'pinned source apply with original backups and mode preservation',
                   'source apply idempotence', 'selected clearbufbyte postimage unchanged'],
        'preserved_fixture_paths': list(preserved),
        'real_device_or_sibling_writes': False,
        'scope': 'Actual package installer and source updater exercised in temporary fixtures; no physical-device execution or FPS qualification.',
    }
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
