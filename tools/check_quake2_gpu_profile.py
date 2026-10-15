#!/usr/bin/env python3
"""Test actual Q2 profiling helpers and SDK wait/copy ordering with fake MMIO."""
from pathlib import Path
import importlib.util
import hashlib
import json
import os
import subprocess
import sys

import re
def function(source, name):
    match = re.search(r'^(?:static inline |static |void )[^{;\n]*\b' + name + r'\(', source, re.M)
    assert match, name
    brace = source.index('{', match.end())
    pos, depth = brace + 1, 1
    while depth:
        depth += (source[pos] == '{') - (source[pos] == '}')
        pos += 1
    # The Quake2 owner opts into an out-of-line transport body; retain that
    # declaration in the extracted ordering fixture without importing SDK MMIO.
    return source[match.start():pos].replace(
        'OF_GPU_FLUSH_INLINE', '__attribute__((noinline))')

PREFIX = "\n#include <stdint.h>\n#include <stddef.h>\n#include <stdio.h>\n#include <string.h>\n#include <assert.h>\nstatic uint32_t now, timer_reads, hooks;\nstatic uint32_t status_values[32], ring_values[32], fence_values[32];\nstatic unsigned ns, is, nr, ir, nf, iff;\nstatic char events[1024]; static unsigned ne;\nstatic void event(char c) { assert(ne+1<sizeof events); events[ne++]=c; events[ne]=0; }\nstatic uint32_t status_read(void) { event('S'); now+=10; assert(is<ns); return status_values[is++]; }\nstatic uint32_t ring_read(void) { event('R'); now+=10; assert(ir<nr); return ring_values[ir++]; }\nstatic uint32_t fence_read(void) { event('F'); now+=10; assert(iff<nf); return fence_values[iff++]; }\n#if TEST_PROFILE\nstatic uint32_t fake_clock(void) { event('T'); timer_reads++; return now; }\n#endif\nstatic void cooperate(void) { event('H'); hooks++; now+=3; }\n#define OF_GPU_WAIT_HOOK() cooperate()\n#define OF_GPU_RING_SIZE 16384u\n#define OF_GPU_BATCH_BUFFER_BYTES 16384u\n#define OF_GPU_COMMAND_STREAM_BATCH_WORDS 4095u\n#define GPU_STATUS_DMA_BUSY 4u\n#define GPU_STATUS_DMA_DESC_FULL 64u\n#define GPU_STATUS_CPU_RING_MODE 256u\n#define GPU_STATUS_CPU_RING_OVERFLOW 512u\n#define GPU_CTRL_CPU_RING_PUBLISH 8u\n#define OF_PLATFORM_MISTER 2u\n#define GPU_STATUS status_read()\n#define GPU_RING_RDPTR ring_read()\n#define GPU_FENCE_REACHED fence_read()\nstatic uint32_t reg_port,reg_ctrl,reg_src,reg_len,reg_kick;\n#define GPU_RING_WRPTR reg_port\n#define GPU_CTRL reg_ctrl\n#define GPU_DMA_SRC reg_src\n#define GPU_DMA_LEN reg_len\n#define GPU_DMA_KICK reg_kick\nstatic uint32_t _gpu_batch_index,_gpu_batch_dma_addr,_gpu_batch_dma_base;\nstatic uint32_t storage[8192],*_gpu_batch_buf_base=storage,*_gpu_batch_buf=storage;\nstatic uint32_t _gpu_cmd_words,_gpu_unflushed_sync,_gpu_batch_inflight_mask;\nstatic uint32_t _gpu_wrptr,_gpu_known_rdptr;\nstatic const uint32_t _gpu_ring_mask=OF_GPU_RING_SIZE-1;\nstatic uint32_t _gpu_dbg_dma_waits,_gpu_dbg_dma_spin_iters;\nstatic uint32_t _gpu_dbg_ring_waits,_gpu_dbg_ring_spin_iters,_gpu_dbg_min_ring_free;\nstatic int _gpu_cpu_ring,_gpu_publish_uncached;\nstruct caps {unsigned platform_id;}; static struct caps cap;\nstatic const struct caps *of_get_caps(void) { return &cap; }\nstatic void *of_uncached(void *p) { return p; }\nstatic void _gpu_flush_cmd_cache_range(void *p,uint32_t n) { (void)p;(void)n;event('C'); }\nstatic void _gpu_drain_cmd_writeback(uint32_t n) { (void)n;event('D'); }\n"
TESTS = '\nstatic void reset(void) {\n    now=timer_reads=hooks=ns=is=nr=ir=nf=iff=ne=0;events[0]=0;\n    _gpu_wrptr=100;_gpu_known_rdptr=104;_gpu_cmd_words=0;\n    _gpu_batch_inflight_mask=_gpu_unflushed_sync=_gpu_batch_index=0;\n    _gpu_batch_dma_base=0x10000000;_gpu_batch_dma_addr=_gpu_batch_dma_base;\n    _gpu_batch_buf_base=storage;_gpu_batch_buf=storage;\n    _gpu_dbg_dma_waits=_gpu_dbg_dma_spin_iters=_gpu_dbg_ring_waits=_gpu_dbg_ring_spin_iters=0;\n    _gpu_dbg_min_ring_free=OF_GPU_RING_SIZE;\n    _gpu_cpu_ring=0;_gpu_publish_uncached=0;\n    reg_port=reg_ctrl=reg_src=reg_len=reg_kick=0;\n    OF_GPU_WAIT_PROFILE_RESET();\n}\nstatic void statuses(uint32_t a,uint32_t b,uint32_t c) {\n    status_values[0]=a;status_values[1]=b;status_values[2]=c;ns=3;\n}\nstatic void rings(uint32_t a,uint32_t b,uint32_t c) {\n    ring_values[0]=a;ring_values[1]=b;ring_values[2]=c;nr=3;\n}\nstatic void check_profile(uint32_t r,uint32_t d,uint32_t f,unsigned reads) {\n#if TEST_PROFILE\n    uint32_t rr,dd,ff;unsigned before=timer_reads;\n    gpu_wait_prof_read(&rr,&dd,&ff);gpu_wait_prof_read(&rr,&dd,&ff);\n    assert(timer_reads==before && rr==r && dd==d && ff==f);\n    assert(timer_reads==reads);\n#else\n    (void)r;(void)d;(void)f;(void)reads;assert(timer_reads==0);\n#endif\n}\nstatic void report(const char *name) {\n    /* Remove only added timer observations: GPU polls/hooks/state must match\n     * the unmodified-header control in both content and order. */\n    char trace[1024];unsigned j=0;for(unsigned i=0;i<ne;i++)if(events[i]!=\'T\')trace[j++]=events[i];trace[j]=0;\n    printf("%s %s %u %u %u %u %u %u %u %u %u %u %u %u\\n",name,trace,is,ir,iff,hooks,\n      _gpu_dbg_dma_waits,_gpu_dbg_dma_spin_iters,_gpu_dbg_ring_waits,_gpu_dbg_ring_spin_iters,\n      _gpu_batch_inflight_mask,_gpu_cmd_words,reg_ctrl,reg_port);\n}\nint main(void) {\n    reset();statuses(0,0,0);_gpu_batch_inflight_mask=3;_gpu_wait_dma_idle_debug();\n    assert(is==1 && hooks==0 && _gpu_batch_inflight_mask==0);check_profile(0,0,0,0);report("idle-ready");\n    reset();statuses(4,4,0);_gpu_batch_inflight_mask=3;_gpu_wait_dma_idle_debug();\n    assert(is==3 && hooks==2 && _gpu_dbg_dma_waits==1 && _gpu_dbg_dma_spin_iters==2);\n    check_profile(0,26,0,2);report("idle-blocked");\n    reset();_gpu_batch_inflight_mask=1;_gpu_wait_dma_desc_slot_debug();\n    assert(is==0);check_profile(0,0,0,0);report("descriptor-skip");\n    reset();statuses(0,0,0);_gpu_batch_inflight_mask=3;_gpu_wait_dma_desc_slot_debug();\n    assert(is==1);check_profile(0,0,0,0);report("descriptor-ready");\n    reset();statuses(64,64,0);_gpu_batch_inflight_mask=3;_gpu_wait_dma_desc_slot_debug();\n    assert(is==3 && hooks==2 && _gpu_batch_inflight_mask==3);check_profile(0,26,0,2);report("descriptor-blocked");\n    reset();_gpu_known_rdptr=200;_gpu_stream_reserve_words(4);\n    assert(is==0 && ir==0);check_profile(0,0,0,0);report("ring-cached-ready");\n    reset();statuses(0,0,0);rings(120,0,0);_gpu_ring_ensure(16);\n    assert(is==1 && ir==1 && hooks==0 && _gpu_dbg_ring_waits==1);\n    check_profile(0,0,0,0);report("ring-refreshed-ready");\n    reset();statuses(0,0,0);rings(104,108,120);_gpu_stream_reserve_words(4);\n    assert(is==1 && ir==3 && hooks==2 && _gpu_dbg_ring_spin_iters==2);\n    check_profile(26,0,0,2);report("ring-blocked");\n    /* Actual CPU-ring flush returns before DMA descriptor/cache submission,\n     * but reserve still reaches the ring-space wait. MMIO stores are retained. */\n    reset();_gpu_cpu_ring=1;_gpu_cmd_words=3;storage[0]=11;storage[1]=22;storage[2]=33;\n    statuses(256,0,0);rings(104,108,120);_gpu_ring_ensure(16);\n    assert(is==2 && ir==3 && hooks==2 && reg_port==33 && reg_ctrl==8 && _gpu_cmd_words==0);\n    check_profile(26,0,0,2);report("cpu-ring-transport");\n    /* Actual DMA flush: descriptor wait, reused-buffer wait, and ring wait\n     * are successive episodes. Their categories must not overlap. */\n    reset();_gpu_cmd_words=3;_gpu_batch_inflight_mask=3;\n    uint32_t seq[]={64,0,4,0,0};memcpy(status_values,seq,sizeof seq);ns=5;\n    rings(104,108,120);_gpu_ring_ensure(16);\n    assert(is==5 && ir==3 && hooks==4 && _gpu_dbg_dma_waits==2);\n    assert(reg_len==3 && reg_kick==1 && reg_src==0x10000000);\n    check_profile(26,26,0,6);report("dma-and-ring");\n    reset();fence_values[0]=7;nf=1;of_gpu_wait(7);\n    assert(iff==1 && hooks==0);check_profile(0,0,0,0);report("fence-ready");\n    reset();fence_values[0]=0xffffffff;fence_values[1]=0;fence_values[2]=1;nf=3;of_gpu_wait(1);\n    assert(iff==3 && hooks==2);check_profile(0,0,26,2);report("fence-token-wrap");\n    reset();now=0xfffffff0;statuses(0,0,0);rings(104,108,120);\n#if TEST_PROFILE\n    gpu_wait_prof_ticks[0]=0xfffffff0;\n#endif\n    _gpu_ring_ensure(16);check_profile(10,0,0,2);report("timer-counter-wrap");\n    /* Reset/read APIs do not touch timer/MMIO and reset all epochs together. */\n    unsigned nr0=timer_reads;OF_GPU_WAIT_PROFILE_RESET();\n    assert(timer_reads==nr0);check_profile(0,0,0,TEST_PROFILE?2:0);report("profile-reset");\n    return 0;\n}\n'
FUNCS = ['_gpu_select_batch_buffer', '_gpu_wait_dma_idle_debug', '_gpu_wait_dma_desc_slot_debug', '_gpu_ring_free_now', '_gpu_ring_free_known', '_gpu_note_ring_free', '_gpu_flush_cmd_stream', '_gpu_ring_ensure', '_gpu_stream_reserve_words', 'of_gpu_fence_reached', 'of_gpu_wait']

