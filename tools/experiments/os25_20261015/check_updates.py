#!/usr/bin/env python3
"""Check update transactions and rejection before any target writes."""
import json
from pathlib import Path
import tempfile
from unittest.mock import patch
import apply_updates as updater
from apply_updates import apply, plan, sha



def check_write_failures(passed):
    """Simulate real replacement failures, including a failed rollback write."""
    with tempfile.TemporaryDirectory(prefix='os25-update-faults-') as temporary:
        root = Path(temporary)
        bundle, repos, backup = root / 'bundle', root / 'repos', root / 'backup'
        names = [('Doom', 'src/doom/Makefile'),
                 ('Quake', 'src/quake/engine/vid_of.c'),
                 ('SecondReality', 'src/secondreality/Graphics/Graphics.cpp')]
        rows, targets, old, new = [], [], {}, {}
        for index, (repository, name) in enumerate(names):
            target = repos / repository / name
            payload = bundle / 'files' / repository / name
            target.parent.mkdir(parents=True)
            payload.parent.mkdir(parents=True)
            old[target] = f'original-{index}\n'.encode()
            new[target] = f'updated-{index}\n'.encode()
            target.write_bytes(old[target])
            target.chmod(0o640)
            payload.write_bytes(new[target])
            targets.append(target)
            rows.append(dict(repository=repository, path=name,
                             before_sha256=sha(old[target]), after_sha256=sha(new[target])))
        (bundle / 'updates.json').write_text(json.dumps(dict(
            format=1, scope='os25-game-source-updates', files=rows)))
        actual_replace = updater.replace

        def assert_complete_backup():
            saved = json.loads((backup / 'receipt.json').read_text())
            assert len(saved) == len(rows)
            for target, row in zip(targets, rows):
                assert (backup / row['repository'] / row['path']).read_bytes() == old[target]

        events = []
        def fail_third_write(target, data, mode):
            assert_complete_backup()
            events.append((target, data))
            if target == targets[2] and data == new[target]:
                raise OSError('injected third-target write failure')
            return actual_replace(target, data, mode)

        with patch.object(updater, 'replace', side_effect=fail_third_write):
            try:
                apply(bundle, repos, backup)
            except OSError:
                pass
            else:
                raise AssertionError('did not report the injected write failure')
        assert all(target.read_bytes() == old[target] for target in targets)
        assert all(target.stat().st_mode & 0o777 == 0o640 for target in targets)
        assert events[-2:] == [(targets[1], old[targets[1]]), (targets[0], old[targets[0]])]
        passed.append('all backups precede replacement; partial write failure rolls back every written file')

        backup = root / 'backup-with-rollback-fault'
        events = []
        def fail_update_and_one_rollback(target, data, mode):
            assert_complete_backup()
            events.append((target, data))
            if target == targets[2] and data == new[target]:
                raise OSError('injected original update failure')
            if target == targets[1] and data == old[target]:
                raise OSError('injected rollback failure')
            return actual_replace(target, data, mode)

        with patch.object(updater, 'replace', side_effect=fail_update_and_one_rollback):
            try:
                apply(bundle, repos, backup)
            except Exception as error:
                detail = str(error)
            else:
                raise AssertionError('did not report update and rollback failures')
        # One failed rollback must not prevent restoring the other earlier file.
        assert targets[0].read_bytes() == old[targets[0]], 'rollback stopped at first failure'
        assert targets[1].read_bytes() == new[targets[1]]
        assert targets[2].read_bytes() == old[targets[2]]
        assert (targets[0], old[targets[0]]) in events
        assert 'injected original update failure' in detail and 'injected rollback failure' in detail
        assert_complete_backup()
        passed.append('rollback failure is reported and does not skip other restorable files')


def main():
    passed = []
    with tempfile.TemporaryDirectory(prefix='os25-update-test-') as temp:
        root = Path(temp); bundle = root/'bundle'; repos = root/'repos'
        names = [('Doom','src/doom/Makefile'), ('SecondReality','src/secondreality/Graphics/Graphics.cpp')]
        rows = []
        for i, (repo, name) in enumerate(names):
            original = f'original-{i}\n'.encode(); updated = f'updated-{i}\n'.encode()
            p = repos/repo/name; p.parent.mkdir(parents=True); p.write_bytes(original); p.chmod(0o640)
            q = bundle/'files'/repo/name; q.parent.mkdir(parents=True); q.write_bytes(updated)
            rows.append(dict(repository=repo,path=name,before_sha256=sha(original),after_sha256=sha(updated)))
        manifest = dict(format=1,scope='os25-game-source-updates',files=rows)
        (bundle/'updates.json').write_text(json.dumps(manifest))
        untouched = {p: p.read_bytes() for p in repos.rglob('*') if p.is_file()}
        assert len(plan(bundle,repos)) == 2 and all(p.read_bytes()==v for p,v in untouched.items())
        passed.append('check is read-only')
        last = repos/names[1][0]/names[1][1]; original = last.read_bytes(); last.write_bytes(b'user edit')
        try: apply(bundle,repos,root/'must-not-exist')
        except ValueError: pass
        else: raise AssertionError('accepted edited target')
        assert not (root/'must-not-exist').exists() and (repos/names[0][0]/names[0][1]).read_bytes()==b'original-0\n'
        last.write_bytes(original); passed.append('all targets validated before backup or write')
        payload=bundle/'files'/names[0][0]/names[0][1]; expected=payload.read_bytes();payload.write_bytes(b'tampered')
        try: plan(bundle,repos)
        except ValueError: pass
        else: raise AssertionError('accepted tampered payload')
        payload.write_bytes(expected);passed.append('payload tampering rejected')
        last.unlink();last.symlink_to(repos/names[0][0]/names[0][1])
        try: plan(bundle,repos)
        except ValueError: pass
        else: raise AssertionError('accepted symlink')
        last.unlink();last.write_bytes(original);last.chmod(0o640);passed.append('symlink rejected')
        result=apply(bundle,repos,root/'backup')
        assert result['applied']==2
        for repo,name in names:
            p=repos/repo/name;assert p.read_bytes()==(bundle/'files'/repo/name).read_bytes()
            assert (root/'backup'/repo/name).read_bytes()==untouched[p]
            assert p.stat().st_mode&0o777==0o640
        passed.append('exact update, original backups and file modes preserved')
        assert apply(bundle,repos,root/'unused')['applied']==0 and not (root/'unused').exists()
        passed.append('idempotent reapply')
    check_write_failures(passed)
    print(json.dumps(dict(passed=True,cases=passed),indent=2))

if __name__=='__main__':main()
