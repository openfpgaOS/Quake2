#!/usr/bin/env python3
"""Compare actual Hexen plane mapping and exercise zero height/array bounds."""
from pathlib import Path
import argparse,subprocess,sys,hashlib,json
p=argparse.ArgumentParser();p.add_argument('--reference',type=Path,required=True);p.add_argument('--candidate',type=Path,required=True);p.add_argument('--out',type=Path,required=True);a=p.parse_args();a.out.mkdir(parents=True,exist_ok=True)
sys.dont_write_bytecode=True
sys.path.insert(0,str(Path('/home/alberto/Repos/Doom/tools')))
from gpu_test_sources import function
fixture=Path(__file__).with_name('plane_fixture.c').read_text()
records=[]
for label,path in [('reference',a.reference),('candidate',a.candidate)]:
 s=path.read_text().replace('OF_FASTTEXT ','').replace('visplane_t *R_CheckPlane','static visplane_t *R_CheckPlane')
 functions='\n'.join(function(s,name) for name in ['R_MapPlane','R_ClearPlanes','R_CheckPlane'])
 source=a.out/(label+'.c');source.write_text(fixture.replace('/* ACTUAL_FUNCTIONS */',functions))
 binary=a.out/label
 subprocess.run(['cc','-O2','-std=c11','-g','-Wall','-Wextra','-Werror','-Wno-sign-compare','-fsanitize=address,undefined','-fno-omit-frame-pointer','-no-pie',str(source),'-o',str(binary)],check=True)
 env=dict(__import__('os').environ,ASAN_OPTIONS='detect_leaks=0')
 trace=subprocess.run([str(binary)],capture_output=True,env=env,check=True).stdout
 (a.out/(label+'.trace')).write_bytes(trace);records.append(trace)
assert records[0]==records[1],'plane output mismatch'
result=subprocess.run([str(a.out/'candidate'),'boundary'],capture_output=True,env=env,check=True)
report={'passed':True,'span_cases':48000,'trace_sha256':hashlib.sha256(records[0]).hexdigest(),'trace_bytes':len(records[0]),'boundary_checks':result.stdout.decode().strip(),'reference_sha256':hashlib.sha256(a.reference.read_bytes()).hexdigest(),'candidate_sha256':hashlib.sha256(a.candidate.read_bytes()).hexdigest(),'sanitizers':'ASan/UBSan; LSan disabled for sandbox ptrace'}
(a.out/'result.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
