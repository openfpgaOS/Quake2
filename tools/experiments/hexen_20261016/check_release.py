#!/usr/bin/env python3
"""Exercise the actual release manifest in an isolated card/source fixture."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--package', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    args = ap.parse_args()
    source_package = args.package.resolve()
    old = ROOT / 'build/os25-sweep/sd-update-20261015'
    doom = ROOT.parent / 'Doom'
    manifest = json.loads((source_package / 'manifest.json').read_text())
    source_manifest = json.loads((source_package / 'updates/updates.json').read_text())
    assert len(manifest['files']) == 1
    with tempfile.TemporaryDirectory(prefix='hexen-release-') as temporary:
        fixture = Path(temporary)
        package, card, repos = (fixture / name for name in ('package', 'card', 'repos'))
        shutil.copytree(source_package, package)
        deploy = module('deploy_actual_hexen', package / 'deploy.py')
        sources = module('apply_actual_hexen', package / 'apply_sources.py')
        def put(relative, data):
            target = card / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        for relative, expected in manifest['guards'].items():
            choices = [old / 'payload' / relative, doom / 'dist/hexen' / relative,
                       doom / 'runtime/pocket' / Path(relative).name]
            data = next((p.read_bytes() for p in choices
                         if p.is_file() and sha(p.read_bytes()) == expected), None)
            if relative.endswith('/hexen.ini') and data is None:
                data = (b'[os]\nELF=hexen.elf\nARGS=-iwad "HEXEN.WAD" -noautoload '
                        b'-config "Hexen.cfg" -extraconfig "Hexen.cfg" -saveprefix "Hexen"\n')
            assert data is not None and sha(data) == expected, relative
            put(relative, data)
        app = manifest['files'][0]
        before = (old / 'payload' / app['destination']).read_bytes()
        assert sha(before) == app['before_sha256']
        put(app['destination'], before)
        put('Assets/hexen/common/Hexen.cfg', b'preserve user settings\n')
        put('Assets/hexen/common/Hexen0.hxs', b'preserve hub save\n')
        put('Assets/doom/common/doom.elf', b'preserve other game\n')
        snapshot = {str(p.relative_to(card)): p.read_bytes()
                    for p in card.rglob('*') if p.is_file()}
        checked = deploy.install(package, card, apply=False)
        assert 'error' not in checked and not checked['deployed'], checked
        assert all((card / name).read_bytes() == data for name, data in snapshot.items())
        runtime = card / 'Assets/hexen/common/os.bin'
        original_runtime = runtime.read_bytes()
        runtime.write_bytes(original_runtime + b'changed')
        rejected = deploy.install(package, card, apply=True)
        assert 'compatibility file changed' in rejected['error'], rejected
        assert (card / app['destination']).read_bytes() == before
        runtime.write_bytes(original_runtime)
        installed = deploy.install(package, card, apply=True)
        assert installed['deployed'], installed
        assert sha((card / app['destination']).read_bytes()) == app['sha256']
        assert all((card / name).read_bytes() == data for name, data in snapshot.items()
                   if name != app['destination'])
        restored = deploy.install(package, card, apply=True, restore=Path(installed['backup']))
        assert restored['deployed'], restored
        assert all((card / name).read_bytes() == data for name, data in snapshot.items())
        for row in source_manifest['files']:
            target = repos / row['repository'] / row['path']
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(doom / row['path'], target)
        changes = sources.plan(package / 'updates', repos)
        assert len(changes) == len(source_manifest['files'])
        victim = changes[0][0]
        original = victim.read_bytes()
        victim.write_bytes(original + b'changed')
        try:
            sources.apply(package / 'updates', repos, fixture / 'rejected-backup')
        except ValueError as error:
            assert 'Source changed' in str(error)
        else:
            raise AssertionError('Modified source was accepted')
        assert not (fixture / 'rejected-backup').exists()
        victim.write_bytes(original)
        applied = sources.apply(package / 'updates', repos, fixture / 'source-backup')
        assert applied['applied'] == len(changes)
        for target, old_bytes, new_bytes, row in changes:
            assert target.read_bytes() == new_bytes
            assert (fixture / 'source-backup' / row['repository'] / row['path']).read_bytes() == old_bytes
        again = sources.apply(package / 'updates', repos, fixture / 'unused-backup')
        assert again['applied'] == 0 and again['already_current'] == len(changes)
    report = {'passed': True, 'elf_sha256': app['sha256'],
              'manifest_sha256': sha((source_package / 'manifest.json').read_bytes()),
              'source_manifest_sha256': sha((source_package / 'updates/updates.json').read_bytes()),
              'checks': ['actual pinned guard bytes', 'read-only preflight', 'runtime mismatch refusal',
                         'single-app install', 'config/save/other game preservation', 'exact backup restore',
                         'source mismatch refusal before writes', 'source install and original backups',
                         'source apply idempotence'],
              'real_device_or_sibling_writes': False}
    args.out.write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
