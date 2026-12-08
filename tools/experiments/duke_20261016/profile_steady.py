#!/usr/bin/env python3
"""Subtract a validated same-ELF frame prefix from exclusive model profiles."""
import argparse
import csv
import json
from pathlib import Path


def table(path, delimiter=','):
    with path.open() as stream:
        return list(csv.DictReader(stream, delimiter=delimiter))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('full', type=Path)
    parser.add_argument('prefix', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    full_receipt = json.loads((args.full.parent / 'result.json').read_text())
    prefix_receipt = json.loads((args.prefix.parent / 'result.json').read_text())
    assert full_receipt['elf_sha256'] == prefix_receipt['elf_sha256']
    assert full_receipt['qsim_sha256'] == prefix_receipt['qsim_sha256']
    frames = table(args.full / 'frames.csv')
    prefix_frames = table(args.prefix / 'frames.csv')
    assert frames[:len(prefix_frames)] == prefix_frames
    steady = frames[len(prefix_frames):]
    assert steady
    first = {(row['kind'], row['addr'], row['function']): row
             for row in table(args.prefix / 'profile.tsv', '\t')}
    entries = []
    for row in table(args.full / 'profile.tsv', '\t'):
        old = first.get((row['kind'], row['addr'], row['function']), {})
        delta = {key: int(row[key]) - int(old.get(key, 0))
                 for key in ['self_cycles', 'self_insns', 'calls', 'tailcalls']}
        assert all(value >= 0 for value in delta.values())
        if delta['self_cycles']:
            entries.append(dict(function=row['function'], kind=row['kind'], address=row['addr'],
                                exclusive_cycles=delta['self_cycles'],
                                exclusive_instructions=delta['self_insns'],
                                calls=delta['calls'], tailcalls=delta['tailcalls']))
    total = sum(row['exclusive_cycles'] for row in entries)
    assert total == sum(int(row['est_cycles']) for row in steady)
    for row in entries:
        row['percent'] = 100 * row['exclusive_cycles'] / total
        row['cycles_per_frame'] = row['exclusive_cycles'] / len(steady)
    entries.sort(key=lambda row: row['exclusive_cycles'], reverse=True)
    result = dict(frames=[len(prefix_frames), len(frames) - 1],
                  elf_sha256=full_receipt['elf_sha256'],
                  qsim_sha256=full_receipt['qsim_sha256'],
                  exclusive_cycles_per_frame=total / len(steady), prefix_exact=True,
                  exclusive_sum_equals_frame_cycle_sum=True, top=entries,
                  scope='Same-ELF full-run minus exact frame prefix; exclusive modeled CPU '
                        'cycles only, not inclusive attribution or physical hardware FPS.')
    args.out.write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(dict(result, top=entries[:12]), indent=2))


if __name__ == '__main__':
    main()
