#!/usr/bin/env python3
"""Build only an ELF from a private current-source copy; never stage a runtime."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--game', choices=['doom', 'heretic', 'hexen', 'duke3d'], required=True)
    parser.add_argument('--alignment', type=int, choices=[8, 16])
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    source, out = args.source.resolve(), args.out.resolve()
    if out == source or source in out.parents:
        parser.error('--out must be outside the source repository')
    out.mkdir(parents=True, exist_ok=False)
    tree = out / 'source'
    # Keep bundled libc crt*.o: they are inputs, not disposable build objects.
    shutil.copytree(source / 'src/sdk', tree / 'src/sdk', symlinks=True,
                    ignore=shutil.ignore_patterns('__pycache__'))
    apps = ['duke3d'] if args.game == 'duke3d' else ['doom', 'heretic', 'hexen']
    for app in apps:
        shutil.copytree(source / 'src' / app, tree / 'src' / app, symlinks=True,
                        ignore=shutil.ignore_patterns('*.o', '*.d', '*.elf', '*.wad', '*.WAD',
                                                     '*.grp', '*.GRP', '*.vhd', 'app_pc', '__pycache__'))
    shutil.copytree(source / 'dist', tree / 'dist', symlinks=True,
                    ignore=shutil.ignore_patterns('*.elf', '*.wad', '*.WAD', '*.grp', '*.GRP',
                                                 '*.vhd', '*.rbf_r', '*.zip'))
    before = {str(p.relative_to(tree)): sha(p) for p in (tree / 'src').rglob('*') if p.is_file()}
    makefile = tree / 'src' / args.game / 'Makefile'
    if args.alignment is not None:
        marker = 'include $(SDK_DIR)/sdk.mk'
        text = makefile.read_text()
        assert text.count(marker) == 1
        addition = ('# Private OS25 alignment trial; preserve the arithmetic flags.\n'
                    'ifeq ($(TARGET),pocket)\n'
                    f'CFLAGS += -falign-functions={args.alignment} -falign-loops={args.alignment}\n'
                    'endif\n\n')
        makefile.write_text(text.replace(marker, addition + marker, 1))
    obj = out / 'obj'
    command = ['make', '-C', str(makefile.parent), 'USE_SDK_CONTAINER=0', 'TARGET=pocket',
               'OBJ_DIR=' + str(obj), str(obj / 'app.elf'), '-j4']
    with (out / 'build.log').open('w') as log:
        subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=True)
    report = {'source': str(source), 'before_sha256': before, 'command': command,
              'compiler': subprocess.check_output(['riscv64-elf-gcc', '--version'], text=True).splitlines()[0],
              'makefile_sha256': sha(makefile), 'elf_sha256': sha(obj / 'app.elf'),
              'scope': 'Application ELF only. No source-repository writes, runtime replacement, or deployment.'}
    (out / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps({'elf': str(obj / 'app.elf'), 'sha256': report['elf_sha256']}))


if __name__ == '__main__':
    main()
