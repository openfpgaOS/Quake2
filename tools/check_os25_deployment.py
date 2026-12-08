#!/usr/bin/env python3
"""Exercise OS25 deployment and recovery using small temporary mock cards."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import tempfile
from unittest.mock import patch


def digest(data):
    return hashlib.sha256(data).hexdigest()


def snapshot(root):
    """Include names, modes and symlink targets, without following symlinks."""
    result = {}
    if root.exists():
        for item in sorted(root.rglob('*')):
            name = item.relative_to(root).as_posix()
            if item.is_symlink():
                result[name] = ['symlink', os.readlink(item)]
            elif item.is_file():
                result[name] = ['file', digest(item.read_bytes()), item.stat().st_mode & 0o777]
            elif item.is_dir():
                result[name] = ['directory', item.stat().st_mode & 0o777]
    return result


def put(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def write_json(path, value):
    put(path, (json.dumps(value, indent=2) + '\n').encode())


def load_module(path):
    spec = importlib.util.spec_from_file_location('tested_os25_deployer', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def rejected(installer, package, card, **kwargs):
    """A refusal must not change either package or card, including names."""
    before = snapshot(package), snapshot(card)
    try:
        result = installer.install(package, card, **kwargs)
    except (ValueError, RuntimeError, OSError) as error:
        result = {'error': str(error)}
    assert result.get('error'), result
    assert not result.get('deployed') and not result.get('changed_files'), result
    assert before == (snapshot(package), snapshot(card)), result
    return result


def run_tests(installer, root):
    results = []
    destinations = installer.APP_DESTINATIONS
    assert len(destinations) == 7 and 'secondreality' in destinations

    def fixture(name):
        home = root / name
        package, card = home / 'package', home / 'card'
        package.mkdir(parents=True)
        card.mkdir()
        files, guards = [], {}
        for game, destination in destinations.items():
            before = None if game == 'secondreality' else ('installed ' + game).encode()
            after = ('\x7fELF selected ' + game).encode()
            if before is not None:
                put(card / destination, before)
            payload = 'apps/' + game + '.elf'
            put(package / payload, after)
            files.append(dict(game=game, destination=destination, payload=payload,
                              sha256=digest(after),
                              before_sha256=digest(before) if before is not None else None))
            if game != 'secondreality':
                for name in installer.REQUIRED_GUARDS[game]:
                    relative = Path(name)
                    data = ('protected ' + relative.as_posix()).encode()
                    put(card / relative, data)
                    guards[relative.as_posix()] = digest(data)
        # Exercise the same app plus matched runtime/core update shape used for
        # the three games whose inspected runtime needs to move with the app.
        for game in ('heretic', 'hexen', 'wolfenstein'):
            for relative in installer.REQUIRED_GUARDS[game][:5]:
                before = guards.pop(relative)
                data = ('selected runtime ' + relative).encode()
                payload = 'runtime/' + relative
                put(package / payload, data)
                files.append(dict(game=game, destination=relative, payload=payload,
                                  sha256=digest(data), before_sha256=before))
        for relative in [*installer.REQUIRED_GUARDS['secondreality'],
                         'Platforms/secondreality.json', 'Platforms/_images/secondreality.bin']:
            data = ('new SecondReality ' + relative).encode()
            payload = 'new/' + relative
            put(package / payload, data)
            files.append(dict(game='secondreality', destination=relative, payload=payload,
                              sha256=digest(data), before_sha256=None))
        # These sentinels deliberately do not belong to the selected update.
        for relative in ('Assets/doom/common/config.cfg', 'Assets/quake/common/save/test.sav',
                         'Assets/quake2/common/quake2.elf', 'Assets/sm64/common/sm64.elf',
                         'Cores/thinkelastic.quake2/os30.rbf_r', 'Cores/thinkelastic.sm64/os30.rbf_r'):
            put(card / relative, ('retain user file ' + relative).encode())
        manifest = dict(schema=1, games=list(destinations), files=files, guards=guards)
        write_json(package / 'manifest.json', manifest)
        return package, card, manifest

    def passed(name):
        results.append({'case': name, 'passed': True})

    def refusal(name, mutate, *, apply=True):
        package, card, manifest = fixture(name)
        mutate(package, card, manifest)
        rejected(installer, package, card, apply=apply)
        passed(name)

    package, card, manifest = fixture('read-only-plan')
    before = snapshot(package), snapshot(card)
    entries, guards = installer.plan(package, card)
    assert len(entries) == len(manifest['files']) and guards == manifest['guards']
    result = installer.install(package, card)
    assert result['preflight_passed'] and not result.get('deployed')
    assert before == (snapshot(package), snapshot(card))
    passed('default check and plan are read-only')

    refusal('tampered payload rejects before backup',
            lambda p, c, m: put(p / m['files'][-1]['payload'], b'corrupt payload'))
    existing = next(game for game in destinations if game != 'secondreality')
    refusal('unknown old application rejects before backup',
            lambda p, c, m: put(c / destinations[existing], b'unrecognized app'))
    refusal('already existing new-game file is not overwritten',
            lambda p, c, m: put(c / destinations['secondreality'], b'foreign SecondReality'))
    refusal('changed protected core rejects before backup',
            lambda p, c, m: put(c / next(k for k in m['guards'] if k.endswith('.rbf_r')), b'newer core'))
    refusal('changed protected runtime rejects before backup',
            lambda p, c, m: put(c / next(k for k in m['guards'] if k.endswith('os.bin')), b'other runtime'))
    refusal('changed protected config rejects before backup',
            lambda p, c, m: put(c / next(k for k in m['guards'] if k.endswith('.ini')), b'user changed ini'))
    refusal('changed protected launcher rejects before backup',
            lambda p, c, m: put(c / installer.REQUIRED_GUARDS[existing][-2], b'user changed launcher'))

    def select_one_file(package, card, manifest, relative):
        row = next(row for row in manifest['files'] if row['destination'] == relative)
        put(card / relative, (package / row['payload']).read_bytes())

    refusal('new application with old matched runtime rejects',
            lambda p, c, m: select_one_file(p, c, m, destinations['heretic']))
    refusal('old application with new matched core rejects',
            lambda p, c, m: select_one_file(p, c, m, installer.REQUIRED_GUARDS['heretic'][2]))
    refusal('partial SecondReality installation rejects',
            lambda p, c, m: select_one_file(p, c, m, destinations['secondreality']))

    for kind in ('payload', 'destination', 'guard'):
        def symlink_leaf(package, card, manifest, kind=kind):
            if kind == 'payload':
                path = package / manifest['files'][0]['payload']
            elif kind == 'destination':
                path = card / destinations[existing]
            else:
                path = card / next(iter(manifest['guards']))
            outside = package.parent / ('outside-' + kind)
            outside.write_bytes(path.read_bytes())
            path.unlink()
            path.symlink_to(outside)
        refusal(kind + ' symlink rejects', symlink_leaf)

    def manifest_edit(change):
        def mutate(package, card, manifest):
            change(manifest)
            write_json(package / 'manifest.json', manifest)
        return mutate

    refusal('unknown game rejects', manifest_edit(lambda m: m['games'].append('sm64')))
    refusal('missing application rejects', manifest_edit(lambda m: m['files'].pop(0)))
    refusal('duplicate destination rejects', manifest_edit(lambda m: m['files'].append(dict(m['files'][0]))))
    refusal('destination traversal rejects', manifest_edit(lambda m: m['files'][0].update(destination='../outside.elf')))
    refusal('OS30 destination rejects', manifest_edit(lambda m: m['files'][0].update(destination='Assets/quake2/common/quake2.elf')))
    refusal('payload traversal rejects', manifest_edit(lambda m: m['files'][0].update(payload='../outside.elf')))
    refusal('invalid hash rejects', manifest_edit(lambda m: m['files'][0].update(sha256='not-a-sha256')))
    refusal('required guard omission rejects', manifest_edit(
        lambda m: m['guards'].pop(installer.REQUIRED_GUARDS[existing][0])))

    def parent_symlink(package, card, manifest):
        parent = (card / destinations[existing]).parent
        outside = package.parent / 'redirected-common'
        parent.rename(outside)
        parent.symlink_to(outside, target_is_directory=True)
    refusal('destination parent symlink rejects', parent_symlink)

    package, card, manifest = fixture('complete-update-and-restore')
    original = snapshot(card)
    result = installer.install(package, card, apply=True)
    assert result['deployed'] and not result.get('error'), result
    changed = {row['destination'] for row in manifest['files']}
    assert set(result['changed_files']) == changed
    backup = Path(result['backup'])
    receipt = json.loads((backup / 'receipt.json').read_text())
    assert receipt['guards'] == manifest['guards']
    for row in manifest['files']:
        relative = row['destination']
        assert digest((card / relative).read_bytes()) == row['sha256']
        assert receipt['before'][relative] == row['before_sha256']
        assert receipt['after'][relative] == row['sha256']
        if row['before_sha256'] is None:
            assert not (backup / relative).exists()
        else:
            assert digest((backup / relative).read_bytes()) == row['before_sha256']
    for name, entry in original.items():
        if name not in changed:
            assert snapshot(card)[name] == entry
    passed('all seven games and three matched runtimes apply with exact backups and untouched guards/config/saves/OS30 files')
    before = snapshot(package), snapshot(card)
    again = installer.install(package, card, apply=True)
    assert again['preflight_passed'] and not again['changed_files'] and not again.get('error'), again
    assert before == (snapshot(package), snapshot(card))
    passed('idempotent installed selection creates no backup or writes')
    old_file = next(row for row in manifest['files'] if row['before_sha256'] is not None)
    saved_path = backup / old_file['destination']
    good_backup = saved_path.read_bytes()
    saved_path.write_bytes(b'damaged backup')
    rejected(installer, package, card, apply=True, restore=backup)
    saved_path.write_bytes(good_backup)
    passed('restore rejects a damaged backup before any writes')
    target_file = card / old_file['destination']
    selected = target_file.read_bytes()
    target_file.write_bytes(b'unknown app installed after update')
    rejected(installer, package, card, apply=True, restore=backup)
    target_file.write_bytes(selected)
    passed('restore refuses to overwrite an unknown newer application')
    receipt_path = backup / 'receipt.json'
    good_receipt = receipt_path.read_bytes()
    damaged_receipt = json.loads(good_receipt)
    damaged_receipt['before'][old_file['destination']] = '0' * 64
    write_json(receipt_path, damaged_receipt)
    rejected(installer, package, card, apply=True, restore=backup)
    receipt_path.write_bytes(good_receipt)
    passed('restore rejects receipt predecessor tampering')
    restored = installer.install(package, card, apply=True, restore=backup)
    assert restored['deployed'] and not restored.get('error'), restored
    restored_files = {k: v for k, v in snapshot(card).items() if v[0] != 'directory'}
    original_files = {k: v for k, v in original.items() if v[0] != 'directory'}
    assert restored_files == original_files
    passed('restore returns all six old applications and matched runtimes and deletes new SecondReality files')

    for rollback_fault in (False, True, 'cleanup'):
        name = ('rollback-temporary-cleanup-failure-continues' if rollback_fault == 'cleanup'
                else 'rollback-failure-continues' if rollback_fault else 'late-write-failure-rollback')
        package, card, manifest = fixture(name)
        original = snapshot(card)
        rows = {row['destination']: row for row in manifest['files']}
        last = manifest['files'][-1]['destination']
        earlier = manifest['files'][1]['destination']
        assert rows[earlier]['before_sha256'] is not None
        expected = {row['sha256'] for row in manifest['files']}
        synced, publications = set(), []
        real_replace, real_fsync, real_unlink = os.replace, os.fsync, Path.unlink
        failed = False
        failed_temporary = None

        def observe_fsync(fd):
            result = real_fsync(fd)
            fdpath = Path('/proc/self/fd') / str(fd)
            if fdpath.is_file():
                synced.add(digest(fdpath.read_bytes()))
            return result

        def fail_replace(source, destination):
            nonlocal failed, failed_temporary
            source, destination = Path(source), Path(destination)
            if destination.is_relative_to(card):
                relative = destination.relative_to(card).as_posix()
                if relative in rows:
                    value = digest(source.read_bytes())
                    if not publications:
                        receipts = list((package / 'backups').glob('*/receipt.json'))
                        assert len(receipts) == 1
                        saved = json.loads(receipts[0].read_text())
                        assert set(saved['before']) == set(rows)
                        for key, row in rows.items():
                            if row['before_sha256'] is not None:
                                assert digest((receipts[0].parent / key).read_bytes()) == row['before_sha256']
                        staged_hashes = {digest(p.read_bytes()) for p in card.rglob('.os25-*.tmp')}
                        assert expected <= staged_hashes, 'published before all payloads were staged'
                        assert expected <= synced, 'published before all staged files were fsynced'
                    publications.append((relative, value))
                    if relative == last and value == rows[relative]['sha256']:
                        failed = True
                        raise OSError('injected late publication failure')
                    if (rollback_fault and failed and relative == earlier
                            and value == rows[relative]['before_sha256']):
                        failed_temporary = source
                        raise OSError('injected rollback failure')
            return real_replace(source, destination)

        def fail_cleanup(path, *args, **kwargs):
            if rollback_fault == 'cleanup' and path == failed_temporary:
                raise OSError('injected rollback temporary cleanup failure')
            return real_unlink(path, *args, **kwargs)

        with patch.object(installer.os, 'fsync', side_effect=observe_fsync), \
                patch.object(installer.os, 'replace', side_effect=fail_replace), \
                patch.object(Path, 'unlink', new=fail_cleanup):
            outcome = installer.install(package, card, apply=True)
        assert failed and not outcome['deployed'] and outcome['rollback_attempted'], outcome
        assert 'injected late publication failure' in outcome['error']
        if rollback_fault:
            assert set(outcome['changed_files']) == {earlier}, outcome
            assert any('injected rollback failure' in item for item in outcome['rollback_errors'])
            # The first file must still restore after the later restore failed.
            first = manifest['files'][0]['destination']
            assert digest((card / first).read_bytes()) == rows[first]['before_sha256']
            adjusted = snapshot(card)
            adjusted[earlier] = original[earlier]
            if rollback_fault == 'cleanup':
                assert 'injected rollback temporary cleanup failure' in json.dumps(outcome)
                adjusted.pop(failed_temporary.relative_to(card).as_posix(), None)
            assert adjusted == original
        else:
            assert not outcome['changed_files'] and not outcome['rollback_errors'], outcome
            assert snapshot(card) == original
        if rollback_fault != 'cleanup':
            assert not list(card.rglob('.os25-*.tmp'))
        passed(name + ': all backups and fsynced staging precede publication')
        if rollback_fault is True:
            recovery = installer.install(package, card, apply=True, restore=Path(outcome['backup']))
            assert recovery['deployed'] and not recovery.get('error'), recovery
            assert snapshot(card) == original
            passed('explicit restore recovers a mixed application/runtime state after failed rollback')

    package, card, manifest = fixture('guard-changes-during-staging')
    original = snapshot(card)
    expected = {row['sha256'] for row in manifest['files']}
    guard = next(iter(manifest['guards']))
    real_stage = installer.stage
    staged_count = 0

    def change_guard(source, destination, expected_hash):
        nonlocal staged_count
        staged = real_stage(source, destination, expected_hash)
        if expected_hash in expected:
            staged_count += 1
            if staged_count == len(manifest['files']):
                put(card / guard, b'external change during staging')
        return staged

    with patch.object(installer, 'stage', side_effect=change_guard):
        result = installer.install(package, card, apply=True)
    assert result.get('error') and not result['deployed'] and not result['changed_files'], result
    after = snapshot(card)
    after[guard] = original[guard]
    assert after == original
    passed('guards are rechecked after staging and before publication')
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path,
                        default=Path(__file__).with_name('deploy_os25_games.py'))
    parser.add_argument('--out', type=Path, help='Optional JSON result path')
    args = parser.parse_args()
    installer = load_module(args.source)
    with tempfile.TemporaryDirectory(prefix='os25-deployment-test-') as temporary:
        results = run_tests(installer, Path(temporary))
    report = {'passed': True, 'cases': len(results), 'results': results,
              'source_sha256': digest(args.source.read_bytes()),
              'test_sha256': digest(Path(__file__).read_bytes()),
              'scope': 'Synthetic temporary card/package; no real SD card or game assets'}
    if args.out:
        write_json(args.out, report)
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
