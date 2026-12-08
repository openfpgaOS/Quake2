#!/usr/bin/env python3
"""Stage the reviewed Hexen application and hash-checked source updates.

Reads the sibling checkout and earlier SD snapshot; writes only a new local
directory. Does not install to either the source checkout or the SD card.
"""
import argparse
import difflib
import hashlib
import json
from pathlib import Path
import shutil


ROOT = Path(__file__).resolve().parents[3]
SOURCE_FILES = [
    'src/hexen/Makefile', 'src/doom/cdoom/z_zone.c',
    *('src/hexen/hexen/' + name for name in (
        'h2_main.c', 'mn_menu.c', 'p_setup.c', 'r_data.c', 'r_draw.c',
        'r_gpu.c', 'r_gpu.h', 'r_local.h', 'r_plane.c', 'r_segs.c', 'sb_bar.c')),
]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def save(path, data):
    path.write_text(json.dumps(data, indent=2) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--elf', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    original = ROOT.parent / 'Doom'
    previous = ROOT / 'build/os25-sweep/sd-update-20261015'
    manifest = json.loads((previous / 'manifest.json').read_text())
    app = 'Assets/hexen/common/hexen.elf'
    old_app = next(row for row in manifest['files'] if row['destination'] == app)
    guards = {name: value for name, value in manifest['guards'].items()
              if name.startswith(('Assets/hexen/', 'Cores/TheDiscordian.hexen/'))
              and not name.endswith('/os30.rbf_r')}
    for row in manifest['files']:
        if row['game'] == 'hexen' and row['destination'] != app:
            if sha(previous / row['payload']) != row['sha256']:
                raise ValueError('Earlier runtime snapshot changed: ' + row['destination'])
            guards[row['destination']] = row['sha256']
    args.out.mkdir(parents=True, exist_ok=False)
    shutil.copy2(args.elf, args.out / 'hexen.elf')
    shutil.copy2(ROOT / 'tools/deploy_os25_games.py', args.out / 'deploy.py')
    shutil.copy2(ROOT / 'tools/experiments/os25_20261015/apply_updates.py',
                 args.out / 'apply_sources.py')
    save(args.out / 'manifest.json', {
        'schema': 1, 'scope': 'hexen-repair', 'games': ['hexen'],
        'description': 'Hexen boot, GPU ownership and rendering repairs; wall batching and zone accounting.',
        'qualification': 'Native RV32 build and model tests; physical Pocket qualification pending.',
        'files': [{'game': 'hexen', 'destination': app, 'payload': 'hexen.elf',
                   'before_sha256': old_app['sha256'], 'sha256': sha(args.elf)}],
        'guards': guards,
    })
    source_rows, patch = [], []
    candidates = {name: args.source / name for name in SOURCE_FILES}
    # The copied Heretic initializer has the same independently tested defect.
    candidates['src/heretic/heretic/r_gpu.c'] = (
        ROOT / 'build/hexen-review/candidate/heretic/r_gpu.c')
    for name, postimage in candidates.items():
        before = original / name
        if before.read_bytes() == postimage.read_bytes():
            continue
        payload = args.out / 'updates/files/Doom' / name
        payload.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(postimage, payload)
        source_rows.append({'repository': 'Doom', 'path': name,
                            'before_sha256': sha(before), 'after_sha256': sha(payload)})
        patch += difflib.unified_diff(before.read_text().splitlines(True),
                                     payload.read_text().splitlines(True),
                                     fromfile='a/' + name, tofile='b/' + name)
    save(args.out / 'updates/updates.json', {
        'format': 1, 'scope': 'os25-game-source-updates', 'files': source_rows})
    (args.out / 'source.patch').write_text(''.join(patch))
    save(args.out / 'build-inputs.json', {
        'elf': str(args.elf.resolve()), 'elf_sha256': sha(args.elf),
        'source': str(args.source.resolve()),
        'source_files': source_rows,
        'installed_before_elf_sha256': old_app['sha256'],
        'installed_runtime_guards': guards,
        'builder': str(Path(__file__).relative_to(ROOT)),
        'builder_sha256': sha(Path(__file__)),
    })
    print(json.dumps({'package': str(args.out), 'elf_sha256': sha(args.elf),
                      'source_files': len(source_rows), 'sd_payloads': 1,
                      'device_or_sibling_writes': False}, indent=2))


if __name__ == '__main__':
    main()
