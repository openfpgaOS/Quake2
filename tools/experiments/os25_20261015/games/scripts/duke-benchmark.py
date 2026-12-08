from pathlib import Path
import importlib.util,subprocess,json,hashlib,concurrent.futures,re
import argparse
parser=argparse.ArgumentParser();parser.add_argument('--work-dir',type=Path,required=True)
root=parser.parse_args().work_dir.resolve()
source=root/'baseline';out=root/'alignment-fixture';out.mkdir(exist_ok=True)
spec=importlib.util.spec_from_file_location('checks',source/'tools/check_duke_optimizations.py');mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod)
job=out/'sources';job.mkdir(exist_ok=True);mod.prepare(job)
wrapper=job/'gpu.c';wrapper.write_text('#include "'+str(source/'tools/tests/test_duke_optimizations.c')+'"\n')
sdk=source/'src/sdk';musl=sdk/'musl';qsim=Path('/home/alberto/Repos/openfpgaSDK/tools/qsim/qsim')
def run(align):
 elf=out/f'align{align}.elf';dest=out/f'align{align}'
 flags=['-march=rv32imafc','-mabi=ilp32f','-O3','-ffunction-sections',f'-falign-functions={align}',f'-falign-loops={align}','-fno-tree-loop-distribute-patterns','-nostdinc','-isystem',str(musl/'include'),'-nostdlib','-static','-T',str(sdk/'app.ld'),'-Wl,--gc-sections','-Wl,--no-warn-rwx-segments','-I'+str(job),'-DD3D_BENCH']
 cmd=['riscv64-elf-gcc',*flags,*[str(musl/'lib'/n) for n in ['crt1.o','crti.o','crtn.o']],str(wrapper),str(musl/'lib/libc.a'),'-lgcc','-o',str(elf)]
 subprocess.run(cmd,check=True,capture_output=True)
 command=[str(qsim),str(elf),'--out',str(dest),'--end-on','BENCH_COMPLETE','--echo','--quiet','--profile']
 result=subprocess.run(command,check=True,text=True,capture_output=True);log=result.stdout+result.stderr;(out/f'align{align}.log').write_text(log)
 assert 'BENCH_COMPLETE' in log and 'FAIL' not in log
 summary=json.loads((dest/'summary.json').read_text())
 record={'alignment':align,'queue_instructions':int(re.search(r'GPU queue/flush instructions: (\d+)',log)[1]),'elf_sha256':hashlib.sha256(elf.read_bytes()).hexdigest(),'summary':summary,'command':command,'build_command':cmd,'log':log}
 return record
with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:results=list(pool.map(run,[64,16,8]))
(out/'results.json').write_text(json.dumps({'scope':'Synthetic extracted production queue and flush functions; exact SDK command/reservation assertions. Full-game Duke performance unqualified: no GRP found. Scalar cache/cycle model only, no physical timings.','qsim_sha256':hashlib.sha256(qsim.read_bytes()).hexdigest(),'results':results},indent=2)+'\n')
for r in results:print(r['alignment'],r['queue_instructions'],r['summary'].get('cpu'))
