#!/usr/bin/env python3
"""Run pinned Duke3D demos with the private OS25 model and real local GRP."""
import argparse
import concurrent.futures
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('elf', type=Path)
    parser.add_argument('label')
    parser.add_argument('--fixture', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--frames', type=int, default=360)
    parser.add_argument('--demos', default='demo1,demo2,demo3')
    parser.add_argument('--mem', choices=['flat', 'lint', 'strict'], default='strict')
    parser.add_argument('--gpu-sched', choices=['eager', 'lazy'], default='eager')
    parser.add_argument('--max-insns', default='4e9')
    args = parser.parse_args()
    root = args.fixture.resolve()
    elf = args.elf.resolve()
    qsim = root / 'qsim/qsim'
    out = args.out.resolve() / args.label
    out.mkdir(parents=True, exist_ok=False)
    demos = args.demos.split(',')
    assert all(demo in ['demo1', 'demo2', 'demo3'] for demo in demos)

    def run(demo):
        dest = out / demo
        command = [str(qsim), str(elf), '--app', str(root / 'inputs/duke3d.app'),
                   '--data-dir', str(root / 'inputs'), '--out', str(dest),
                   '--args', f'-d{demo.upper()}.DMO -ns -nm',
                   '--frames', str(args.frames), '--profile', '--ppm-every', '1',
                   '--max-insns', args.max_insns, '--gpu-sched', args.gpu_sched,
                   '--mem', args.mem]
        if args.mem == 'strict':
            command += ['--check-strict-invariant']
        log = out / (demo + '.log')
        with log.open('w') as stream:
            completed = subprocess.run(
                command, stdout=stream, stderr=subprocess.STDOUT, timeout=180,
                env=dict(os.environ, QSIM_DUKE_DEMO=demo.upper() + '.DMO'))
        observed = [dict(zip(['frame', 'recstat', 'reccnt', 'lockclock'], map(int, row)))
                    for row in re.findall(
                        r'DUKE_FRAME (\d+) recstat=(\d+) reccnt=(\d+) lockclock=(\d+)',
                        log.read_text())]
        (dest / 'observer.json').write_text(json.dumps(observed, indent=2) + '\n')
        summary = json.loads((dest / 'summary.json').read_text())
        rows = list(csv.DictReader((dest / 'frames.csv').open()))
        steady = rows[120:]
        details = dict(
            demo=demo, command=command, process_exit=completed.returncode,
            status=summary['status'], stop_reason=summary['stop_reason'],
            frames=len(rows), steady_first=120,
            cpu_modeled_cycles_per_frame=(sum(int(r['est_cycles']) for r in steady)
                                          / len(steady)) if steady else None,
            instructions_per_frame=(sum(int(r['insns']) for r in steady)
                                    / len(steady)) if steady else None,
            first_last_game_tics=[steady[0]['host_framecount'], steady[-1]['host_framecount']]
                                if steady else [],
            hazards=sum(int(r['mem_hazards']) for r in rows),
            unmapped_mmio=summary['env']['unmapped_mmio'],
            ring_overflows=summary['gpu_sync']['ring_overflows'],
            gpu_words=summary['totals']['gpu_cmd_words'], oracle=summary['oracle'])
        details['active_demo_frames'] = sum(r['recstat'] == 2 and r['lockclock'] > 0
                                           for r in observed)
        details['passed'] = (
            completed.returncode == 0 and len(rows) == len(observed) == args.frames
            and summary['stop_reason'] == 'frame limit'
            and all(r['recstat'] == 2 and r['lockclock'] > 0 for r in observed[120:])
            and details['unmapped_mmio'] == details['ring_overflows'] == details['hazards'] == 0)
        (dest / 'result.json').write_text(json.dumps(details, indent=2) + '\n')
        print(json.dumps(details), flush=True)
        return details

    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as executor:
        reports = list(executor.map(run, demos))
    report = dict(
        passed=all(r['passed'] for r in reports), elf_sha256=sha(elf),
        qsim_sha256=sha(qsim), grp_sha256=sha(root / 'inputs/duke3d.grp'), demos=reports,
        limits='Test-only data seeding selects recorded demo and disables sound because Pocket '
               'main omits commandline parsing. Gameplay clock quantum is8333us per repeated '
               'read, independent of CPU speed; startup200ms. Scalar RV32/OS25 CPU estimate; '
               'OS service, real display/palette/MMIO and audio timing excluded. No physical FPS claim.')
    (out / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
