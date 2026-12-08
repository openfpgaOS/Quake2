#!/usr/bin/env python3
"""Compare Duke compact draw records while auditing added synchronization.

Input is the pinned model's OS25_COMMAND_TRACE format. This does not normalize
draw parameters, record order, frame boundaries, or non-draw state. Optional
address relocation is limited to three startup-probe words and pinned symbols.
Packet grouping and strictly consecutive fence/flip tokens are removed. Full
images must still be checked separately, across GPU schedules.
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import struct
import subprocess


def read_trace(path):
    data = path.read_bytes()
    offset = 0
    rows = []
    while offset < len(data):
        frame, header = struct.unpack_from('<QI', data, offset)
        offset += 12
        count = header & 0x1fff
        payload = struct.unpack_from('<' + 'I' * count, data, offset)
        offset += 4 * count
        rows.append((frame, header, payload))
    assert offset == len(data)
    return data, rows


def normalized_records(rows):
    records, tokens = [], []
    for frame, header, payload in rows:
        opcode = header >> 24
        if opcode == 0x02:
            assert header == 0x02000001
            tokens.append(payload[0])
        elif opcode == 0x42:
            assert header == 0x42000002
            tokens.append(payload[1])
            records.append((frame, opcode, payload[0]))
        elif opcode in (0x48, 0x4c):
            assert header == (opcode << 24) | len(payload)
            count = payload[0] >> 28
            words = 7 if opcode == 0x48 else 5
            assert 1 <= count <= 4 and len(payload) == 4 + count * words
            surface = (payload[0] & 0x0fffffff,) + payload[1:4]
            for index in range(count):
                lane = payload[4 + index * words:4 + (index + 1) * words]
                records.append((frame, opcode, surface, lane))
        else:
            records.append((frame, header, payload))
    assert tokens == list(range(1, len(tokens) + 1)), 'Nonconsecutive fence/flip tokens'
    return records, tokens


def probe_symbols(elf):
    symbols = {}
    output = subprocess.check_output(['riscv64-elf-nm', '-S', str(elf)], text=True)
    for line in output.splitlines():
        fields = line.split()
        if len(fields) == 4 and fields[3] in ('gpu_probe_fb', 'gpu_probe_tex'):
            assert int(fields[1], 16) == 64
            symbols[fields[3]] = int(fields[0], 16)
    assert set(symbols) == {'gpu_probe_fb', 'gpu_probe_tex'}
    return symbols


def relocate_probe(rows, original, replacement):
    """Normalize only the three independently audited startup probe words."""
    changed = Counter()
    result = []
    for frame, header, payload in rows:
        payload = list(payload)
        if frame == 2 and header == 0x23000002:
            if payload[0] == original['gpu_probe_fb']:
                payload[0] = replacement['gpu_probe_fb']
                changed['set_fb_address'] += 1
        if frame == 2 and header == 0x4c000009:
            if payload[4:6] == [original['gpu_probe_fb'], original['gpu_probe_tex']]:
                payload[4:6] = [replacement['gpu_probe_fb'], replacement['gpu_probe_tex']]
                changed['column_fb_address'] += 1
                changed['column_tex_address'] += 1
        result.append((frame, header, tuple(payload)))
    assert changed == dict(set_fb_address=1, column_fb_address=1, column_tex_address=1)
    return result, dict(changed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--baseline-elf', type=Path)
    parser.add_argument('--candidate-elf', type=Path)
    args = parser.parse_args()
    assert bool(args.baseline_elf) == bool(args.candidate_elf)
    normalized, report = [], []
    relocation = None
    for index, path in enumerate((args.baseline, args.candidate)):
        data, rows = read_trace(path)
        if index == 1 and args.baseline_elf:
            before = probe_symbols(args.baseline_elf)
            after = probe_symbols(args.candidate_elf)
            rows, counts = relocate_probe(rows, after, before)
            relocation = dict(baseline=before, candidate=after, normalized_words=counts,
                              baseline_elf_sha256=hashlib.sha256(args.baseline_elf.read_bytes()).hexdigest(),
                              candidate_elf_sha256=hashlib.sha256(args.candidate_elf.read_bytes()).hexdigest())
        records, tokens = normalized_records(rows)
        normalized.append(records)
        report.append(dict(path=str(path), sha256=hashlib.sha256(data).hexdigest(),
                           commands=len(rows), words=sum(1 + len(p) for _, _, p in rows),
                           opcode_counts={hex(k): v for k, v in
                                          sorted(Counter(h >> 24 for _, h, _ in rows).items())},
                           normalized_records=len(records), consecutive_tokens=len(tokens)))
    passed = normalized[0] == normalized[1]
    output = dict(passed=passed, traces=report, startup_probe_relocation=relocation,
                  scope='Exact ordered draw records/state/frame boundaries; compact packet '
                        'grouping and audited consecutive sync/flip tokens excluded. '
                        'Optional address normalization is restricted to three startup '
                        'probe words and pinned ELF symbols. No geometry normalization. Separate full-image and '
                        'delayed-GPU schedule tests are required.')
    args.out.write_text(json.dumps(output, indent=2) + '\n')
    print(json.dumps(output, indent=2))
    return 0 if passed else 1


if __name__ == '__main__':
    raise SystemExit(main())
