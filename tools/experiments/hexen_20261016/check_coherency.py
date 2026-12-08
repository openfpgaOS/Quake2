#!/usr/bin/env python3
"""Actual Hexen UI/reset functions with bounded cache/ownership models.

No game data is needed. This verifies ordering and exact CPU-written bytes;
real demo runs and hardware cache behavior require separate qualification.
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
from pathlib import Path


def function(source, name):
    match = re.search(r"^(?:static )?(?:void|int) " + name +
                      r"\([^;]*?\)\s*\{", source, re.M)
    if not match:
        raise ValueError(name)
    depth, end = 1, match.end()
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[match.start():end]


PREFIX = r'''
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
typedef unsigned char byte;
typedef byte patch_t;
#define SCREENWIDTH 320
#define SCREENHEIGHT 200
#define SBARHEIGHT 39
#define PU_CACHE 101
#define PU_LEVEL 50
#define PU_PURGELEVEL 100
#define OF_GPU_PALOOKUP_STRIDE 16384u
#define OF_GPU_PALOOKUP_SLOTS 16u
static byte framebuffer[64000], reference[64000], source[64000];
static byte *I_VideoBuffer = framebuffer;
static int scaledviewwidth, viewwindowx=32, viewwindowy=20, viewwidth=256,viewheight=128;
static unsigned unsafe, preps, writes;
static byte prepared[64000];
static int InfoType=1;
static unsigned acquired, resize_without_acquire, enforce_icon;
static int UpdateState;
#define I_FULLSCRN 1
static void R_GPU_PrepareForCPUAccessRect(int x,int y,int w,int h) {
    assert(x>=0 && y>=0 && x+w<=320 && y+h<=200);
    for(int j=y;j<y+h;j++) memset(prepared+j*320+x,1,w);
    preps++;
}
static void R_GPU_PrepareForCPUAccess(void) {
    R_GPU_PrepareForCPUAccessRect(0,0,320,200);
}
static void *checked_copy(void *dest,const void *src,size_t n) {
    uintptr_t a=(uintptr_t)dest,b=(uintptr_t)framebuffer;
    if(a>=b && a<b+sizeof framebuffer) {
        assert(n<=b+sizeof framebuffer-a);
        for(size_t i=0;i<n;i++) if(!prepared[a-b+i]) unsafe++;
        writes+=(unsigned)n;
    }
    return memcpy(dest,src,n);
}
static byte *W_CacheLumpName(const char *name,int tag) { (void)name;(void)tag;return source; }
static byte *W_CacheLumpNum(int lump,int tag) { (void)lump;(void)tag;return source; }
static int W_GetNumForName(const char *name) { (void)name;return 1; }
static void I_SetPalette(byte *p) { (void)p; }
static void V_DrawPatch(int x,int y,void *p) {
    (void)x;(void)y;(void)p;if(enforce_icon && !acquired)unsafe++;
}
static void I_FinishUpdate(void) { acquired=0; }
static int setsizeneeded=1;
static void R_GPU_BeginDisplayFrame(void) { acquired=1; }
static void R_ExecuteSetViewSize(void) { if(!acquired)resize_without_acquire++; }
static byte old_texture[64], held_sample, map[16384];
static byte *flat_entries[4];
static byte **flatlumpdata=flat_entries;
static int numflats=4;
#define GPU_WALL_TEX2D_BUDGET 900u
#define GPU_SPRITE_TEX2D_BUDGET 900u
#define GPU_MASKED_TEX2D_BUDGET 200u
static unsigned gpu_wall_tex2d_budget,gpu_sprite_tex2d_budget,gpu_masked_tex2d_budget;
static int gpu_tex2d_dropped;
static byte *colormaps=map;
static byte _gpu_palookup_storage[16*16384];
static int gpu_present=1, gpu_colormap_rows=32, queued, completed;
static unsigned GPU_TEX_FLUSH, cache_flushes, global_flushes;
static void gpu_finish_pending(void) {
    if(queued) { held_sample=old_texture[0];queued=0;completed++; }
}
static unsigned R_Perf_BeginStage(void) { return 0; }
static void R_Perf_EndStage(int s,unsigned t) { (void)s;(void)t; }
#define R_PERF_STAGE_CACHE 1
static void of_cache_flush(void) { global_flushes++; }
static void of_cache_flush_range(void *p,unsigned n) {
    assert(p==_gpu_palookup_storage && n==16384);cache_flushes++;
}
static void Z_FreeTags(int lo,int hi) {
    assert(lo==50 && hi==99);
    if(queued) unsafe++;
    memset(old_texture,0x92,sizeof old_texture);
}
static int i=2;
static void W_ReadLump(int lump,void *dst) { (void)lump;memset(dst,0x6e,8192); }
#define memcpy checked_copy
'''

TEST = r'''
#undef memcpy
static void reset_ui(void) {
    for(unsigned i=0;i<sizeof source;i++) source[i]=(byte)(i*37u+19u);
    memset(framebuffer,0xcc,sizeof framebuffer);memset(prepared,0,sizeof prepared);
    unsafe=preps=writes=0;scaledviewwidth=256;
}
static void ui_pair(void (*old)(void),void (*fixed)(void),unsigned expected) {
    reset_ui();old();assert(unsafe>0 && writes==expected);
    memcpy(reference,framebuffer,sizeof reference);
    reset_ui();fixed();assert(unsafe==0 && preps==1 && writes==expected);
    assert(memcmp(reference,framebuffer,sizeof reference)==0);
}
int main(void) {
    ui_pair(old_MN_DrawInfo,new_MN_DrawInfo,64000);
    ui_pair(old_R_DrawViewBorder,new_R_DrawViewBorder,320*(200-39));
    ui_pair(old_R_DrawTopBorder,new_R_DrawTopBorder,320*34);
    reset_ui();scaledviewwidth=320;new_R_DrawViewBorder();new_R_DrawTopBorder();
    assert(preps==0 && writes==0); /* full-width border remains a no-op */
    acquired=resize_without_acquire=0;old_frame();assert(resize_without_acquire==1);
    acquired=resize_without_acquire=0;new_frame();assert(resize_without_acquire==0 && acquired);
    enforce_icon=1;acquired=unsafe=0;old_Draw_TeleportIcon();assert(unsafe==1);
    acquired=unsafe=0;old_Draw_SaveIcon();assert(unsafe==1);
    acquired=unsafe=0;old_Draw_LoadIcon();assert(unsafe==1);
    acquired=unsafe=0;new_Draw_TeleportIcon();assert(unsafe==0 && !acquired);
    acquired=unsafe=0;new_Draw_SaveIcon();assert(unsafe==0 && !acquired);
    acquired=unsafe=0;new_Draw_LoadIcon();assert(unsafe==0 && !acquired);
    enforce_icon=0;
    memset(old_texture,0x31,sizeof old_texture);queued=1;unsafe=0;
    flat_entries[0]=old_texture;
    old_free();assert(unsafe==1 && queued); /* reused before GPU retires */
    assert(flat_entries[0]==old_texture); /* skipped precache leaves dangling secondary pointer */
    memset(old_texture,0x31,sizeof old_texture);queued=1;unsafe=0;completed=0;
    gpu_wall_tex2d_budget=gpu_sprite_tex2d_budget=gpu_masked_tex2d_budget=0;
    gpu_tex2d_dropped=17;
    GPU_TEX_FLUSH=global_flushes=0;new_free();
    assert(unsafe==0 && !queued && completed==1 && held_sample==0x31);
    assert(old_texture[0]==0x92 && GPU_TEX_FLUSH==1 && global_flushes==1);
    for(unsigned j=0;j<4;j++) assert(flat_entries[j]==NULL);
    assert(gpu_wall_tex2d_budget==900 && gpu_sprite_tex2d_budget==900 &&
           gpu_masked_tex2d_budget==200 && gpu_tex2d_dropped==0);
    memset(_gpu_palookup_storage,0xaa,sizeof _gpu_palookup_storage);
    old_map();assert(_gpu_palookup_storage[0]==0xaa && map[0]==0x6e);
    cache_flushes=GPU_TEX_FLUSH=0;new_map();
    for(unsigned j=0;j<16384;j++) assert(_gpu_palookup_storage[j]==(j<8192?0x6e:0));
    assert(cache_flushes==1 && GPU_TEX_FLUSH==1);
    gpu_present=0;GPU_TEX_FLUSH=cache_flushes=global_flushes=0;
    R_GPU_TextureDataFlushAll();R_GPU_UpdateColormap();
    assert(!GPU_TEX_FLUSH && !cache_flushes && !global_flushes);
    gpu_present=1;colormaps=NULL;R_GPU_UpdateColormap();assert(!cache_flushes);
    colormaps=map;gpu_colormap_rows=0;R_GPU_UpdateColormap();assert(!cache_flushes);
    puts("PASS: three raw UI paths byte-exact and prepared; full-size no-op; resize and load/save/teleport icon ownership; level retire-before-free; secondary flat pointers and texture budgets reset without precache; current map palette upload; disabled guards");
}
'''


def slices(files, prefix):
    parts = []
    for file, names in {"mn_menu.c": ["MN_DrawInfo"],
                        "sb_bar.c": ["Draw_TeleportIcon", "Draw_SaveIcon", "Draw_LoadIcon"],
                        "r_draw.c": ["R_DrawViewBorder", "R_DrawTopBorder"]}.items():
        for name in names:
            parts.append(function(files[file], name).replace(name, prefix + name, 1))
    frame = function(files["h2_main.c"], "DrawAndBlit")
    frame = frame[frame.index("{") + 1:frame.index("// Do buffered drawing")]
    parts.append("static void " + prefix + "frame(void) {" + frame + "}\n")
    setup = function(files["p_setup.c"], "P_SetupLevel")
    free = re.search(r"(?:    R_GPU_TextureDataFlushAll\(\);\s*)?"
                     r"    Z_FreeTags\(PU_LEVEL, PU_PURGELEVEL - 1\);"
                     r"(?:\s*R_ResetLevelTextureCache\(\);)?", setup)
    update = re.search(r"    W_ReadLump\(i, colormaps\);"
                       r"(?:\s*R_GPU_UpdateColormap\(\);)?", setup)
    if not free or not update:
        raise ValueError("level load statements not found")
    parts.append("static void " + prefix + "free(void) {" + free[0] + "}\n")
    parts.append("static void " + prefix + "map(void) {" + update[0] + "}\n")
    return parts


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--baseline", type=Path, required=True, help="original Hexen source directory")
    p.add_argument("--candidate", type=Path, required=True, help="coherency candidate Hexen directory")
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--cc", default="cc")
    args = p.parse_args()
    names = ["r_gpu.c", "r_draw.c", "mn_menu.c", "p_setup.c", "h2_main.c", "r_data.c", "sb_bar.c"]
    old = {n:(args.baseline/n).read_text() for n in names}
    new = {n:(args.candidate/n).read_text() for n in names}
    gpu = new["r_gpu.c"].split("#else", 1)[1]
    funcs = [function(gpu, n) for n in ["gpu_upload_palookup",
             "R_GPU_TextureDataFlushAll", "R_GPU_UpdateColormap"]]
    funcs.append(function(new["r_data.c"], "R_ResetLevelTextureCache"))
    code = PREFIX + "\n".join(funcs + slices(old,"old_") + slices(new,"new_")) + TEST
    args.out.mkdir(parents=True,exist_ok=True)
    source = args.out / "coherency.c"
    source.write_text(code)
    binary = args.out / "coherency"
    cmd = [args.cc,"-std=c11","-O2","-Wall","-Wextra","-fsanitize=address,undefined",
           "-fno-sanitize-recover=all",str(source),"-o",str(binary)]
    subprocess.run(cmd,check=True)
    run = subprocess.run([str(binary.resolve())],capture_output=True,text=True,
                         env={**os.environ,"ASAN_OPTIONS":"detect_leaks=0"},timeout=15)
    (args.out/"test.log").write_text(run.stdout+run.stderr)
    if run.returncode:
        raise RuntimeError(run.stdout+run.stderr)
    paths = [Path(__file__),source] + [d/n for d in (args.baseline,args.candidate) for n in names]
    result = {"status":"PASS","output":run.stdout.strip(),"compile_command":cmd,
              "source_sha256":{str(p.resolve()):hashlib.sha256(p.read_bytes()).hexdigest() for p in paths},
              "limits":"Bounded ownership/cache model; patch rendering stubbed; no hardware timing or full-game claim."}
    (args.out/"result.json").write_text(json.dumps(result,indent=2)+"\n")
    print(run.stdout,end="")


if __name__ == "__main__":
    main()