base, candidate, out = map(Path, sys.argv[1:])
out.mkdir(parents=True, exist_ok=True)
baseline = (base / 'src/sdk/include/of_gpu.h').read_text()
header = (candidate / 'src/sdk/include/of_gpu.h').read_text()
app = (candidate / 'src/quake2/openfpga/of_emit_q2.c').read_text()
hooks = (candidate / 'src/quake2/openfpga/of_gpu_profile_q2.h').read_text().replace('#include "of_timer.h"', '')
hooks = hooks.replace('of_time_us()', 'fake_clock()')
sdkhooks = header[header.index('/* Optional episode timing'):header.index('\n#ifndef OF_PC', header.index('/* Optional episode timing'))]

def run_c(name, text, profile=1):
    path = out / (name + '.c')
    path.write_text(text)
    cmd = ['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Wno-unused-function', '-DTEST_PROFILE='+str(profile), '-DOFQ2_GPU_PROFILE='+str(profile), str(path), '-o', str(out/name)]
    subprocess.run(cmd, check=True)
    run = subprocess.run([str(out/name)], capture_output=True, text=True, check=True)
    (out/(name+'.log')).write_text(run.stdout)
    return run.stdout

# Existing exhaustive episode tests, with Quake2's real profiling helpers.
# Copy hooks are checked separately below; disable them for these wait-only cases.
test_hooks = hooks + '''
#undef OF_GPU_SUBMIT_PROFILE_BEGIN
#undef OF_GPU_SUBMIT_PROFILE_END
#define OF_GPU_SUBMIT_PROFILE_BEGIN(cpu_ring) ((void)0)
#define OF_GPU_SUBMIT_PROFILE_END(cpu_ring, words) ((void)0)
#if TEST_PROFILE
#define gpu_wait_prof_ticks ofq2_profile_wait
static void gpu_wait_prof_read(uint32_t *r,uint32_t *d,uint32_t *f) {
    *r=ofq2_profile_wait[0]; *d=ofq2_profile_wait[1]; *f=ofq2_profile_wait[2];
}
#endif
'''
tests = TESTS.replace('    OF_GPU_WAIT_PROFILE_RESET();\n}', '    OF_GPU_WAIT_PROFILE_RESET();\n#if TEST_PROFILE\n    ofq2_profile_active=1;\n#endif\n}')
expected = None
for name, source, enabled in [('wait-baseline', baseline, 0), ('wait-off', header, 0), ('wait-on', header, 1)]:
    funcs = '\n'.join(function(source, n) for n in FUNCS).replace('__asm__ volatile("fence" ::: "memory");', '__asm__ volatile("" ::: "memory");')
    output = run_c(name, PREFIX + test_hooks + sdkhooks + funcs + tests, enabled)
    if expected is None: expected = output
    assert output == expected, name

