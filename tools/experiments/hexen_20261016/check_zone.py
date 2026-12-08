#!/usr/bin/env python3
"""Compare exact zone accounting with the original allocator under sanitizers."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source-root', type=Path, required=True,
                        help='Read-only Doom repository for shared headers')
    parser.add_argument('--baseline', type=Path, required=True)
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=False)
    fixture = Path(__file__).with_name('zone_fixture.c').resolve()
    results = []
    for label, source in [('baseline', args.baseline), ('candidate', args.candidate)]:
        binary = args.out.resolve() / label
        command = ['cc', '-std=gnu11', '-DOF_PC', '-DOF_DOOM', '-O2', '-g',
                   '-fsanitize=address,undefined', '-no-pie', '-ffunction-sections',
                   '-fdata-sections', '-Wl,--gc-sections',
                   '-DZONE_SOURCE="' + str(source.resolve()) + '"']
        command += ['-I' + str(args.source_root.resolve() / name) for name in
                    ['src/sdk/include', 'src/doom/shim', 'src/doom/cdoom', 'src/doom/cdoom/doom']]
        command += [str(fixture), '-o', str(binary)]
        subprocess.run(command, check=True)
        run = subprocess.run([str(binary)], text=True, capture_output=True, timeout=30,
                             env=dict(os.environ, UBSAN_OPTIONS='halt_on_error=1',
                                      ASAN_OPTIONS='detect_leaks=0'))
        (args.out / (label + '.log')).write_text(run.stdout + run.stderr)
        results.append(dict(label=label, command=command, returncode=run.returncode,
                            stdout=run.stdout, source_sha256=sha(source)))
    passed = all(row['returncode'] == 0 for row in results)
    passed = passed and results[0]['stdout'] == results[1]['stdout']
    report = dict(passed=passed, results=results, fixture_sha256=sha(fixture),
                  scope='Actual allocator source: original block-list sum checked after every step; '
                        'matching old/new allocation/tag/free/error trace; host ASan/UBSan, not target timing')
    (args.out / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))
    return 0 if passed else 1


if __name__ == '__main__':
    raise SystemExit(main())
