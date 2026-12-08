#!/usr/bin/env python3
"""Require complete Quake qsim equivalence without reference-race exclusions."""
import argparse
import csv
import hashlib
import json
from pathlib import Path

WORKLOADS = ('demo1', 'demo2', 'demo3', 'fx2', 'play1')
MODES = ('eager-lint', 'lazy-lint', 'eager-strict', 'lazy-strict', 'eager-seed')
FIELDS = ('frame', 'host_framecount', 'hash_px', 'hash_z', 'hash_pal')


def check(root):
    runs = {}
    receipt = {'passed': True, 'reference_race_exclusions': 0, 'runs': {}}
    for side in ('A', 'B'):
        for workload in WORKLOADS:
            for mode in MODES:
                key = f'{side}/{workload}.{mode}'
                directory = root / key
                summary = json.loads((directory / 'summary.json').read_text())
                raw = (directory / 'frames.csv').read_bytes()
                rows = list(csv.DictReader(raw.decode().splitlines()))
                assert len(rows) == summary['frames'] and rows, key
                assert summary['status'] in ('timedemo_complete', 'workload_complete'), (key, summary['status'])
                assert summary['memory_coherency']['hazards'] == 0, key
                assert summary['gpu_sync']['ring_overflows'] == 0, key
                assert summary['gpu_sync']['queued_words_at_end'] == 0, key
                runs[key] = (summary, rows)
                receipt['runs'][key] = {
                    'elf_sha256': summary['elf_sha256'], 'frames': len(rows),
                    'oracle': summary['oracle'], 'actual_hazards': 0,
                    'advisory_hazards': summary['memory_coherency']['hazards_worst_case'],
                    'frames_csv_sha256': hashlib.sha256(raw).hexdigest(),
                    'summary_sha256': hashlib.sha256((directory / 'summary.json').read_bytes()).hexdigest(),
                }
    comparisons = []
    for workload in WORKLOADS:
        for mode in MODES:
            comparisons.append((f'A/{workload}.{mode}', f'B/{workload}.{mode}'))
        for side in ('A', 'B'):
            for mode in MODES[1:]:
                comparisons.append((f'{side}/{workload}.eager-lint', f'{side}/{workload}.{mode}'))
    for left, right in comparisons:
        a, rows_a = runs[left]
        b, rows_b = runs[right]
        assert a['status'] == b['status'] and a['window'] == b['window'], (left, right)
        assert a['heap_size'] == b['heap_size'] and a['parity'] == b['parity'], (left, right)
        assert len(rows_a) == len(rows_b), (left, right)
        for index, (ra, rb) in enumerate(zip(rows_a, rows_b)):
            assert all(ra[k] == rb[k] for k in FIELDS), (left, right, index)
    receipt['pair_comparisons'] = len(comparisons)
    receipt['paired_frames'] = sum(len(runs[f'A/{w}.{m}'][1]) for w in WORKLOADS for m in MODES)
    return receipt


def main():
    if not __debug__:
        raise RuntimeError('Run this validation without Python -O.')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('gate', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    result = check(args.gate)
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print(f"PASS: {result['paired_frames']} paired frames; 65 comparisons; no race exclusions")


if __name__ == '__main__':
    main()
