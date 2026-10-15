#!/usr/bin/env python3
from pathlib import Path
import argparse,hashlib,json,re,subprocess,sys
P=Path(__file__).resolve().parent
parser=argparse.ArgumentParser(description='Compare exact renderer emitter packet construction under all RV32 rounding modes.')
parser.add_argument('--repo',type=Path,required=True)
parser.add_argument('--qsim-source',type=Path,required=True)
parser.add_argument('--baseline',type=Path,default=P/'baseline-of_gl1.c')
parser.add_argument('--candidate',type=Path)
parser.add_argument('--out',type=Path,required=True)
a=parser.parse_args();ROOT=a.repo.resolve();Q=a.qsim_source.resolve();SDK=ROOT/'src/sdk'
sources=[a.baseline.resolve(),(a.candidate or ROOT/'src/quake2/openfpga/of_gl1.c').resolve()]
out=a.out.resolve();out.mkdir(parents=True,exist_ok=False)
commands=[];pins={}
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def run(cmd):
 commands.append(cmd);subprocess.run(cmd,check=True)
def extract(text,name):
 match=re.search(r'^'+name+r'\(',text,re.M);assert match,name
 begin=text.rfind('\nstatic',0,match.start())+1
 start=text.index('{',match.end());depth=1;i=start+1
 while depth:
  depth+=(text[i]=='{')-(text[i]=='}');i+=1
 return text[begin:i]+'\n'
prefix='''#include "packet_oracle.h"
#include <math.h>
#include <string.h>
#define OFGL_ZI_TARGET 8192.0f
#define OFGL_ZI_FALLBACK 64.0f
typedef struct {float value;} cvar_t;
static cvar_t debug_var;
static cvar_t *ofgl_bisect_cv=&debug_var;
static int ofgl_dbg_big,ofgl_blend_on,ofgl_batch_alpha;
static const void *ofgl_batch_tex;
static float ofgl_inv_tw,ofgl_inv_th;
static packet_output *output;
static int emit_success;
static void ofgl_setup_tri_state(const void *texture,int alpha)
{(void)texture;output->state_calls++;output->alpha=alpha;output->order=output->order*10+2;}
static void ofgl_report_big_tri(const ofgl_cvert_t *a,const ofgl_cvert_t *b,
const ofgl_cvert_t *c,float tw,float th)
{(void)a;(void)b;(void)c;(void)tw;(void)th;output->report_calls++;output->order=output->order*10+1;}
static int OFQ2_DrawVertTriRGBPacked(const uint32_t words[17])
{output->emit_calls++;memcpy(output->words,words,68);output->order=output->order*10+3;return emit_success;}
'''
base=['riscv64-elf-gcc','-march=rv32imafc','-mabi=ilp32f','-O3','-flto=auto','-nostdinc','-I'+str(SDK/'include'),'-isystem',str(SDK/'musl/include'),'-I'+str(P)]
objects=[]
for source,name in zip(sources,['reference','candidate']):
 text=source.read_text();pins[str(source)]=sha(source)
 body=prefix+'\n'.join(extract(text,f) for f in ['ofgl_finite','ofgl_uv_floor','ofgl_emit_ctri'])
 body+='''\nvoid __attribute__((noinline,noclone)) packet_%s(const packet_input *in,packet_output *out)
{output=out;ofgl_blend_on=in->blend;ofgl_batch_alpha=in->batch_alpha;
out->alpha=in->batch_alpha;debug_var.value=in->report;ofgl_dbg_big=0;
emit_success=in->emit_success;ofgl_inv_tw=1.0f/in->tw;ofgl_inv_th=1.0f/in->th;
out->result=ofgl_emit_ctri(&in->v[0],&in->v[1],&in->v[2],in->tw,in->th);}
'''%name
 target=out/(name+'.c');target.write_text(body);obj=out/(name+'.o');objects.append(str(obj))
 run(base+['-std=gnu11','-fno-strict-aliasing','-fwrapv','-ffast-math','-fno-math-errno','-fno-trapping-math','-fsingle-precision-constant','-falign-functions=64','-falign-loops=8','-c',str(target),'-o',str(obj)])
obj=out/'oracle.o';objects.append(str(obj))
run(base+['-fno-fast-math','-fno-builtin','-frounding-math','-c',str(P/'packet_oracle.c'),'-o',str(obj)])
elf=out/'oracle.elf'
run(base+['-nostdlib','-static','-Wl,--gc-sections','-Wl,--no-warn-rwx-segments','-Wl,-e,review_test_main','-T',str(SDK/'app.ld')]+objects+['-L'+str(SDK/'musl/lib'),'-Wl,--start-group','-lc','-lm','-lgcc','-Wl,--end-group','-o',str(elf)])
runner=out/'runner'
units=['cpu','fpu','cache','prof','qelf','lint']
run(['cc','-O2','-march=native','-fno-strict-aliasing','-ffp-contract=off','-fno-fast-math','-I'+str(Q),str(P/'packet_runner.c'),*[str(Q/(u+'.c')) for u in units],'-lm','-o',str(runner)])
result=subprocess.run([str(runner),str(elf)],capture_output=True,text=True);print(result.stdout,end='')
for p in [P/'packet_oracle.c',P/'packet_oracle.h',P/'packet_runner.c',Path(__file__),SDK/'musl/lib/libc.a',elf,runner]:pins[str(p)]=sha(p)
for p in list(Q.glob('*.h'))+[Q/(u+'.c') for u in units]:pins[str(p)]=sha(p)
receipt={'passed':result.returncode==0,'commands':commands,'source_sha256':pins,'result':json.loads(result.stdout),'limitations':['Exact extracted emitter/finite/floor functions with recording state/payload mocks; full pipeline clipping/culling and real GPU submission are separate gates.','qsim RV32 arithmetic with actual bundled libc, not physical Vexii FPU behavior.','Out-of-range conversions are compared as current RV32 behavior, not certified portable C semantics.']}
(out/'result.json').write_text(json.dumps(receipt,indent=2)+'\n')
raise SystemExit(result.returncode)
