#!/usr/bin/env python3
"""Private Hexen real-IWAD model fixture; never installs or writes source/card."""
import argparse, concurrent.futures, csv, hashlib, json, subprocess
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('--fixture',type=Path,required=True,help='Private fixture directory containing pinned qsim/qsim and inputs/hexen.app + HEXEN.WAD');p.add_argument('--out',type=Path,required=True,help='Parent directory for new label');p.add_argument('--mode',choices=['demos','warps'],default='demos');p.add_argument('elf',type=Path);p.add_argument('label');p.add_argument('--frames',type=int,default=240);p.add_argument('--demos',default=None,help='Comma-separated demo names or warp map numbers');p.add_argument('--mem',choices=['flat','lint','strict'],default='flat');p.add_argument('--software',action='store_true');p.add_argument('--max-insns',default='4e9');a=p.parse_args()
root=a.fixture.resolve();elf=a.elf.resolve();qsim=root/'qsim/qsim'
out=a.out.resolve()/a.label;out.mkdir(parents=True,exist_ok=False)
sha=lambda f:hashlib.sha256(f.read_bytes()).hexdigest()
def run(demo):
 dest=out/demo
 selection=('-timedemo '+demo) if a.mode=='demos' else ('-warp '+demo.removeprefix('warp')+' -skill 3')
 args=f'-iwad HEXEN.WAD {selection} -nosound -noautoload -config Hexen.cfg -extraconfig Hexen.cfg -saveprefix Hexen'+(' -nogpu' if a.software else '')
 command=[str(qsim),str(elf),'--app',str(root/'inputs/hexen.app'),'--data-dir',str(root/'inputs'),'--out',str(dest),'--args',args,'--frames',str(a.frames),'--profile','--ppm-every','1','--max-insns',a.max_insns,'--gpu-sched','eager','--mem',a.mem]
 if a.mem=='strict':command+=['--check-strict-invariant']
 with (out/(demo+'.log')).open('w') as f:completed=subprocess.run(command,stdout=f,stderr=subprocess.STDOUT,timeout=180)
 summary=json.loads((dest/'summary.json').read_text());rows=list(csv.DictReader((dest/'frames.csv').open()))
 steady=rows[60:];details={'demo':demo,'command':command,'process_exit':completed.returncode,'status':summary['status'],'stop_reason':summary['stop_reason'],'frames':len(rows),'steady_first':60,'cpu_modeled_cycles_per_frame':sum(int(r['est_cycles']) for r in steady)/len(steady) if steady else None,'instructions_per_frame':sum(int(r['insns']) for r in steady)/len(steady) if steady else None,'first_last_game_tics':[rows[60]['host_framecount'],rows[-1]['host_framecount']] if steady else [],'hazards':sum(int(r['mem_hazards']) for r in rows),'unmapped_mmio':summary['env']['unmapped_mmio'],'ring_overflows':summary['gpu_sync']['ring_overflows'],'gpu_words':summary['totals']['gpu_cmd_words'],'oracle':summary['oracle']}
 details['passed']=completed.returncode==0 and len(rows)==a.frames and summary['stop_reason']=='frame limit' and details['unmapped_mmio']==details['ring_overflows']==details['hazards']==0
 (dest/'result.json').write_text(json.dumps(details,indent=2)+'\n');print(json.dumps(details),flush=True);return details
with concurrent.futures.ThreadPoolExecutor(max_workers=3) as executor:reports=list(executor.map(run,(a.demos or ('demo1,demo2,demo3' if a.mode=='demos' else 'warp1,warp8')).split(',')))
report={'passed':all(r['passed'] for r in reports),'elf_sha256':sha(elf),'qsim_sha256':sha(qsim),'wad_sha256':sha(root/'inputs/HEXEN.WAD'),'mode':a.mode,'demos':reports,'limits':'Real Hexen IWAD gameplay; warp mode retains normal precaching and game timing, demo mode uses built-in timedemo under scalar RV32/OS25 model. CPU cycles are estimates, hardware display/palette/service/audio execution timing is not modeled. Audio disabled. CPU flips use existing instant-vblank frame observer and firmware-equivalent framebuffer clean. No physical FPS claim.'}
(out/'result.json').write_text(json.dumps(report,indent=2)+'\n')

raise SystemExit(0 if report['passed'] else 1)
