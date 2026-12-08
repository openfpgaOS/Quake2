from pathlib import Path
import csv,json,argparse
p=argparse.ArgumentParser();p.add_argument('--runs',type=Path,required=True);p.add_argument('--mode',choices=['demos','warps'],default='demos');p.add_argument('baseline');p.add_argument('candidate');a=p.parse_args();root=a.runs.resolve();reports=[]
for demo in (['demo1','demo2','demo3'] if a.mode=='demos' else ['warp1','warp8']):
 x=root/a.baseline/demo;y=root/a.candidate/demo
 ra=json.loads((x/'result.json').read_text());rb=json.loads((y/'result.json').read_text());ca=list(csv.DictReader((x/'frames.csv').open()));cb=list(csv.DictReader((y/'frames.csv').open()))
 fields=['frame','host_framecount','buffer','gpu_cmd_words','gpu_pixels','hash_px','hash_z','hash_pal','mem_hazards','gpu_barriers','gpu_wait_px'];diffs=[(i,k,u[k],v[k]) for i,(u,v) in enumerate(zip(ca,cb)) for k in fields if u[k]!=v[k]]
 pa=sorted((x/'ppm').glob('*.ppm'));pb=sorted((y/'ppm').glob('*.ppm'));px=len(pa)==len(pb)==len(ca)==len(cb) and all(u.read_bytes()==v.read_bytes() for u,v in zip(pa,pb))
 reports.append({'demo':demo,'passed':ra['passed'] and rb['passed'] and not diffs and px,'baseline_cycles':ra['cpu_modeled_cycles_per_frame'],'candidate_cycles':rb['cpu_modeled_cycles_per_frame'],'percent_change':100*(rb['cpu_modeled_cycles_per_frame']/ra['cpu_modeled_cycles_per_frame']-1),'full_frames_exact':px,'fields':fields,'mismatch_count':len(diffs),'first_mismatches':diffs[:10],'command_hashes_exact':all(u['hash_cmd']==v['hash_cmd'] for u,v in zip(ca,cb)),'hazards':[ra['hazards'],rb['hazards']]})
report={'passed':all(r['passed'] for r in reports),'baseline':a.baseline,'candidate':a.candidate,'comparisons':reports,'scope':'Scalar OS25 CPU estimate; strict functional frame/palette/game-tic/work fields. Raw packet hash may differ with relocation; no exact wire claim unless separately audited.'};(root/(a.candidate+'-vs-'+a.baseline+'.json')).write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))

raise SystemExit(0 if report['passed'] else 1)
