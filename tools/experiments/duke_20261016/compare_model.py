#!/usr/bin/env python3
"""Compare complete Duke model frames, gameplay progress, and steady CPU work."""
import argparse
import csv
import json
from pathlib import Path


EXACT_FIELDS = [
    'frame', 'host_framecount', 'buffer', 'gpu_cmd_words', 'gpu_pixels',
    'hash_px', 'hash_z', 'hash_pal', 'mem_hazards', 'gpu_barriers', 'gpu_wait_px',
]
SYNC_FIELDS = ['gpu_cmd_words', 'gpu_barriers', 'gpu_wait_px']


def read_json(path):
    return json.loads(path.read_text())


def compare_demo(baseline, candidate, demo, allow_sync):
    left, right = baseline / demo, candidate / demo
    first = read_json(left / 'result.json')
    second = read_json(right / 'result.json')
    with (left / 'frames.csv').open() as stream:
        first_frames = list(csv.DictReader(stream))
    with (right / 'frames.csv').open() as stream:
        second_frames = list(csv.DictReader(stream))
    fields = [key for key in EXACT_FIELDS if not allow_sync or key not in SYNC_FIELDS]
    mismatches = [
        (index, key, old[key], new[key])
        for index, (old, new) in enumerate(zip(first_frames, second_frames))
        for key in fields if old[key] != new[key]
    ]
    sync_changes = [
        (index, key, old[key], new[key])
        for index, (old, new) in enumerate(zip(first_frames, second_frames))
        for key in SYNC_FIELDS if old[key] != new[key]
    ] if allow_sync else []
    observer_exact = (left / 'observer.json').read_bytes() == (right / 'observer.json').read_bytes()
    first_images = sorted((left / 'ppm').glob('*.ppm'))
    second_images = sorted((right / 'ppm').glob('*.ppm'))
    complete = len(first_images) == len(second_images) == len(first_frames) == len(second_frames)
    pixels_exact = complete and all(old.read_bytes() == new.read_bytes()
                                    for old, new in zip(first_images, second_images))
    command_hashes_exact = complete and all(old['hash_cmd'] == new['hash_cmd']
                                            for old, new in zip(first_frames, second_frames))
    return dict(
        demo=demo, passed=first['passed'] and second['passed'] and not mismatches
                          and pixels_exact and observer_exact,
        baseline_cycles=first['cpu_modeled_cycles_per_frame'],
        candidate_cycles=second['cpu_modeled_cycles_per_frame'],
        percent_change=100 * (second['cpu_modeled_cycles_per_frame']
                              / first['cpu_modeled_cycles_per_frame'] - 1),
        full_frames_exact=pixels_exact, observer_exact=observer_exact, fields=fields,
        mismatch_count=len(mismatches), first_mismatches=mismatches[:10],
        command_hashes_exact=command_hashes_exact,
        hazards=[first['hazards'], second['hazards']],
        allowed_sync_change_count=len(sync_changes), first_sync_changes=sync_changes[:10])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runs', type=Path, required=True)
    parser.add_argument('--allow-sync', action='store_true',
                        help='Allow recorded command-word/barrier/wait changes only; '
                             'requires separate ordered-wire audit for a correctness fix.')
    parser.add_argument('baseline')
    parser.add_argument('candidate')
    args = parser.parse_args()
    root = args.runs.resolve()
    reports = [compare_demo(root / args.baseline, root / args.candidate, demo, args.allow_sync)
               for demo in ['demo1', 'demo2', 'demo3']]
    report = dict(
        passed=all(result['passed'] for result in reports),
        baseline=args.baseline, candidate=args.candidate, comparisons=reports,
        allow_sync=args.allow_sync,
        scope='Scalar OS25 CPU estimate; full functional frames/palette/game-tic/work fields. '
              'Raw packet hash may differ with relocation or explicitly allowed sync changes; '
              'no exact ordered-wire claim without a separate audit.')
    path = root / (args.candidate + '-vs-' + args.baseline + '.json')
    path.write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
