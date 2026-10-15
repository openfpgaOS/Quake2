#!/usr/bin/env python3
"""Rebuild source-pinned rejected depth-wait experiments in a new directory."""
from pathlib import Path
import argparse,hashlib,json,subprocess,tarfile
P=Path(__file__).resolve().parent
p=argparse.ArgumentParser(description=__doc__);p.add_argument('variant',choices=['baseline','depth','srw']);p.add_argument('out',type=Path);p.add_argument('--vectors',type=Path);p.add_argument('--focused-only',action='store_true');a=p.parse_args()
out=a.out.resolve();out.mkdir(parents=True,exist_ok=False);src=out/'source';src.mkdir()
config=json.loads((P/'reproduction.json').read_text())
sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
with tarfile.open(P/'source.tar.gz')as tar:tar.extractall(src,filter='data')
for n,h in config['source_sha256'].items():assert sha(src/n)==h,n
if a.variant=='depth':
 for d in [src/'rtl/common',src/'writepath']:
  subprocess.run(['patch','--fuzz=0','--batch','-p1','-d',str(d),'-i',str(P/'depth.patch')],check=True)
commands=[]
def build(kind):
 cmd=[x.replace('@SOURCE@',str(src)).replace('@OUT@',str(out))for x in config['commands'][kind]]
 if kind in ['writepath','replay'] and a.variant!='baseline':cmd.insert(1,'+define+INCLUDE_GPU_'+('DEPTH_SELECTIVE_WAIT'if a.variant=='depth'else'SELECTIVE_READ_WAIT'))
 commands.append(cmd)
 with(out/(kind+'-build.log')).open('w')as log:subprocess.run(cmd,stdout=log,stderr=subprocess.STDOUT,check=True)
def run(kind,exe,args=()):
 cmd=[str(out/(kind+'-obj')/exe),*args];commands.append(cmd)
 with(out/(kind+'-run.log')).open('w')as log:subprocess.run(cmd,cwd=out,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=360)
build('cache');run('cache','Vgpu_color_depth_cache')
if a.variant=='depth':
 text=(src/'rtl/common/gpu_core.v').read_text();begin='// DEPTH_HAZARD_QUEUE_BEGIN';end='// DEPTH_HAZARD_QUEUE_END'
 block=text[text.index(begin):text.index(end)+len(end)]
 wrapper=(src/'focused/depth_queue.v').read_text();old=wrapper[wrapper.index(begin):wrapper.index(end)+len(end)]
 assert block==old,'Extracted tracker differs from tested wrapper'
 (out/'depth_queue.v').write_text(wrapper)
 build('queue');run('queue','Vdepth_queue')
if not a.focused_only:
 build('writepath');run('writepath','Vtb_gpu_wrpath')
 for n,h in config['expected_writepath'].items():assert sha(out/n)==h,n
if a.vectors:
 build('replay');exe=out/'replay-obj/Vtb_gpu'
 for name,h in config['vector_sha256'].items():
  vec=a.vectors.resolve()/name;assert sha(vec)==h,str(vec)
  dst=out/(Path(name).stem+'.bin');cmd=[str(exe),'+fast_tex=1','+tagged_tex=1','+memory_traffic=0',str(vec),str(dst)];commands.append(cmd)
  with(out/(Path(name).stem+'.log')).open('w')as log:subprocess.run(cmd,cwd=out,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=360)
  data=dst.read_bytes();assert len(data)==307212
  f=str(int(Path(name).stem.split('_')[-1]));expected=config['expected_frames'][f]
  assert hashlib.sha256(data[:153600]).hexdigest()==expected['color_sha256']
  assert hashlib.sha256(data[153612:]).hexdigest()==expected['depth_sha256']
  assert data[153600:153612].hex()==expected['register_bytes']
(out/'result.json').write_text(json.dumps({'passed':True,'variant':a.variant,'commands':commands,'source_archive_sha256':sha(P/'source.tar.gz'),'frames_replayed':bool(a.vectors),'writepath_replayed':not a.focused_only,'limits':'Rejected logical experiment; no FPGA area/timing qualification or physical FPS measurement.'},indent=2)+'\n')
print('PASS',a.variant,out)
