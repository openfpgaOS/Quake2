#!/usr/bin/env python3
"""Build a private Duke application from frozen sources and explicit postimages."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--file', action='append', default=[], metavar='RELATIVE=POSTIMAGE')
    args = parser.parse_args()
    base, out = args.base.resolve(), args.out.resolve()
    if out == base or base in out.parents:
        parser.error('Output must be outside the frozen source tree')
    replacements = []
    for item in args.file:
        relative, postimage = item.split('=', 1)
        name = Path(relative)
        if name.is_absolute() or '..' in name.parts or not relative.startswith('src/duke3d/'):
            parser.error('Only Duke application source postimages are accepted')
        if (base / name).resolve() != base / name or not (base / name).is_file():
            parser.error('Source must be a regular file without redirected parents')
        replacements.append((relative, Path(postimage).resolve()))
    out.mkdir(parents=True, exist_ok=False)
    tree = out / 'source'
    shutil.copytree(base, tree, symlinks=True)
    pins = {str(p.relative_to(base)): sha(p) for p in (base / 'src').rglob('*') if p.is_file()}
    edits = []
    for relative, postimage in replacements:
        destination = tree / relative
        edits.append({'path': relative, 'before_sha256': sha(destination),
                      'after_sha256': sha(postimage), 'postimage': str(postimage)})
        shutil.copy2(postimage, destination)
    obj = out / 'obj'
    command = ['make', '-C', str(tree / 'src/duke3d'), 'USE_SDK_CONTAINER=0',
               'TARGET=pocket', 'OBJ_DIR=' + str(obj), str(obj / 'app.elf'), '-j4']
    with (out / 'build.log').open('w') as log:
        subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=True)
    report = {'base': str(base), 'source_before_sha256': pins, 'edits': edits,
              'command': command,
              'compiler': subprocess.check_output(['riscv64-elf-gcc', '--version'], text=True).splitlines()[0],
              'elf': str(obj / 'app.elf'), 'elf_sha256': sha(obj / 'app.elf'),
              'size': subprocess.check_output(['riscv64-elf-size', str(obj / 'app.elf')], text=True),
              'scope': 'Application ELF only; original checkout, runtime and SD card unchanged.'}
    (out / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps({key: report[key] for key in ('elf', 'elf_sha256', 'size')}, indent=2))


if __name__ == '__main__':
    main()
