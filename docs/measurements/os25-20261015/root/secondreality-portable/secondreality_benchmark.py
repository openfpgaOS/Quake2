#!/usr/bin/env python3
"""Replay SecondReality's actual presentation code on a private RV32 qsim.

No game assets, full demo, OS execution costs or physical FPGA FPS are modeled.
All copied sources, toolchain/runtime inputs, commands and outputs are recorded.
The source repositories are read-only inputs; --output must be a new directory.
"""
import argparse
import concurrent.futures
import csv
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ENV_BEFORE = 'acf0c68f233dafb6816ba2c3392daca8cf0c080763abd98be3911df85b8b05e1'
ENV_AFTER = '028c496d488147db1145a739451ee7cae285c406c7635d9bc5faf73b227cbc16'
EPOCH = '1792022400'
MAKEFILE = '''APP = presentation-bench
SDK_DIR = ../sdk
ROOT = $(realpath $(CURDIR)/../..)
OBJ_DIR = $(ROOT)/.obj/presentation-bench
BUILD_DIR = $(OBJ_DIR)
SRCS =
SRCS_CXX = main.cpp Graphics.cpp
CFLAGS = -I../secondreality
CXXFLAGS = -std=gnu++20 -Wno-narrowing -I../secondreality -I../secondreality/Graphics
.DEFAULT_GOAL := all
include $(SDK_DIR)/sdk.mk
all: $(OBJ_DIR)/app.elf
'''
SCOPE = ('Actual Graphics.cpp plus deterministic presentation fixture only. '
         'OS service execution is stubbed, including palette upload and cache-clean cost. '
         'No effects, music, hardware timing, display overlap or whole-demo FPS claim.')


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + '\n')


