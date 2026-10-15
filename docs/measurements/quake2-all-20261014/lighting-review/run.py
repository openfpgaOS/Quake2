#!/usr/bin/env python3
"""Compare full/sampled lightmap bytes using actual RV32 release arithmetic."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--repo', type=Path, required=True)
p.add_argument('--qsim-source', type=Path, required=True)
p.add_argument('--out', type=Path, required=True)
a = p.parse_args()
repo = a.repo.resolve()
qsim = a.qsim_source.resolve()
out = a.out.resolve()
out.mkdir(parents=True, exist_ok=False)
here = Path(__file__).resolve().parent
sdk = repo / 'src/sdk'
game = repo / 'src/quake2'
commands = []

def run(command):
    commands.append(command)
    subprocess.run(command, check=True)

flags = ['riscv64-elf-gcc', '-march=rv32imafc', '-mabi=ilp32f', '-O3',
         '-flto=auto', '-nostdinc', '-I'+str(sdk/'include'),
         '-isystem', str(sdk/'musl/include'), '-I'+str(game),
         '-I'+str(game/'src/common/header'),
         '-I'+str(game/'src/client/refresh/gl1/glad-gles1/include'),
         '-I'+str(repo/'tools/tests'), '-DYQ2_OPENFPGA=1', '-DYQ2_GL1_GLES=1',
         '-DYQ2OSTYPE="test"', '-DYQ2ARCH="rv32"', '-std=gnu11', '-fcommon',
         '-fno-strict-aliasing', '-fwrapv', '-ffast-math', '-fno-math-errno',
         '-fno-trapping-math', '-fsingle-precision-constant',
         '-ffunction-sections', '-fdata-sections', '-include',
         str(game/'src/common/header/of_mathf.h')]
elf = out/'oracle.elf'
run(flags+['-nostdlib', '-static', '-Wl,--gc-sections',
           '-Wl,--no-warn-rwx-segments', '-Wl,-e,review_test_main',
           '-T', str(sdk/'app.ld'), str(here/'oracle.c'),
           '-L'+str(sdk/'musl/lib'), '-Wl,--start-group', '-lc', '-lm',
           '-lgcc', '-Wl,--end-group', '-o', str(elf)])
units = [qsim/(u+'.c') for u in ['cpu', 'fpu', 'cache', 'prof', 'qelf', 'lint']]
runner = out/'runner'
run(['cc', '-O2', '-march=native', '-fno-strict-aliasing', '-ffp-contract=off',
     '-fno-fast-math', '-I'+str(qsim), str(here/'runner.c'),
     *map(str, units), '-lm', '-o', str(runner)])
command = [str(runner), str(elf)]
commands.append(command)
result = subprocess.run(command, text=True, capture_output=True)
print(result.stdout, end='')
pins = [here/'run.py', here/'oracle.c', here/'runner.c', elf, runner,
        repo/'tools/tests/quake2_lightmap_history_test.c',
        game/'src/client/refresh/gl1/gl1_light.c',
        game/'src/client/refresh/gl1/gl1_surf.c', sdk/'musl/lib/libc.a',
        *units, *qsim.glob('*.h')]
receipt = dict(passed=result.returncode == 0, commands=commands,
    result=json.loads(result.stdout),
    source_sha256={str(f):hashlib.sha256(f.read_bytes()).hexdigest() for f in pins},
    limits=['Compares sampled RGBA bytes and untouched output sentinel bytes, not FP exception flags.',
            '6000 cases across all five RV32 rounding modes; qsim arithmetic, not physical FPU.',
            'Full three-copy history and backend RGB565 uploads are covered separately by host sanitizer tests.'])
(out/'result.json').write_text(json.dumps(receipt, indent=2)+'\n')
raise SystemExit(result.returncode)