prefix = PREFIX + hooks + sdkhooks
funcs = '\n'.join(function(header,n) for n in FUNCS).replace('__asm__ volatile("fence" ::: "memory");', '__asm__ volatile("" ::: "memory");')
copy_tests = r'''
int main(void) {
    ofq2_profile_reset();
    _gpu_cpu_ring=1;_gpu_batch_buf=storage;_gpu_cmd_words=19;
    status_values[0]=GPU_STATUS_CPU_RING_MODE;ns=1;
    for(unsigned i=0;i<19;i++)storage[i]=0x100+i;
    ofq2_profile_active=1;
    _gpu_flush_cmd_stream();
    assert(timer_reads==2 && ofq2_profile_batches==1 && ofq2_profile_words==19);
    assert(ofq2_profile_modes==2 && ofq2_profile_copy_us==10);
    assert(reg_port==0x112 && reg_ctrl==GPU_CTRL_CPU_RING_PUBLISH && _gpu_cmd_words==0);
    assert(ofq2_profile_wait[0]==0 && ofq2_profile_wait[1]==0 && ofq2_profile_wait[2]==0);
    _gpu_flush_cmd_stream();assert(timer_reads==2); /* empty flush */
    ofq2_profile_active=0;
    _gpu_cmd_words=1;status_values[1]=GPU_STATUS_CPU_RING_MODE;ns=2;
    _gpu_flush_cmd_stream();assert(timer_reads==2); /* frozen overlay */
    ofq2_profile_reset();ofq2_profile_active=1;
    _gpu_cpu_ring=0;_gpu_publish_uncached=0;_gpu_cmd_words=3;_gpu_batch_inflight_mask=0;
    _gpu_flush_cmd_stream();
    assert(timer_reads==4 && ofq2_profile_words==3 && ofq2_profile_batches==1 && ofq2_profile_modes==1);
    assert(reg_len==3 && reg_kick==1); /* DMA descriptor unaffected */
    ofq2_profile_reset();ofq2_profile_active=1;
    now=0xfffffff0;ofq2_profile_submit_begin();now=8;ofq2_profile_submit_end(1,4);
    assert(ofq2_profile_copy_us==24 && ofq2_profile_words==4);
    puts("PASS: CPU-ring batch, empty/frozen paths, DMA publication, timer wrap");
}
'''
run_c('copy', prefix + funcs + copy_tests)

