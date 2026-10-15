#!/usr/bin/env python3
"""Verify withdrawn canonical package and immutable recovery evidence; scratch only."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import tempfile
import zipfile


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def hashes(root):
    return {str(p.relative_to(root)): sha(p) for p in root.rglob('*') if p.is_file()}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--repo', required=True, type=Path)
    ap.add_argument('--out', required=True, type=Path)
    args = ap.parse_args()
    root = args.repo.resolve()
    package = root / 'build/experimental/quake2-other-20261014/deployment'
    archive = package.parent / 'quake2-other-experimental-update.zip'
    evidence = root / 'docs/measurements/quake2-physical-regression-20261014'
    receipt = json.loads((evidence / 'withdrawal.json').read_text())
    backup = package / 'backups/before-20261014T233328Z-z8rlmdmz'
    expected_backup = {
        'Assets/quake2/common/quake2.elf': '10581bdb05e98c87dcd08abb2798549267793920f6c91e1c6be964b0dd9fb636',
        'Cores/thinkelastic.quake2/os30.rbf_r': '7c7021e65b0bf02b5522be9b184bb9e36497f989f403149b9f98fe1ebbe82551',
        'Cores/thinkelastic.quake2/core.json': 'd780a23ad7138584f2eaeca67c072537f8b1df0a9cbf61ee169b5514e9a63af8',
    }
    original_receipt = '05460645d0b5324d2a38292e1799a00a555bae6c650bdf7873c9af5dafb95f28'
    assert sha(backup / 'receipt.json') == original_receipt
    assert json.loads((backup / 'receipt.json').read_text())['before'] == expected_backup
    assert all(sha(backup / name) == digest for name, digest in expected_backup.items())
    assert receipt['zip_sha256'] == sha(archive) == '411077f038b1a9be018c4f7ebdc13f966b1f65af318e3f45ef969da79b638a17'
    original_archive = evidence / 'original-package/quake2-other-experimental-update.zip'
    assert sha(original_archive) == receipt['original_zip_sha256'] == '39eb6f7d3042571ce55cb1c0e8132b66c24fc427334c8225069228b3b84b038a'
    assert all(sha(package / name) == digest for name, digest in receipt['files'].items())
    assert sha(root / 'tools/deploy_quake2_gpu.py') == receipt['files']['install.py']
    manifest = json.loads((package / 'manifest.json').read_text())
    assert manifest['withdrawn'] is True
    assert all(sha(package / name) == item['sha256'] for name, item in manifest['files'].items())
    tests = []
    with tempfile.TemporaryDirectory(prefix='quake2-withdrawal-audit-') as temporary:
        temp = Path(temporary)
        with zipfile.ZipFile(archive) as z:
            assert len(z.namelist()) == 7
            assert set(z.namelist()) == {'deployment/' + name for name in receipt['files']}
            assert all(z.read('deployment/' + name) == (package / name).read_bytes() for name in receipt['files'])
            z.extractall(temp)
        extracted = temp / 'deployment'
        spec = importlib.util.spec_from_file_location('withdrawn_installer', extracted / 'install.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        card = temp / 'card'
        for name, relative in module.DESTINATIONS.items():
            dest = card / relative
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(extracted / name, dest)
        preserve = card / 'Saves/quake2/common/config.cfg'
        preserve.parent.mkdir(parents=True)
        preserve.write_bytes(b'private settings, unchanged\n')
        before = hashes(card)
        for profile in [False, True]:
            for check in [False, True]:
                result = module.install(extracted, card, profile=profile, check=check)
                assert not result['deployed'] and not result.get('preflight_passed')
                assert not result['changed_files'] and 'withdrawn' in result['error']
                assert hashes(card) == before and not (extracted / 'backups').exists()
                tests.append({'profile': profile, 'preflight': check, 'denied_without_mutation': True})
        # Plan explicit restore against this actual backup. This reads hashes only.
        plan = module.plan(extracted, card, restore=backup)
        assert {str(dst.relative_to(card)): digest for _, dst, digest in plan} == expected_backup
        assert all(sha(src) == digest for src, _, digest in plan)
        assert hashes(card) == before and not (extracted / 'backups').exists()
    assert sha(backup / 'receipt.json') == original_receipt
    assert all(sha(backup / name) == digest for name, digest in expected_backup.items())
    assert all(sha(package / name) == digest for name, digest in receipt['files'].items())
    result = {
        'status': 'PASS', 'physical_card_written': False,
        'canonical_zip_sha256': sha(archive), 'canonical_members': 7,
        'canonical_zip_exact_package_bytes': True, 'withdrawn': True,
        'installer_sha256': receipt['files']['install.py'], 'tests': tests,
        'explicit_actual_backup_restore_plan_accepted': True,
        'backup_files_unchanged': expected_backup,
        'backup_receipt_unchanged_sha256': original_receipt,
        'original_zip_retained_unchanged_sha256': sha(original_archive),
        'withdrawal_receipt_sha256': sha(evidence / 'withdrawal.json'),
        'helper_sha256': sha(Path(__file__)),
        'limits': ['No physical restoration or gameplay recovery is claimed.',
                   'Already-copied original archives cannot be revoked; only the canonical local archive is blocked.']
    }
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps({'status': 'PASS', 'out': str(args.out)}))


if __name__ == '__main__':
    main()
