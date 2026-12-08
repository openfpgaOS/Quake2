#!/usr/bin/env python3
"""Run a fixed real-input Hexen help/resize/map-warp scenario in private qsim.

Requires the observer patched with input_qsim.patch. Keys use the production
USB HID input service; no game memory or renderer state is altered directly.
"""
import argparse
import csv
import hashlib
import json
import os
import subprocess
from pathlib import Path


def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--qsim',type=Path,required=True)
    p.add_argument('--elf',type=Path,required=True)
    p.add_argument('--inputs',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--mem',choices=['strict','flat'],default='strict')
    p.add_argument('--frames',type=int,default=760)
    p.add_argument('--fog',action='store_true',help='also visit fog map08 and return; use --frames1160')
    p.add_argument('--schedule',choices=['eager','lazy','drain'],default='eager')
    a=p.parse_args();a.out.mkdir(parents=True,exist_ok=False)
    nm=subprocess.check_output(['riscv64-elf-nm','-n',str(a.elf)],text=True)
    symbols={r.split()[2]:r.split()[0] for r in nm.splitlines() if len(r.split())==3}
    keys=[(60,0x3a),(80,0x29),(100,0x2d),(110,0x2d),(130,0x3a),(150,0x29)]
    warps=[(180,'visit02'),(380,'visit03'),(580,'visit01')]
    if a.fog:warps += [(780,'visit08'),(980,'visit01')]
    for frame,text in warps:
        for i,c in enumerate(text):
            usage=ord(c)-ord('a')+4 if c.isalpha() else 0x27 if c=='0' else 0x1e+int(c)-1
            keys.append((frame+3*i,usage))
    env={**os.environ,'HEXEN_TEST_KEYS':','.join(f'{f}:{k}' for f,k in keys),
         'HEXEN_TEST_STATE_LOG':str((a.out/'state.csv').resolve()),
         'HEXEN_TEST_STATE_ADDRS':','.join(symbols[n] for n in ['gamemap','InfoType','screenblocks','precache']),
         'HEXEN_TEST_CMAP_ADDRS':','.join(symbols[n] for n in ['colormaps','_gpu_palookup_storage','gpu_colormap_rows'])}
    args='-iwad HEXEN.WAD -warp 1 -skill 1 -nosound -noautoload -config Hexen.cfg -extraconfig Hexen.cfg -saveprefix Hexen'
    cmd=[str(a.qsim.resolve()),str(a.elf.resolve()),'--app',str((a.inputs/'hexen.app').resolve()),
         '--data-dir',str(a.inputs.resolve()),'--out',str(a.out/'run'),'--args',args,
         '--frames',str(a.frames),'--profile','--ppm-every','10','--max-insns','12e9',
         '--gpu-sched',a.schedule,'--mem',a.mem]
    if a.mem=='strict':cmd+=['--check-strict-invariant']
    with (a.out/'run.log').open('w') as log:
        run=subprocess.run(cmd,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=300)
    summary=json.loads((a.out/'run/summary.json').read_text())
    rows=list(csv.DictReader((a.out/'state.csv').open()))
    frames=list(csv.DictReader((a.out/'run/frames.csv').open()))
    states={k:sorted({int(r[k]) for r in rows}) for k in ['map','info','blocks','precache']}
    report={'returncode':run.returncode,'stop_reason':summary['stop_reason'],'frames':len(frames),
            'states':states,'hazards':sum(int(r['mem_hazards']) for r in frames),
            'unmapped_mmio':summary['env']['unmapped_mmio'],'ring_overflows':summary['gpu_sync']['ring_overflows'],
            'command':cmd,'test_env':{k:v for k,v in env.items() if k.startswith('HEXEN_TEST_')},
            'pins':{str(p.resolve()):sha(p) for p in [a.qsim,a.elf,a.inputs/'HEXEN.WAD',Path(__file__)]},
            'limits':'Synthetic input under scalar RV32/OS25 model; no physical boot/FPS claim. Hub-save services may limit warp coverage.'}
    if rows and 'palette_equal' in rows[0]:
        report['palette_mismatch_frames']=[int(r['frame']) for r in rows
            if int(r['colormap_rows']) and r['palette_equal']!='1']
        report['colormap_hashes_by_map']={str(m):sorted({r['cpu_colormap_hash'] for r in rows
            if int(r['map'])==m and int(r['colormap_rows'])}) for m in states['map']}
    (a.out/'result.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report))


if __name__=='__main__':main()
