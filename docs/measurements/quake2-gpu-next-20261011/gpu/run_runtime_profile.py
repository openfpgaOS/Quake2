#!/usr/bin/env python3
"""Add passive host observations to the already compiled selected-core model."""
from pathlib import Path
import concurrent.futures, hashlib, json, re, subprocess

ROOT = Path(__file__).resolve().parent

def clean(s):
    # Final stderr diagnostic may interleave a buffered Verilog stdout line.
    return re.sub(r'rtl cycles=\d+\n?', '', s)

def one(frame):
    stem = ROOT / f'frame_{frame:05}'
    out = ROOT / f'profile_{frame:05}'
    cmd = [str(ROOT/'runtime-replay'), '+fast_tex=1', '+tagged_tex=1', '+memory_traffic=0',
           str(stem.with_suffix('.vec')), str(out.with_suffix('.bin'))]
    with out.with_suffix('.log').open('w') as log:
        subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=360)
    assert stem.with_suffix('.bin').read_bytes() == out.with_suffix('.bin').read_bytes()
    original = clean(stem.with_suffix('.log').read_text())
    current = clean(out.with_suffix('.log').read_text())
    for prefix in ['RESULT', 'ARBITER', 'TEXTURE', 'CRITICAL_MAIN', 'CRITICAL_DRV',
                   'CRITICAL_FRAG', 'CRITICAL_DRAIN', 'CRITICAL_PSS']:
        assert re.findall('^'+prefix+r' .+$', original, re.M) == re.findall('^'+prefix+r' .+$', current, re.M), prefix
    critical = {name: {int(k): int(v) for k, v in re.findall('^CRITICAL_'+name+r' (\d+) (\d+)$', current, re.M)}
                for name in ['MAIN', 'DRV', 'PSS', 'FRAG', 'DRAIN', 'SPAN']}
    result = dict(frame=frame, command=cmd, output_and_existing_counters_exact=True,
        runtime={k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', re.search('^RUNTIME (.+)$', current, re.M).group(1))},
        tables={name: {int(k): int(v) for k, v in re.findall('^RUNTIME_'+name+r' (\d+) (\d+)$', current, re.M)}
                for name in ['BARRIER', 'WORKER', 'CACHE', 'NODEPTH_BLEND']},
        critical=critical)
    assert sum(result['tables']['BARRIER'].values()) == critical['FRAG'][4]
    assert sum(critical['MAIN'].values()) == result['runtime']['cycles']
    assert result['runtime']['cache_misses'] == result['runtime']['read_misses'] + result['runtime']['write_misses']
    out.with_suffix('.json').write_text(json.dumps(result, indent=2)+'\n')
    print(frame, result['runtime'], flush=True)
    return result

if __name__ == '__main__':
    subprocess.run(json.loads((ROOT/'runtime-build-command.json').read_text()), check=True)
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        rows = list(pool.map(one, [20, 80, 180, 300]))
    result = dict(passed=True, frames=rows,
        executable_sha256=hashlib.sha256((ROOT/'runtime-replay').read_bytes()).hexdigest(),
        instrumentation='Passive C++ reads only; original compiled RTL archive unchanged. All output bytes and prior counters exact.')
    (ROOT/'runtime-results.json').write_text(json.dumps(result, indent=2)+'\n')
