#!/usr/bin/env python3
"""Frozen original/candidate packet traces plus deliberate corruption controls."""
import argparse,hashlib,json,os,subprocess
from pathlib import Path
here=Path(__file__).resolve().parent
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--repo',type=Path,required=True)
parser.add_argument('--baseline',type=Path,default=here/'baseline-of_gl1.c')
parser.add_argument('--candidate',type=Path)
parser.add_argument('--combined',type=Path)
parser.add_argument('--out',type=Path,required=True)
a=parser.parse_args();root=a.repo.resolve();out=a.out.resolve();out.mkdir(parents=True,exist_ok=False)
sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
baseline=a.baseline.resolve();candidate=(a.candidate or root/'src/quake2/openfpga/of_gl1.c').resolve()
sources={'baseline':baseline,'candidate':candidate}
if a.combined:sources['combined']=a.combined.resolve()
text=candidate.read_text()
needle='\t\tmemset(ofgl_vmemo_idx, 0, sizeof(ofgl_vmemo_idx));'
assert text.count(needle)==1
negative=out/'negative-wrap-of_gl1.c';negative.write_text(text.replace(needle,'/* deliberately broken: stale alias generation survives wrap */'))
sources['negative-wrap']=negative
needle='\t\t\tofgl_vmemo[slot].attrs_valid = 0;'
assert text.count(needle)==1
negative=out/'negative-seam-of_gl1.c';negative.write_text(text.replace(needle,'/* deliberately broken: stale UV attributes survive seam change */'))
sources['negative-seam']=negative
commands=[];results={}
for label,source in sources.items():
    exe=out/(label+'-alias-stress');trace=out/(label+'-alias.bin')
    cmd=['cc','-std=gnu11','-O1','-g','-DOF_PC','-DYQ2_OPENFPGA=1','-DYQ2_GL1_GLES=1','-ffunction-sections','-fdata-sections','-fsanitize=address,undefined','-fno-omit-frame-pointer','-DYQ2OSTYPE="test"','-DYQ2ARCH="host"','-DOFGL_SOURCE="'+str(source)+'"']
    cmd+=['-I'+str(root/p) for p in ['src/quake2','src/quake2/src/common/header','src/quake2/src/client/refresh/gl1/glad-gles1/include','src/sdk/include']]
    cmd+=[str(here/'alias_stress.c'),'-Wl,--gc-sections','-lm','-o',str(exe)]
    commands.append(cmd);subprocess.run(cmd,check=True,capture_output=True)
    run=subprocess.run([str(exe),str(trace)],capture_output=True,text=True,env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0','UBSAN_OPTIONS':'halt_on_error=1'})
    print(label,run.returncode,run.stderr.strip(),flush=True)
    if run.returncode:raise RuntimeError(run.stderr)
    results[label]={'returncode':run.returncode,'stderr':run.stderr,'source_sha256':sha(source),'trace_sha256':sha(trace),'trace_bytes':trace.stat().st_size}
base=(out/'baseline-alias.bin').read_bytes()
for label in sources:
    data=(out/(label+'-alias.bin')).read_bytes();same=base==data
    results[label]['exact_to_baseline']=same
    if not same:results[label]['first_difference_byte']=next((i for i,(a,b) in enumerate(zip(base,data)) if a!=b),min(len(base),len(data)))
    assert same == (not label.startswith('negative-')),(label,same)
result={'passed':True,'runs':results,'commands':commands,'test_sha256':sha(here/'alias_stress.c'),'mock_sha256':sha(here/'renderer_mock.c')}
(out/'alias-v2-result.json').write_text(json.dumps(result,indent=2)+'\n')
print(json.dumps(result['runs'],indent=2))