def execute(command, log, env=None, cwd=None):
    with log.open('w') as stream:
        subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT,
                       cwd=cwd, env=env, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--baseline', type=Path, required=True, help='Read-only SecondReality repository')
    parser.add_argument('--candidate', type=Path, required=True, help='Read-only replacement Graphics.cpp')
    parser.add_argument('--qsim-source', type=Path, required=True, help='Stock SDK tools/qsim source')
    parser.add_argument('--output', type=Path, required=True, help='New private output directory')
    parser.add_argument('--cross', default='riscv64-elf-', help='Native RV32-capable GCC prefix')
    parser.add_argument('--jobs', type=int, default=2)
    args = parser.parse_args()
    require(args.jobs > 0, '--jobs must be positive')
    for name in ('baseline', 'candidate', 'qsim_source', 'output'):
        setattr(args, name, getattr(args, name).resolve())
    require(sha(args.qsim_source / 'env.c') == ENV_BEFORE,
            'qsim env.c differs from the reviewed semantic-patch preimage')
    for source in (args.baseline, args.qsim_source):
        require(not args.output.is_relative_to(source), '--output must be outside source trees')
    args.output.mkdir(parents=True, exist_ok=False)
    manifest = {}
    originals = {}

    def copy(source, target, identity):
        data = source.read_bytes()
        digest = hashlib.sha256(data).hexdigest()
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        shutil.copymode(source, target)
        manifest[identity] = digest
        originals[str(source)] = digest

    common = args.output / 'inputs'
    copy(Path(__file__).resolve(), args.output / 'secondreality_benchmark.py',
         'fixture/secondreality_benchmark.py')
    for source in sorted((args.baseline / 'src/sdk').rglob('*')):
        if source.is_file():
            rel = source.relative_to(args.baseline)
            copy(source, common / rel, 'baseline/' + str(rel))
    engine = args.baseline / 'src/secondreality'
    for source in sorted(engine.rglob('*')):
        if source.is_file() and source.suffix in ('.h', '.hpp'):
            rel = source.relative_to(args.baseline)
            copy(source, common / rel, 'baseline/' + str(rel))
    fixture = HERE / 'secondreality_bench.cpp'
    copy(fixture, common / 'src/presentation-bench/main.cpp', 'fixture/secondreality_bench.cpp')
    shutil.copy2(fixture, args.output / fixture.name)
    (common / 'src/presentation-bench/Makefile').write_text(MAKEFILE)
    manifest['generated/Makefile'] = hashlib.sha256(MAKEFILE.encode()).hexdigest()
    qsim = args.output / 'qsim'
    for source in sorted(args.qsim_source.rglob('*')):
        rel = source.relative_to(args.qsim_source)
        if (source.is_file() and not any(part in ('.git', '__pycache__', 'build') for part in rel.parts)
                and source.name != 'qsim' and source.suffix not in ('.o', '.d', '.pyc', '.log')):
            copy(source, qsim / rel, 'qsim/' + str(rel))
    patch = HERE / 'secondreality_qsim.patch'
    copy(patch, args.output / 'secondreality_qsim.patch', 'fixture/secondreality_qsim.patch')
    execute(['patch', '-p1', '--batch', '--forward', '-i', str(args.output / patch.name)],
            args.output / 'qsim-patch.log', cwd=qsim)
    require(sha(qsim / 'env.c') == ENV_AFTER, 'Patched qsim differs from reviewed observer')
    execute(['make', '-j' + str(args.jobs), 'qsim'], args.output / 'qsim-build.log', cwd=qsim)
    for label in ('baseline', 'candidate'):
        root = args.output / label
        shutil.copytree(common, root)
        source = engine / 'Graphics/Graphics.cpp' if label == 'baseline' else args.candidate
        copy(source, root / 'src/presentation-bench/Graphics.cpp', label + '/Graphics.cpp')
    write_json(args.output / 'source-manifest.json', manifest)

    def identity(tool):
        executable = Path(shutil.which(tool) or tool).resolve()
        return {'path': str(executable), 'sha256': sha(executable),
                'version': subprocess.check_output([tool, '--version'], text=True).splitlines()[0]}

    cc = args.cross + 'gcc'
    libgcc = Path(subprocess.check_output([cc, '-march=rv32imafc', '-mabi=ilp32f',
                                         '-print-libgcc-file-name'], text=True).strip())
    runtime = {
        'gcc': identity(cc), 'gxx': identity(args.cross + 'g++'),
        'host_cc': identity(os.environ.get('CC', 'cc')),
        'libgcc': {'path': str(libgcc.resolve()), 'sha256': sha(libgcc)},
        'sdk_libc_sha256': sha(common / 'src/sdk/musl/lib/libc.a'),
        'sdk_libm_sha256': sha(common / 'src/sdk/musl/lib/libm.a'),
        'qsim_sha256': sha(qsim / 'qsim'), 'qsim_env_before': ENV_BEFORE,
        'qsim_env_after': ENV_AFTER, 'source_date_epoch': EPOCH,
        'sdk_defaults': 'O2; function/loop alignment 64; rv32imafc / ilp32f; no LTO override',
        'scope': SCOPE,
        'semantic_patch': 'Single-entry palette service 5, framebuffer CLEAN service 9, '
                          'CPU-only flip observation using existing frame recorder. No CPU timing-model edit.',
    }
    write_json(args.output / 'runtime.json', runtime)

    def build_and_run(label):
        root = args.output / label
        work = root / 'src/presentation-bench'
        elf = root / '.obj/presentation-bench/app.elf'
        build = ['make', '-C', str(work), '-j' + str(args.jobs), 'USE_SDK_CONTAINER=0',
                 'CROSS=' + args.cross, str(elf)]
        execute(build, root / 'build.log', env=dict(os.environ, SOURCE_DATE_EPOCH=EPOCH))
        out = root / 'run'
        command = [str(qsim / 'qsim'), str(elf), '--out', str(out), '--profile', '--mem', 'strict',
                   '--frames', '96', '--ppm-every', '1', '--max-insns', '1e9']
        execute(command, root / 'run.log')
        write_json(root / 'commands.json', {'build': build, 'run': command, 'elf_sha256': sha(elf)})
        rows = list(csv.DictReader((out / 'frames.csv').open()))
        summary = json.loads((out / 'summary.json').read_text())
        require(len(rows) == 96 and summary['frames'] == 96, label + ': expected exactly 96 frames')
        require(summary['status'] == 'limit' and summary['stop_reason'] == 'frame limit',
                label + ': stopped unexpectedly')
        require(summary['kernel_flips'] == 96 and summary['virtual_clock']['advances'] == 0,
                label + ': fixture unexpectedly depends on OS pacing')
        require(summary['totals']['gpu_cmd_words'] == 0 and summary['env']['sysreg_reads'] == 0,
                label + ': fixture unexpectedly submits GPU work')
        require(summary['memory_coherency']['hazards'] == 0 and summary['env']['unmapped_mmio'] == 0,
                label + ': memory or MMIO failure')
        ppms = sorted((out / 'ppm').glob('*.ppm'))
        require(len(ppms) == 96, label + ': incomplete full-frame PPM capture')
        return rows, summary, ppms

    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        a, b = list(pool.map(build_and_run, ('baseline', 'candidate')))
    for index, (ra, rb) in enumerate(zip(a[0], b[0])):
        for field in ('frame', 'buffer', 'hash_px', 'hash_z', 'hash_pal'):
            require(ra[field] == rb[field], f'Frame {index}: {field} differs')
        require(a[2][index].read_bytes() == b[2][index].read_bytes(), f'Frame {index}: PPM bytes differ')
    comparisons = []
    for mode, name in enumerate(('320x200', '320x400', '640x350')):
        indices = [i for i in range(6, 96) if i % 3 == mode]
        cycles = [sum(int(run[0][i]['est_cycles']) for i in indices) / len(indices) for run in (a, b)]
        insns = [sum(int(run[0][i]['insns']) for i in indices) / len(indices) for run in (a, b)]
        comparisons.append({'mode': name, 'frames': len(indices), 'cycles': cycles,
                            'instructions': insns, 'estimated_change_percent': 100 * (cycles[1] / cycles[0] - 1)})
    require(all(sha(Path(path)) == expected for path, expected in originals.items()),
            'An original input changed during this run')
    result = {'passed': True, 'frames_exact': 96, 'full_ppm_bytes_exact': True,
              'warmup_frames_excluded_from_timing': 6, 'comparisons': comparisons, 'scope': SCOPE,
              'source_manifest_sha256': sha(args.output / 'source-manifest.json'),
              'runtime_sha256': sha(args.output / 'runtime.json'), 'qsim_sha256': runtime['qsim_sha256'],
              'palette_calls': [a[1]['palette_sets'], b[1]['palette_sets']],
              'inputs_unchanged': True, 'ppm_sha256': {f.name: sha(f) for f in a[2]}}
    write_json(args.output / 'result.json', result)
    print(json.dumps({key: value for key, value in result.items() if key != 'ppm_sha256'}, indent=2))


if __name__ == '__main__':
    main()
