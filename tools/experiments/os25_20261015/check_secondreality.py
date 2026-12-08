#!/usr/bin/env python3
"""Compare original/candidate framebuffer code with randomized page reuse."""
import argparse, hashlib, json, os, subprocess
from pathlib import Path


def renderer(text):
    start = text.index('static uint32_t convert_palette(')
    end = text.index('void Graphics::HandleMessages()')
    return text[start:end]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--baseline', type=Path, required=True)
    ap.add_argument('--candidate', type=Path, required=True)
    ap.add_argument('--output', type=Path, required=True)
    a = ap.parse_args()
    a.output.mkdir(parents=True, exist_ok=False)
    code = r'''
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cassert>
#include <algorithm>
constexpr int OF_SCREEN_W=320, OF_SCREEN_H=240, PaletteColorCount=256;
namespace Shim { unsigned int palette[256], startpixel; unsigned char vram[640*960+1024]; }
struct State { unsigned char fb[320*240]; unsigned int pal[256]; unsigned flips, calls, flushes; size_t cleared, copied, copycalls; } state[2];
static int current;
static unsigned rng=0x12345678;
static unsigned next(){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void of_video_palette(int i, uint32_t p){state[current].pal[i]=p; ++state[current].calls;}
static void of_video_palette_bulk(const uint32_t *p, int n){assert(n==256);std::memcpy(state[current].pal,p,256*sizeof(uint32_t));++state[current].calls;}
static uint8_t *of_video_surface(){return state[current].fb;}
static void of_video_flush(){assert(state[current].flips==0);++state[current].flushes;}
static void of_video_flip(){assert(state[current].flushes==1);++state[current].flips;}
static void *count_memset(void *p,int v,size_t n){state[current].cleared+=n;return std::memset(p,v,n);}
static void *count_memcpy(void *p,const void *q,size_t n){state[current].copied+=n;++state[current].copycalls;return std::memcpy(p,q,n);}
#define memset count_memset
#define memcpy count_memcpy
'''
    for i, file in enumerate((a.baseline, a.candidate)):
        code += f'namespace variant{i} {{\nstatic int g_srcW, g_srcH;\n'
        code += 'class Graphics { public: void PrepareTextureForGPU(); void Update(); };\n'
        code += renderer(file.read_text()) + '\n}\n'
    code += r'''
#undef memset
#undef memcpy
int main(){
 const int dims[][2]={{320,200},{320,400},{640,350},{320,1},{320,199},{320,201},{320,399},
 {319,200},{160,100},{1,1},{1,399},{319,399},{640,1},{640,239},{640,240},{640,480},{320,0},{0,0}};
 size_t total_before=0,total_after=0;
 for(int test=0;test<1152;++test){
  int d=test%18,w=dims[d][0],h=dims[d][1];
  Shim::startpixel=next()%513;
  for(auto &p:Shim::palette)p=next();
  for(auto &p:Shim::vram){unsigned n=next();p=(n&3)?(unsigned char)n:0;}
  // Deliberately different prior contents model arbitrary triple-buffer pages.
  for(auto &s:state){for(auto &p:s.fb)p=next(); s.flips=s.calls=s.flushes=0; s.cleared=s.copied=s.copycalls=0;}
  variant0::g_srcW=variant1::g_srcW=w; variant0::g_srcH=variant1::g_srcH=h;
  current=0; variant0::Graphics().Update(); current=1; variant1::Graphics().Update();
  assert(std::memcmp(state[0].fb,state[1].fb,sizeof state[0].fb)==0);
  assert(std::memcmp(state[0].pal,state[1].pal,sizeof state[0].pal)==0);
  assert(state[0].flips==1 && state[1].flips==1 && state[0].calls==256 && state[1].calls==1);
  assert(state[1].cleared<=state[0].cleared);
  total_before+=state[0].cleared; total_after+=state[1].cleared;
  if(test<3)std::printf("MODE %dx%d clear %zu %zu copy %zu %zu calls %zu %zu\n",w,h,state[0].cleared,state[1].cleared,state[0].copied,state[1].copied,state[0].copycalls,state[1].copycalls);
 }
 std::printf("PASS 1152 frames; 18 modes; random pages, offsets, pixels and palettes; clear bytes %zu -> %zu\n",total_before,total_after);
}
'''
    path=a.output/'compare.cpp'; path.write_text(code)
    command=['c++','-std=c++17','-O2','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer','-fno-pie','-no-pie',str(path),'-o',str(a.output/'compare')]
    subprocess.run(command,check=True)
    run=subprocess.run([str(a.output/'compare')],env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0',UBSAN_OPTIONS='halt_on_error=1'),text=True,capture_output=True,check=True)
    (a.output/'run.log').write_text(run.stdout+run.stderr)
    result=dict(passed=True,frames=1152,modes=18,scope='Extracted actual framebuffer methods; host ASan/UBSan pixel/palette/flip equivalence and requested memory writes, not FPGA cycles/FPS',baseline_sha256=hashlib.sha256(a.baseline.read_bytes()).hexdigest(),candidate_sha256=hashlib.sha256(a.candidate.read_bytes()).hexdigest(),command=command,stdout=run.stdout)
    (a.output/'result.json').write_text(json.dumps(result,indent=2)+'\n'); print(run.stdout,end='')

if __name__=='__main__': main()
