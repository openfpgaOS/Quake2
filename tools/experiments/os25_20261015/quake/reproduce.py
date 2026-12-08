#!/usr/bin/env python3
"""Build isolated Quake controls/candidates and run the pinned OS25 qsim gate.

No source repository, installed game, FPGA bitstream, or SD card is changed.
Requires native riscv64-elf GCC, make, patch, a C compiler and pyelftools.
Game PAK files remain user supplied. Source pins intentionally reject drift.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
CONFIGS = {'baseline': '', 'loop16': '-falign-loops=16',
           'loop8': '-falign-loops=8',
           'compact': '-falign-functions=16 -falign-loops=8',
           'fixed64': '', 'fixed8': '-falign-loops=8'}
ALIGNMENT = ('\n# Isolated OS25 alignment experiment; empty value preserves the control.\n'
             'CFLAGS += $(OS25_ALIGN_FLAGS)\nLDFLAGS += $(OS25_ALIGN_FLAGS)\n')


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def copy_pinned(source, dest, pins):
    for name, expected in pins.items():
        original = source / name
        if sha(original) != expected:
            raise RuntimeError(f'Input differs from tested source: {original}')
        target = dest / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(original, target)


def run(command, logfile, cwd=None, env=None):
    with logfile.open('w') as output:
        subprocess.run(command, cwd=cwd, env=env, stdout=output,
                       stderr=subprocess.STDOUT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True, help='Read-only Quake repository')
    parser.add_argument('--qsim-source', type=Path, required=True, help='Read-only SDK tools/qsim')
    parser.add_argument('--data-dir', type=Path, required=True, help='Registered Quake id1 with both PAKs')
    parser.add_argument('--out', type=Path, required=True, help='New private output directory')
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--profile', action='store_true', help='Also measure five workloads on baseline/fixed64/fixed8')
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    for field in ('source', 'qsim_source', 'data_dir', 'out'):
        setattr(args, field, getattr(args, field).resolve())
    args.out.mkdir(parents=True, exist_ok=False)
    pins = json.loads((HERE / 'source-pins.json').read_text())
    qpins = json.loads((HERE / 'qsim-source-pins.json').read_text())
    prepared = json.loads((HERE / 'prepared.json').read_text())
    for name, expected in prepared['data'].items():
        if sha(args.data_dir / Path(name).name) != expected:
            raise RuntimeError(f'PAK mismatch: {name}')
    source = args.out / 'source'
    qsim = args.out / 'qsim'
    copy_pinned(args.source, source, pins)
    copy_pinned(args.qsim_source, qsim, qpins)
    makefile = source / 'src/quake/Makefile'
    text = makefile.read_text()
    anchor = 'LDFLAGS += -O3 -flto=auto\n'
    if text.count(anchor) != 1:
        raise RuntimeError('Makefile insertion point changed')
    makefile.write_text(text.replace(anchor, anchor + ALIGNMENT))
    fixed = args.out / 'fixed-source'
    shutil.copytree(source, fixed)
    run(['patch', '-p1', '--batch', '--forward', '-i', str(HERE / 'coherency.patch')],
        args.out / 'patch.log', cwd=fixed)
    for name, pair in json.loads((HERE / 'coherency-pins.json').read_text()).items():
        if sha(fixed / name) != pair['after']:
            raise RuntimeError(f'Patched source mismatch: {name}')
    run(['make', '-j' + str(args.jobs), 'qsim'], args.out / 'qsim-build.log', cwd=qsim)
    builds = {}
    for label, flags in CONFIGS.items():
        obj = args.out / ('obj-' + label)
        tree = fixed if label.startswith('fixed') else source
        command = ['make', '-C', str(tree / 'src/quake'), '-j' + str(args.jobs),
                   'USE_SDK_CONTAINER=0', 'OBJ_DIR=' + str(obj),
                   'OS25_ALIGN_FLAGS=' + flags, str(obj / 'app.elf')]
        run(command, args.out / (label + '-build.log'))
        builds[label] = {'command': command, 'sha256': sha(obj / 'app.elf')}
    (args.out / 'builds.json').write_text(json.dumps(builds, indent=2) + '\n')
    gate = args.out / 'gate-fixed8'
    env = dict(os.environ, QSIM_DATA_DIR=str(args.data_dir), QSIM_GATE_JOBS=str(args.jobs))
    run(['bash', str(qsim / 'gate.sh'), str(args.out / 'obj-fixed64/app.elf'),
         str(args.out / 'obj-fixed8/app.elf'), str(gate)], args.out / 'gate-fixed8.log', env=env)
    subprocess.run(['python3', str(HERE / 'check_gate.py'), str(gate), '--output',
                    str(args.out / 'strict-gate.json')], check=True)
    if args.profile:
        from elftools.elf.elffile import ELFFile
        with (args.out / 'obj-fixed64/app.elf').open('rb') as stream:
            elf = ELFFile(stream)
            top = max(s['p_vaddr'] + s['p_memsz'] for s in elf.iter_segments()
                      if s['p_type'] == 'PT_LOAD' and s['p_memsz'] and s['p_vaddr'] >= 0x10400000)
        heap = hex(0x13a00000 - ((top + 15) & ~15))

        def profile(item):
            label, work = item
            out = args.out / 'profiles' / label / work
            out.mkdir(parents=True)
            command = [str(qsim / 'qsim'), str(args.out / ('obj-' + label) / 'app.elf'),
                       '--app', str(qsim / 'apps/quake/quake.app'), '--data-dir', str(args.data_dir),
                       '--out', str(out), '--profile', '--mem', 'strict', '--gpu-sched', 'eager',
                       '--heap-size', heap, '--label', work]
            if work == 'play1':
                command += ['--file', 'play1.cfg=' + str(qsim / 'apps/quake/workloads/play1.cfg'),
                            '--args', '+exec play1.cfg +host_framerate 0.1',
                            '--window-on', 'QSIM_WINDOW', '--window-end-on', 'QSIM_WINDOW_END',
                            '--end-on', 'QSIM_END']
            else:
                guest = '+timedemo ' + work + ' +host_framerate 0.1'
                if work == 'fx2':
                    guest = '+r_waterwarp 1 +r_drawparticles 1 +r_dynamic 1 +d_mipscale 1.5 +timedemo demo2 +host_framerate 0.1'
                command += ['--args', guest]
            run(command, out / 'run.log')
            (out / 'command.json').write_text(json.dumps(command, indent=2) + '\n')

        jobs = [(label, work) for label in ('baseline', 'fixed64', 'fixed8')
                for work in ('demo1', 'demo2', 'demo3', 'fx2', 'play1')]
        with concurrent.futures.ThreadPoolExecutor(max_workers=min(args.jobs, 2)) as pool:
            list(pool.map(profile, jobs))
    print('Complete. Selected source: fixed-source; alignment remains 64. No installation performed.')


if __name__ == '__main__':
    main()
