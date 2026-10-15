from pathlib import Path
import concurrent.futures,hashlib,json,os,subprocess
ROOT=Path('/tmp/quake2-gpu-next-20261011/cpu')
BASE=Path('/tmp/quake2-gpu-20261011/bench/runs/world-leaf-v6')
def sha(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def run(workload):
 result={}
 for suffix in ['startup','full']:
  old=BASE/workload/suffix
  spec=json.loads((BASE/workload/(suffix+'-command.json')).read_text())
  out=ROOT/'runs'/workload/suffix;out.parent.mkdir(parents=True,exist_ok=True)
  cmd=spec['argv'];cmd[0]=str(ROOT/'qsim/qsim');cmd[cmd.index('--out')+1]=str(out)
  env={k:v for k,v in os.environ.items() if not k.startswith(('SM64_','QSIM_','Q2_GPU_','Q2_TRIG_'))}
  env.update(spec['environment']);env['Q2_TRIG_LOG']=str(out.parent/(suffix+'-trig.bin'))
  for name in ['QSIM_COMMAND_TRACE','QSIM_FRAME_PIXELS']:
   if name in env:env[name]=str(out.parent/Path(env[name]).name)
  with (out.parent/(suffix+'.log')).open('w') as log:
   subprocess.run(cmd,cwd=spec['cwd'],env=env,stdout=log,stderr=log,check=True,timeout=180)
  a=json.loads((old/'summary.json').read_text());b=json.loads((out/'summary.json').read_text())
  assert a['totals']==b['totals'] and a['oracle']==b['oracle']
  assert (old/'frames.csv').read_bytes()==(out/'frames.csv').read_bytes()
  result[suffix]={'totals_exact':True,'oracle_exact':True,'frame_csv_exact':True,'trig_records':(out.parent/(suffix+'-trig.bin')).stat().st_size//16}
 for name in ['commands.bin','pixels.bin']:
  assert sha(BASE/workload/name)==sha(ROOT/'runs'/workload/name)
  result[name]={'sha256':sha(ROOT/'runs'/workload/name),'exact':True}
 (ROOT/'runs'/workload/'observer-parity.json').write_text(json.dumps(result,indent=2)+'\n')
 print(workload,result,flush=True)
with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:list(pool.map(run,['main','sound','live']))
