#!/usr/bin/env python3
"""Stage a Duke application trial with source patches and exact runtime guards."""
import argparse
import difflib
import hashlib
import json
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[3]
FILES = ['src/duke3d/Makefile', 'src/duke3d/Engine/src/fixedPoint_math.c',
         'src/duke3d/Engine/src/draw.c', 'src/duke3d/d3d_gpu.c']


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def save(path, data):
    path.write_text(json.dumps(data, indent=2) + '\n')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--source', type=Path, required=True)
    ap.add_argument('--elf', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    args = ap.parse_args()
    previous = ROOT / 'build/os25-sweep/sd-update-20261015'
    old = json.loads((previous / 'manifest.json').read_text())
    app = 'Assets/duke3d/common/duke3d.elf'
    before = next(r for r in old['files'] if r['destination'] == app)
    guards = {name: value for name, value in old['guards'].items()
              if name.startswith(('Assets/duke3d/', 'Cores/ThinkElastic.Duke3D/'))
              and not name.endswith('/os30.rbf_r')}
    for row in old['files']:
        if row['game'] == 'duke3d' and row['destination'] != app:
            assert sha(previous / row['payload']) == row['sha256']
            guards[row['destination']] = row['sha256']
    assert sha(previous / before['payload']) == before['sha256']
    args.out.mkdir(parents=True, exist_ok=False)
    shutil.copy2(args.elf, args.out / 'duke3d.elf')
    shutil.copy2(ROOT / 'tools/deploy_os25_games.py', args.out / 'deploy.py')
    shutil.copy2(ROOT / 'tools/experiments/os25_20261015/apply_updates.py',
                 args.out / 'apply_sources.py')
    save(args.out / 'manifest.json', {
        'schema': 1, 'scope': 'duke3d-optimization', 'games': ['duke3d'],
        'description': 'Duke3D application optimization trial; existing runtime and core retained.',
        'qualification': 'Native RV32 build, exact helper tests and recorded-demo model comparisons; physical performance pending.',
        'files': [{'game': 'duke3d', 'destination': app, 'payload': 'duke3d.elf',
                   'sha256': sha(args.elf), 'before_sha256': before['sha256']}],
        'guards': guards,
    })
    rows, patch = [], []
    for name in FILES:
        original, postimage = ROOT.parent / 'Duke3D' / name, args.source / name
        if original.read_bytes() == postimage.read_bytes():
            continue
        target = args.out / 'updates/files/Duke3D' / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(postimage, target)
        rows.append({'repository': 'Duke3D', 'path': name,
                     'before_sha256': sha(original), 'after_sha256': sha(target)})
        patch += difflib.unified_diff(original.read_text().splitlines(True),
                                     target.read_text().splitlines(True),
                                     fromfile='a/' + name, tofile='b/' + name)
    save(args.out / 'updates/updates.json', {
        'format': 1, 'scope': 'os25-game-source-updates', 'files': rows})
    (args.out / 'source.patch').write_text(''.join(patch))
    save(args.out / 'build-inputs.json', {
        'elf': str(args.elf.resolve()), 'elf_sha256': sha(args.elf),
        'source': str(args.source.resolve()), 'source_files': rows,
        'installed_before_elf_sha256': before['sha256'],
        'builder_sha256': sha(Path(__file__)),
    })
    print(json.dumps({'package': str(args.out), 'source_files': len(rows),
                      'elf_sha256': sha(args.elf), 'device_or_sibling_writes': False}, indent=2))


if __name__ == '__main__':
    main()
