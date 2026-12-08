from pathlib import Path
import subprocess,json,hashlib,concurrent.futures,csv
import argparse
parser=argparse.ArgumentParser();parser.add_argument('--work-dir',type=Path,required=True)
root=parser.parse_args().work_dir.resolve();qsim=root.parent/'qsim-doom/qsim';out=root/'alignment-demos';out.mkdir(exist_ok=True)
frames=240

def run(task):
 label,demo=task;elf=root/(label+'-obj')/'app.elf';dest=out/(label+'-'+demo)
 argv=f'-iwad doom2.wad -timedemo {demo} -nosound -noautoload -config doom.cfg -extraconfig extra.cfg'
 cmd=[str(qsim),str(elf),'--app',str(root/'inputs/doom.app'),'--data-dir',str(root/'inputs'),'--out',str(dest),'--args',argv,'--frames',str(frames),'--profile','--ppm-every','1','--max-insns','4e9','--gpu-sched','eager','--mem','flat']
 with (out/(label+'-'+demo+'.log')).open('w') as f:subprocess.run(cmd,stdout=f,stderr=subprocess.STDOUT,check=True,timeout=120)
 summary=json.loads((dest/'summary.json').read_text());assert summary['frames']==frames and summary['stop_reason']=='frame limit',summary
 assert summary['env']['unmapped_mmio']==0 and summary['gpu_sync']['ring_overflows']==0
 rows=list(csv.DictReader((dest/'frames.csv').open()));steady=rows[60:]
 result={'label':label,'demo':demo,'elf_sha256':hashlib.sha256(elf.read_bytes()).hexdigest(),'cycles_per_frame':sum(int(r['est_cycles']) for r in steady)/len(steady),'instructions_per_frame':sum(int(r['insns']) for r in steady)/len(steady),'frames':frames,'steady_start':60,'game_tics':[rows[60]['host_framecount'],rows[-1]['host_framecount']],'command':cmd}
 (dest/'result.json').write_text(json.dumps(result,indent=2)+'\n');return result
with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:results=list(pool.map(run,[(label,demo) for demo in ['demo1','demo2','demo3'] for label in ['baseline','align8']]))
reports=[]
for demo in ['demo1','demo2','demo3']:
 a=out/('baseline-'+demo);b=out/('align8-'+demo);ra=json.loads((a/'result.json').read_text());rb=json.loads((b/'result.json').read_text());ar=list(csv.DictReader((a/'frames.csv').open()));br=list(csv.DictReader((b/'frames.csv').open()))
 fields=['frame','host_framecount','buffer','gpu_cmd_words','gpu_pixels','hash_px','hash_z','hash_pal','mem_hazards','gpu_barriers','gpu_wait_px']
 mismatches=[(i,k,x[k],y[k]) for i,(x,y) in enumerate(zip(ar,br)) for k in fields if x[k]!=y[k]]
 ap=sorted((a/'ppm').glob('*.ppm'));bp=sorted((b/'ppm').glob('*.ppm'));pixels=len(ap)==len(bp)==frames and all(x.read_bytes()==y.read_bytes() for x,y in zip(ap,bp))
 command_hashes=all(x['hash_cmd']==y['hash_cmd'] for x,y in zip(ar,br))
 report={'demo':demo,'baseline':ra,'candidate':rb,'change_percent':100*(rb['cycles_per_frame']/ra['cycles_per_frame']-1),'compared_fields':fields,'mismatch_count':len(mismatches),'first_mismatches':mismatches[:10],'full_PPM_frames_exact':pixels,'command_hashes_exact':command_hashes,'passed':pixels and not mismatches}
 reports.append(report)
 print(json.dumps({k:report[k] for k in ['demo','change_percent','mismatch_count','full_PPM_frames_exact','command_hashes_exact','passed']}),flush=True)
(out/'comparisons.json').write_text(json.dumps({'qsim_sha256':hashlib.sha256(qsim.read_bytes()).hexdigest(),'limits':'OS25 scalar functional simulator/cache model; no physical FPS or hardware timing. Video timing counters are zero and refresh-setting service is a no-op; timedemo with audio off. Captures cover first240 presentations of each Doom2 demo, excluding60 startup/wipe frames from CPU averages.','comparisons':reports},indent=2)+'\n')