public = app[app.index('#if OFQ2_GPU_PROFILE\n/* Windows end'):]
public = public.replace('of_time_us()', 'fake_clock()')
frame_prefix = '''#include <stdint.h>\n#include <stdio.h>\n#include <assert.h>\nstatic uint32_t now,reads;\nstatic uint32_t fake_clock(void){reads++;return now;}\nstatic uint32_t of_texture_budget_free(void){return 102400;}\n'''
frame_tests = r'''
int main(void) {
    ofq2_profile_reset();OFQ2_GPUProfileFrame(1);OFQ2_GPUProfileFrame(1);
    assert(reads==0);OFQ2_GPUProfileFrame(1);assert(ofq2_profile_active && reads==1);
    for(unsigned i=0;i<40;i++) {
        now+=50000;
        ofq2_profile_wait[0]+=1000;ofq2_profile_wait[1]+=2000;ofq2_profile_wait[2]+=3000;
        ofq2_profile_copy_us+=4000;ofq2_profile_words+=100;ofq2_profile_batches+=2;ofq2_profile_modes=2;
        OFQ2_GPUProfileFrame(1);
    }
    assert(ofq2_profile_valid);
    OFQ2_GPUProfileToggle();assert(ofq2_profile_visible && !ofq2_profile_active);
    assert(!strcmp(OFQ2_GPUProfileLine(0),"Q2 P1 GPU SNAPSHOT"));
    assert(!strcmp(OFQ2_GPUProfileLine(1),"FPS 20.0 FRAME 50.0 MS"));
    assert(!strcmp(OFQ2_GPUProfileLine(2),"RING 1.0 DMA 2.0 MS"));
    assert(!strcmp(OFQ2_GPUProfileLine(3),"FENC 3.0 COPY 4.0 MS"));
    assert(!strcmp(OFQ2_GPUProfileLine(4),"WORDS 100 BATCH 2 / FRAME"));
    assert(!strcmp(OFQ2_GPUProfileLine(5),"MODE CPU TEX FREE 100K"));
    unsigned before=reads;now+=100000;OFQ2_GPUProfileFrame(1);assert(reads==before);
    OFQ2_GPUProfileToggle();OFQ2_GPUProfileFrame(1);OFQ2_GPUProfileFrame(1);OFQ2_GPUProfileFrame(1);
    assert(ofq2_profile_active && reads==before+1);
    now+=5000000;OFQ2_GPUProfileFrame(1); /* reject long pause, keep last valid */
    assert(!strcmp(ofq2_profile_lines[1],"FPS 20.0 FRAME 50.0 MS"));
    OFQ2_GPUProfileFrame(0);assert(!ofq2_profile_valid && !ofq2_profile_active);
    /* A two-second window spanning the 32-bit microsecond timer wrap. */
    OFQ2_GPUProfileFrame(1);OFQ2_GPUProfileFrame(1);now=0xfffffff0;OFQ2_GPUProfileFrame(1);
    now+=2000000;OFQ2_GPUProfileFrame(1);assert(ofq2_profile_valid);
    puts("PASS: per-frame units, game/menu reset, frozen overlay, warmup, pause and timer wrap");
}
'''
run_c('window', frame_prefix + hooks + public + frame_tests)
input_source = (candidate/'src/quake2/openfpga/input_of.c').read_text()
chord_start = input_source.index('\tbuttons = pad.buttons;')
# Keep this fixture scoped to the profiling block, independent of the normal
# pad dispatch and held-button suppression that follow it.
chord_end = input_source.index('\n#endif', chord_start) + len('\n#endif')
chord = input_source[chord_start:chord_end]
run_c('input', r'''
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#define OF_BTN_SELECT 1u
#define OF_BTN_L1 2u
#define OF_BTN_R1 4u
static int ofq2_profile_chord, toggles;
static uint32_t ofq2_profile_suppressed;
static struct { uint32_t buttons; } pad;
static void OFQ2_GPUProfileToggle(void) { toggles++; }
static uint32_t filtered(uint32_t incoming) { uint32_t buttons;pad.buttons=incoming;
''' + chord + r'''
return buttons; }
int main(void) {
    assert(filtered(6)==6 && toggles==0);
    assert(filtered(7)==0 && toggles==1);
    assert(filtered(7)==0 && toggles==1);
    assert(filtered(6)==0 && toggles==1); /* suppress until each key released */
    assert(filtered(4)==0 && toggles==1);
    assert(filtered(0)==0 && toggles==1);
    assert(filtered(6)==6 && toggles==1);
    assert(filtered(7)==0 && toggles==2);
    assert(filtered(8)==8 && toggles==2); /* unrelated game key survives */
    puts("PASS: chord edge, hold, staggered release, repeat, other buttons");
}
''')
clean = subprocess.run(['make', '-n', '-C', str(candidate/'src/quake2'), 'GPU_PROFILE=1', 'clean'], capture_output=True, text=True, check=True)
assert 'build/pocket/quake2' not in clean.stdout
assert 'build/diagnostics/quake2-gpuprofile.elf' in clean.stdout
invalid = subprocess.run(['make', '-n', '-C', str(candidate/'src/quake2'), 'GPU_PROFILE=2', 'clean'], capture_output=True, text=True)
assert invalid.returncode and 'GPU_PROFILE must be 0 or 1' in invalid.stderr
result = {'passed': True, 'wait_poll_and_state_order_unchanged': True,
          'diagnostic_clean_preserves_normal_package': True,
          'invalid_profile_mode_rejected': True,
          'ready_path_wait_timer_reads': 0, 'timer_reads_per_blocked_episode': 2,
          'batch_timer_reads': 2, 'copy_timer_not_per_word': True,
          'frozen_overlay_no_collection': True, 'counter_and_clock_wrap_tested': True,
          'limits': ['Fake MMIO/clock tests establish accounting and ordering, not physical timing or FPS.',
                     'CPU COPY includes loads, MMIO stores, status check and publish; DMA COPY covers visibility preparation.',
                     'Wait counters omit texture/LUT uploads, translucency table waits, nonblocking probes and kernel presentation waits.'],
          'hashes': {str(p.relative_to(candidate)): hashlib.sha256(p.read_bytes()).hexdigest() for p in [candidate/'src/sdk/include/of_gpu.h',candidate/'src/quake2/openfpga/of_gpu_profile_q2.h',candidate/'src/quake2/openfpga/of_emit_q2.c']}}
(out/'results.json').write_text(json.dumps(result,indent=2)+'\n')
print(json.dumps(result,indent=2))
