from pathlib import Path
from collections import Counter,OrderedDict
import csv,json,struct,hashlib,bisect,re,gzip
ROOT=Path(__file__).resolve().parent; BASE=Path('/tmp/quake2-gpu-20261011/bench/runs/world-leaf-v6')
NAMES={0x104f2038:'cosf',0x104f2c26:'sinf',0x104f2de6:'tanf'}
def records(p):return list(struct.iter_unpack('<4I',p.read_bytes() if p.exists() else gzip.decompress(Path(str(p)+'.gz').read_bytes())))
def expensive(row):return 0x39800000 <= (row[1]&0x7fffffff) < 0x7f800000
all_data={}
for workload in ['main','sound','live']:
 p=ROOT/'runs'/workload; warm=records(p/'startup-trig.bin'); trace=records(p/'full-trig.bin'); assert trace[:len(warm)]==warm
 steady=trace[len(warm):]; result=json.loads((BASE/workload/'result.json').read_text());frames=result['steady_frames']
 functions={x['function']:x for x in result['functions']}
 symbols=[]
 for row in csv.DictReader((BASE/workload/'full/profile.tsv').open(),delimiter='\t'):
  if row['kind']!='service':symbols.append((int(row['addr'],0),row['function']))
 symbols.sort();addrs=[x[0] for x in symbols]
 def caller(pc):return symbols[bisect.bisect_right(addrs,pc)-1][1]
 data={'steady_frames':frames,'cycles_per_frame':result['cycles_per_frame'],'instructions_per_frame':result['instructions_per_frame'],'words_per_frame':result['words_per_frame'],'top_functions':result['functions'][:25],'trig_records_per_frame':len(steady)/frames,'nontrivial_trig_records_per_frame':sum(map(expensive,steady))/frames,'rounding_modes':dict(Counter(x[3] for x in steady)),'cache_estimates':{},'callsites':[]}
 count=Counter((caller(x[2]),NAMES[x[0]],expensive(x)) for x in steady)
 data['callsites']=[{'caller':k[0],'callee':k[1],'nontrivial':k[2],'calls_per_frame':v/frames} for k,v in count.most_common()]
 for mode in ['lru','direct']:
  for n in [8,16,32,64,128]:
   cache=OrderedDict() if mode=='lru' else [None]*n
   hit=miss=exp_hit=exp_miss=0
   for i,x in enumerate(trace):
    fn,bits,site,frm=x;key=(bits,frm);is_hit=False
    if mode=='lru':
     if key in cache: item=cache.pop(key);is_hit=fn in item;item.add(fn)
     else:item={fn}
     cache[key]=item
     if len(cache)>n:cache.popitem(last=False)
    else:
     h=((((bits ^ (bits>>16)) * 0x9e3779b1)&0xffffffff)>>(32-(n.bit_length()-1)))
     entry=cache[h]
     if entry is not None and entry[0]==key:is_hit=fn in entry[1];entry[1].add(fn)
     else:cache[h]=(key,{fn})
    if i>=len(warm):
     hit+=is_hit;miss+=not is_hit
     if expensive(x):exp_hit+=is_hit;exp_miss+=not is_hit
   data['cache_estimates'][f'{mode}-{n}']={'hits':hit,'misses':miss,'hit_percent':100*hit/(hit+miss),'nontrivial_hits':exp_hit,'nontrivial_misses':exp_miss,'nontrivial_hit_percent':100*exp_hit/(exp_hit+exp_miss)}
 groups={
  'triangle_submission':['ofgl_emit_ctri','ofgl_setup_tri_state'],
  'vertex_dispatch_projection':['ofgl_cached_tri','ofgl_alias_cvert','ofgl_cvert','ofgl_project_cvert','ofgl_fetch_attrs'],
  'alias_and_buffer_preparation':['R_DrawAliasModel','R_ApplyGLBuffer'],
  'world_visibility_and_persistent_geometry':['OFGL_DrawWorldPolys','R_RecursiveWorldNode','R_MarkLeaves','ofgl_box_bounds','ofgl_world_project_original'],
  'lighting':['R_BuildLightMap','ofgl_lm_store','R_MarkSurfaceLights','R_MarkLights','R_RecursiveLightPoint']}
 data['exclusive_groups']={name:{'symbols':names,'cycles_per_frame':sum(functions.get(x,{}).get('cycles_per_frame',0) for x in names),'percent':sum(functions.get(x,{}).get('percent',0) for x in names)} for name,names in groups.items()}
 soft=[];libm=[]
 kinds={}
 for row in csv.DictReader((BASE/workload/'full/profile.tsv').open(),delimiter='\t'):
  name=re.sub(r'\.(?:isra|constprop|lto_priv|part)\..*$','',row['function']);kinds[name]=row['kind']
 for x in result['functions']:
  if kinds.get(x['function'])=='softfloat':soft.append(x)
  if kinds.get(x['function'])=='libm':libm.append(x)
 data['softfloat']={'cycles_per_frame':sum(x['cycles_per_frame'] for x in soft),'percent':sum(x['percent'] for x in soft),'functions':soft}
 data['libm_excluding_softfloat']={'cycles_per_frame':sum(x['cycles_per_frame'] for x in libm),'percent':sum(x['percent'] for x in libm),'functions':libm}
 for total in [32,64,128]:
  n=total//2; cache=[OrderedDict() for _ in range(n)]; hits=misses=eh=em=0
  for i,(fn,bits,site,frm) in enumerate(trace):
   key=(bits,frm); h=((((bits^(bits>>16))*0x9e3779b1)&0xffffffff)>>(32-(n.bit_length()-1)));bucket=cache[h]
   if key in bucket:item=bucket.pop(key);hit=fn in item;item.add(fn)
   else:item={fn};hit=False
   bucket[key]=item
   if len(bucket)>2:bucket.popitem(last=False)
   if i>=len(warm):
    hits+=hit;misses+=not hit
    if 0x39800000 <= (bits&0x7fffffff) < 0x7f800000:eh+=hit;em+=not hit
  data['cache_estimates'][f'two-way-{total}']={'hits':hits,'misses':misses,'hit_percent':100*hits/(hits+misses),'nontrivial_hits':eh,'nontrivial_misses':em,'nontrivial_hit_percent':100*eh/(eh+em)}
 a=json.loads((BASE/workload/'startup/summary.json').read_text());b=json.loads((BASE/workload/'full/summary.json').read_text())
 data['modeled_penalties']={k:{'cycles_per_frame':(b['model_penalties'][k]-a['model_penalties'][k])/frames,'percent':100*(b['model_penalties'][k]-a['model_penalties'][k])/frames/result['cycles_per_frame']} for k in b['model_penalties']}
 all_data[workload]=data
 print(workload,'groups',[(k,round(v['percent'],2)) for k,v in data['exclusive_groups'].items()])
 print(' softfloat',round(data['softfloat']['percent'],2),'libm',round(data['libm_excluding_softfloat']['percent'],2),'nontrivial trig/frame',data['nontrivial_trig_records_per_frame'])
 print(' cache',data['cache_estimates'])
(ROOT/'analysis.json').write_text(json.dumps(all_data,indent=2)+'\n')
