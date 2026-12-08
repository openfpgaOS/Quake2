#!/usr/bin/env python3
"""Check or apply the selected OS25 game source updates; no device writes."""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import tempfile


def sha(data):
    return hashlib.sha256(data).hexdigest()


def relative(name):
    path = PurePosixPath(name)
    if path.is_absolute() or '..' in path.parts or str(path) != name:
        raise ValueError('Unsafe path: ' + name)
    return path


def regular_under(root, name):
    path = root / relative(name)
    if path.resolve() != path.absolute() or not path.is_file():
        raise ValueError('Missing, nonregular or symlinked input: ' + str(path))
    return path


def plan(bundle, repos):
    manifest = json.loads((bundle / 'updates.json').read_text())
    if manifest['format'] != 1 or manifest['scope'] != 'os25-game-source-updates':
        raise ValueError('Unsupported update manifest')
    changes = []
    seen = set()
    for row in manifest['files']:
        repo = row['repository']
        if repo not in ('Doom', 'Quake', 'Duke3D', 'Wolfenstein', 'SecondReality'):
            raise ValueError('Unexpected repository: ' + repo)
        name = row['path']
        if not name.startswith('src/') or (repo, name) in seen:
            raise ValueError('Unexpected/duplicate source path: ' + name)
        seen.add((repo, name))
        destination = regular_under(repos, repo + '/' + name)
        source = regular_under(bundle, 'files/' + repo + '/' + name)
        payload = source.read_bytes()
        if sha(payload) != row['after_sha256']:
            raise ValueError('Update payload changed: ' + str(source))
        old = destination.read_bytes()
        if sha(old) not in (row['before_sha256'], row['after_sha256']):
            raise ValueError('Source changed since sweep; review before applying: ' + str(destination))
        changes.append((destination, old, payload, row))
    return changes


def replace(path, data, mode):
    fd, name = tempfile.mkstemp(prefix='.' + path.name + '.os25-', dir=path.parent)
    try:
        with os.fdopen(fd, 'wb') as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.chmod(name, mode)
        os.replace(name, path)
    finally:
        if os.path.exists(name):
            os.unlink(name)


def apply(bundle, repos, backup):
    changes = plan(bundle, repos)  # Validate every target before the first write.
    pending = [row for row in changes if row[1] != row[2]]
    if not pending:
        return {'applied': 0, 'already_current': len(changes)}
    backup.mkdir(parents=True, exist_ok=False)
    saved = []
    for dest, old, new, row in pending:
        path = backup / row['repository'] / row['path']
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(old)
        saved.append(dict(row, original_mode=dest.stat().st_mode & 0o777))
    (backup / 'receipt.json').write_text(json.dumps(saved, indent=2) + '\n')
    written = []
    try:
        for (dest, old, new, row), saved_row in zip(pending, saved):
            if dest.is_symlink() or dest.read_bytes() != old:
                raise ValueError('Target changed during update: ' + str(dest))
            replace(dest, new, saved_row['original_mode'])
            written.append((dest, old, saved_row['original_mode']))
    except BaseException as error:
        rollback_errors = []
        for dest, old, mode in reversed(written):
            try:
                replace(dest, old, mode)
            except BaseException as restore_error:
                rollback_errors.append(str(dest) + ': ' + str(restore_error))
        if rollback_errors:
            raise RuntimeError('Update failed: ' + str(error) +
                               '; some files could not be restored: ' +
                               '; '.join(rollback_errors) +
                               '; original files are saved in ' + str(backup)) from error
        raise
    return {'applied': len(written), 'backup': str(backup),
            'rebuild_required': True, 'device_or_runtime_changed': False}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--bundle', type=Path, default=Path(__file__).resolve().parent / 'updates')
    ap.add_argument('--repos-root', type=Path, required=True)
    ap.add_argument('--apply', action='store_true', help='Write pinned source changes; default only checks')
    ap.add_argument('--backup', type=Path, help='New backup directory required with --apply')
    args = ap.parse_args()
    bundle, repos = args.bundle.resolve(), args.repos_root.resolve()
    if args.apply:
        if not args.backup:
            ap.error('--apply requires --backup pointing to a new directory')
        result = apply(bundle, repos, args.backup.resolve())
    else:
        changes = plan(bundle, repos)
        result = {'checked': len(changes), 'pending': sum(old != new for _, old, new, _ in changes),
                  'repositories': sorted({row['repository'] for *_, row in changes}), 'wrote_files': False}
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
