#!/usr/bin/env python3
"""Read-only package/source audit plus extracted-installer tests on a scratch card."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def snapshot(root):
    return {str(p.relative_to(root)): digest(p) for p in sorted(root.rglob('*')) if p.is_file()}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--repo', type=Path, required=True)
    ap.add_argument('--work', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    args = ap.parse_args()
    repo, work = args.repo.resolve(), args.work.resolve()
    args.out.parent.mkdir(parents=True, exist_ok=True)
    staged = json.loads((work / 'package-staged.json').read_text())
    package, archive = Path(staged['package']), Path(staged['zip'])
    record = {'status': 'RUNNING', 'physical_card_written': False, 'scratch_only': True,
              'normal_elf_sha256': 'b0d6929cdffe5aa426443f46dcf10de29dc1a636010940de716c5fd55554cb6d',
              'profile_elf_sha256': 'ad1f2966b7da612393fe8fb5f68223aabcace810064b2c7146582877bdf93d97',
              'core_sha256': 'a1c941738cb584cf1579afbfc38ac50be8341ea9639f9840d0a310f578097ad1',
              'checks': {}, 'installer_tests': {}}
    def check(name, condition, detail=None):
        record['checks'][name] = {'passed': bool(condition), 'detail': detail}
        assert condition, name
    try:
        protected = json.loads((work / 'protected-artifacts-before.json').read_text())
        failures = [name for name, sha in protected.items()
                    if not (repo / name).is_file() or digest(repo / name) != sha]
        check('protected_artifacts_unchanged', not failures, {'count': len(protected), 'mismatches': failures})
        selected = json.loads((work / 'selected-source.json').read_text())
        check('selected_nine_source_pins', len(selected) == 9 and all(
            digest(repo / x['path']) == x['after_sha256'] for x in selected), selected)
        basepins = json.loads((work / 'baseline-source.json').read_text())['files']
        selectedtree = work / 'selected'
        srcnames = [name for name in basepins if name.startswith('src/')]
        check('selected_full_source_tree_matches_production', all(
            (selectedtree / name).is_file() and digest(repo / name) == digest(selectedtree / name)
            for name in srcnames), {'file_count': len(srcnames)})
        changed = {name for name in srcnames if digest(repo / name) != basepins[name]}
        expected = {'src/sdk/include/of_gpu.h', 'src/quake2/openfpga/of_emit_q2.c',
                    'src/quake2/src/client/refresh/gl1/gl1_surf.c',
                    'src/quake2/src/common/shared/rand.c'}
        check('only_selected_four_production_sources_change', changed == expected, sorted(changed))
        check('seven_staged_files_match_receipt', set(staged['files']) == {x.name for x in package.iterdir() if x.is_file()}
              and len(staged['files']) == 7 and all(digest(package / n) == v['sha256']
              and (package / n).stat().st_size == v['bytes'] for n, v in staged['files'].items()))
        check('archive_hash_matches_receipt', digest(archive) == staged['zip_sha256'], staged['zip_sha256'])
        manifest = json.loads((package / 'manifest.json').read_text())
        check('normal_profile_core_pairing', all(manifest['files'][name]['sha256'] == record[key]
              for name, key in [('quake2.elf', 'normal_elf_sha256'), ('quake2-gpuprofile.elf', 'profile_elf_sha256'), ('os30.rbf_r', 'core_sha256')]))
        check('manifest_files_match_package', all(digest(package / n) == v['sha256']
              and (package / n).stat().st_size == v['bytes'] for n, v in manifest['files'].items()))
        prior = repo / 'build/experimental/quake2-all-20261014/deployment'
        check('core_metadata_installer_unchanged', all(digest(package / n) == digest(prior / n)
              for n in ['os30.rbf_r', 'core.json', 'install.py']) and digest(package / 'install.py') == digest(repo / 'tools/deploy_quake2_gpu.py'))
        check('timing_limitations_retained', manifest['timing_qualified'] is False
              and manifest['physical_Pocket_tested'] is False
              and manifest['worst_setup_slack_ns'] == -1.038 and manifest['configured_clock_MHz'] == 100)
        scratch = Path(tempfile.mkdtemp(prefix='quake2-package-audit-', dir=work))
        record['scratch'] = str(scratch)
        with zipfile.ZipFile(archive) as z:
            expected_members = {'deployment/' + n for n in staged['files']}
            check('archive_exact_seven_members', len(z.namelist()) == 7 and set(z.namelist()) == expected_members, z.namelist())
            check('archive_bytes_match_staged', all(hashlib.sha256(z.read('deployment/' + n)).hexdigest() == v['sha256']
                  and len(z.read('deployment/' + n)) == v['bytes'] for n, v in staged['files'].items()))
            z.extractall(scratch)
        extracted, card = scratch / 'deployment', scratch / 'card'
        card.mkdir()
        normal_package = repo / 'build/pocket/quake2'
        required = ['Assets/quake2/common/quake2.elf', 'Cores/thinkelastic.quake2/os30.rbf_r',
                    'Cores/thinkelastic.quake2/core.json', 'Assets/quake2/common/os.bin',
                    'Cores/thinkelastic.quake2/loader.bin', 'Assets/quake2/common/quake2.ini',
                    'Assets/quake2/thinkelastic.quake2/quake2.json']
        for relative in required:
            target = card / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(normal_package / relative, target)
        sentinels = {'Assets/quake2/common/config.cfg': b'bind A +attack\nset fov 91\n',
                     'Assets/quake2/common/pak0.pak': b'private-game-data-sentinel\x00\xff',
                     'Saves/quake2/common/config.cfg': b'volume 0.375\nset sensitivity 4.5\n',
                     'Saves/quake2/common/save/slot1/server.ssv': b'private-save-sentinel\x00\x80',
                     'Assets/other-game/common/config.cfg': b'unrelated settings\n'}
        for relative, value in sentinels.items():
            target = card / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(value)
        initial = snapshot(card)
        targets = {'Assets/quake2/common/quake2.elf', 'Cores/thinkelastic.quake2/os30.rbf_r', 'Cores/thinkelastic.quake2/core.json'}
        def run(name, options, good):
            receipt = scratch / (name + '.json')
            command = [sys.executable, str(extracted / 'install.py'), str(card), '--receipt', str(receipt)] + options
            result = subprocess.run(command, cwd=scratch, text=True, capture_output=True)
            data = json.loads(receipt.read_text())
            record['installer_tests'][name] = {'command': command, 'returncode': result.returncode, 'receipt': data}
            assert (result.returncode == 0) == good, (name, result.stdout, result.stderr)
            return data
        before = snapshot(card)
        r = run('preflight', ['--check'], True)
        assert r['preflight_passed'] and not r['deployed'] and snapshot(card) == before
        normal = run('normal', [], True)
        now = snapshot(card)
        assert normal['deployed'] and set(normal['changed_files']) == targets
        assert {n for n in initial if now[n] != initial[n]} == targets
        assert now['Assets/quake2/common/quake2.elf'] == record['normal_elf_sha256']
        assert all(now[n] == initial[n] for n in initial.keys() - targets)
        normal_state = now
        profile = run('profile', ['--profile'], True)
        now = snapshot(card)
        assert profile['deployed'] and now['Assets/quake2/common/quake2.elf'] == record['profile_elf_sha256']
        assert {n for n in now if now[n] != normal_state[n]} == {'Assets/quake2/common/quake2.elf'}
        run('restore_profile_backup', ['--restore', profile['backup']], True)
        assert snapshot(card) == normal_state
        run('restore_original_backup', ['--restore', normal['backup']], True)
        assert snapshot(card) == initial
        osfile = card / 'Assets/quake2/common/os.bin'
        osbytes = osfile.read_bytes()
        osfile.write_bytes(osbytes + b'wrong-os')
        before = snapshot(card)
        r = run('reject_wrong_os', [], False)
        assert not r['deployed'] and not r['changed_files'] and 'OS/loader differs' in r['error'] and snapshot(card) == before
        osfile.write_bytes(osbytes)
        elf = extracted / 'quake2.elf'
        elfbytes = elf.read_bytes()
        elf.write_bytes(bytes([elfbytes[0] ^ 1]) + elfbytes[1:])
        before = snapshot(card)
        r = run('reject_tampered_payload', [], False)
        assert not r['deployed'] and not r['changed_files'] and 'Package checksum mismatch' in r['error'] and snapshot(card) == before
        elf.write_bytes(elfbytes)
        spec = importlib.util.spec_from_file_location('audit_installer', extracted / 'install.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        original_replace, calls = module.os.replace, [0]
        def fail_second_replace(source, destination):
            calls[0] += 1
            if calls[0] == 2:
                raise OSError('audit injected second-rename failure')
            return original_replace(source, destination)
        module.os.replace = fail_second_replace
        before = snapshot(card)
        try:
            r = module.install(extracted, card)
        finally:
            module.os.replace = original_replace
        record['installer_tests']['mid_rename_rollback'] = {'receipt': r, 'replace_calls': calls[0]}
        assert not r['deployed'] and r['rollback_attempted'] and not r['rollback_errors'] and not r['changed_files']
        assert snapshot(card) == before == initial and not list(card.rglob('.q2gpu-*.tmp'))
        check('scratch_game_configs_saves_launchers_preserved', snapshot(card) == initial,
              {'all_card_files': len(initial), 'sentinel_files': sorted(sentinels)})
        check('protected_artifacts_still_unchanged', all(digest(repo / n) == sha for n, sha in protected.items()), {'count': len(protected)})
        check('staged_package_still_unchanged', all(digest(package / n) == v['sha256'] for n, v in staged['files'].items()) and digest(archive) == staged['zip_sha256'])
        record['status'] = 'PASS'
        record['limits'] = ['Scratch-filesystem installation tests do not measure physical SD reliability or power-loss behavior.',
                            'The FPGA remains unqualified at 100 MHz with -1.038 ns setup slack.',
                            'No physical card was mounted or written by this audit.',
                            'CPU gains are matched simulator estimates, not physical Pocket FPS.']
    except Exception as error:
        record['status'] = 'FAIL'
        record['error'] = repr(error)
        raise
    finally:
        record['audit_helper_sha256'] = digest(Path(__file__))
        args.out.write_text(json.dumps(record, indent=2) + '\n')
        print(json.dumps({'status': record['status'], 'out': str(args.out), 'checks': len(record['checks']),
                          'installer_tests': len(record['installer_tests'])}))


if __name__ == '__main__':
    main()
