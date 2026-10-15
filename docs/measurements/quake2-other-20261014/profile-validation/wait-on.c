
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
static uint32_t now, timer_reads, hooks;
static uint32_t status_values[32], ring_values[32], fence_values[32];
static unsigned ns, is, nr, ir, nf, iff;
static char events[1024]; static unsigned ne;
static void event(char c) { assert(ne+1<sizeof events); events[ne++]=c; events[ne]=0; }
static uint32_t status_read(void) { event('S'); now+=10; assert(is<ns); return status_values[is++]; }
static uint32_t ring_read(void) { event('R'); now+=10; assert(ir<nr); return ring_values[ir++]; }
static uint32_t fence_read(void) { event('F'); now+=10; assert(iff<nf); return fence_values[iff++]; }
#if TEST_PROFILE
static uint32_t fake_clock(void) { event('T'); timer_reads++; return now; }
#endif
static void cooperate(void) { event('H'); hooks++; now+=3; }
#define OF_GPU_WAIT_HOOK() cooperate()
#define OF_GPU_RING_SIZE 16384u
#define OF_GPU_BATCH_BUFFER_BYTES 16384u
#define OF_GPU_COMMAND_STREAM_BATCH_WORDS 4095u
#define GPU_STATUS_DMA_BUSY 4u
#define GPU_STATUS_DMA_DESC_FULL 64u
#define GPU_STATUS_CPU_RING_MODE 256u
#define GPU_STATUS_CPU_RING_OVERFLOW 512u
#define GPU_CTRL_CPU_RING_PUBLISH 8u
#define OF_PLATFORM_MISTER 2u
#define GPU_STATUS status_read()
#define GPU_RING_RDPTR ring_read()
#define GPU_FENCE_REACHED fence_read()
static uint32_t reg_port,reg_ctrl,reg_src,reg_len,reg_kick;
#define GPU_RING_WRPTR reg_port
#define GPU_CTRL reg_ctrl
#define GPU_DMA_SRC reg_src
#define GPU_DMA_LEN reg_len
#define GPU_DMA_KICK reg_kick
static uint32_t _gpu_batch_index,_gpu_batch_dma_addr,_gpu_batch_dma_base;
static uint32_t storage[8192],*_gpu_batch_buf_base=storage,*_gpu_batch_buf=storage;
static uint32_t _gpu_cmd_words,_gpu_unflushed_sync,_gpu_batch_inflight_mask;
static uint32_t _gpu_wrptr,_gpu_known_rdptr;
static const uint32_t _gpu_ring_mask=OF_GPU_RING_SIZE-1;
static uint32_t _gpu_dbg_dma_waits,_gpu_dbg_dma_spin_iters;
static uint32_t _gpu_dbg_ring_waits,_gpu_dbg_ring_spin_iters,_gpu_dbg_min_ring_free;
static int _gpu_cpu_ring,_gpu_publish_uncached;
struct caps {unsigned platform_id;}; static struct caps cap;
static const struct caps *of_get_caps(void) { return &cap; }
static void *of_uncached(void *p) { return p; }
static void _gpu_flush_cmd_cache_range(void *p,uint32_t n) { (void)p;(void)n;event('C'); }
static void _gpu_drain_cmd_writeback(uint32_t n) { (void)n;event('D'); }
/* Optional GPU transport diagnostics. Included only by the GPU-owner TU.
 * The normal build compiles out all state, hooks, timers and UI calls. */
#ifndef OF_GPU_PROFILE_Q2_H
#define OF_GPU_PROFILE_Q2_H
#ifndef OFQ2_GPU_PROFILE
#define OFQ2_GPU_PROFILE 0
#endif
#if OFQ2_GPU_PROFILE
#include <stdint.h>
#include <string.h>


static int ofq2_profile_active, ofq2_profile_visible, ofq2_profile_valid;
static uint32_t ofq2_profile_started[3], ofq2_profile_wait[3];
static uint32_t ofq2_profile_copy_start, ofq2_profile_copy_us;
static uint32_t ofq2_profile_words, ofq2_profile_batches, ofq2_profile_modes;
static uint32_t ofq2_profile_window, ofq2_profile_frames;
static unsigned ofq2_profile_warmup;
static char ofq2_profile_lines[6][40];

static void ofq2_profile_counters_clear(void)
{
    memset(ofq2_profile_wait, 0, sizeof(ofq2_profile_wait));
    ofq2_profile_copy_us = ofq2_profile_words = ofq2_profile_batches = 0;
    ofq2_profile_modes = 0;
    ofq2_profile_frames = 0;
}
static void ofq2_profile_reset(void)
{
    ofq2_profile_counters_clear();
    ofq2_profile_active = 0;
    ofq2_profile_visible = 0;
    ofq2_profile_valid = 0;
    ofq2_profile_warmup = 2;
}
static inline void ofq2_profile_wait_begin(unsigned kind, int first)
{
    if (first && ofq2_profile_active)
        ofq2_profile_started[kind] = fake_clock();
}
static inline void ofq2_profile_wait_end(unsigned kind, int waited)
{
    if (waited && ofq2_profile_active)
        ofq2_profile_wait[kind] += fake_clock() - ofq2_profile_started[kind];
}
static inline void ofq2_profile_submit_begin(void)
{
    if (ofq2_profile_active) ofq2_profile_copy_start = fake_clock();
}
static inline void ofq2_profile_submit_end(unsigned cpu_ring, uint32_t words)
{
    if (!ofq2_profile_active) return;
    ofq2_profile_copy_us += fake_clock() - ofq2_profile_copy_start;
    ofq2_profile_words += words;
    ofq2_profile_batches++;
    ofq2_profile_modes |= 1u << cpu_ring;
}
#define OF_GPU_WAIT_PROFILE_BEGIN(kind, first) ofq2_profile_wait_begin(kind, first)
#define OF_GPU_WAIT_PROFILE_END(kind, waited) ofq2_profile_wait_end(kind, waited)
#define OF_GPU_WAIT_PROFILE_RESET() ofq2_profile_reset()
#define OF_GPU_SUBMIT_PROFILE_BEGIN(cpu_ring) ofq2_profile_submit_begin()
#define OF_GPU_SUBMIT_PROFILE_END(cpu_ring, words) ofq2_profile_submit_end(cpu_ring, words)
#endif
#endif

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
/* Optional episode timing, defined before inclusion by diagnostic builds.
 * BEGIN receives true only on the first failed poll; END receives whether
 * any poll failed. Hooks must evaluate those predicates before reading a
 * timer, must not re-enter GPU APIs, and run on the calling thread only.
 * Ring timing excludes preceding submission/DMA waits. These hooks do not
 * cover MMIO store latency, texture/LUT uploads, nonblocking reserve probes,
 * or application/kernel presentation waits. Defaults generate no code. */
#define OF_GPU_WAIT_PROFILE_RING   0u
#define OF_GPU_WAIT_PROFILE_DMA    1u
#define OF_GPU_WAIT_PROFILE_FENCE  2u
#ifndef OF_GPU_WAIT_PROFILE_BEGIN
#define OF_GPU_WAIT_PROFILE_BEGIN(kind, first) ((void)0)
#endif
#ifndef OF_GPU_WAIT_PROFILE_END
#define OF_GPU_WAIT_PROFILE_END(kind, waited) ((void)0)
#endif
#ifndef OF_GPU_WAIT_PROFILE_RESET
#define OF_GPU_WAIT_PROFILE_RESET() ((void)0)
#endif

/* Optional per-batch transport timing. CPU-ring timing includes the staged
 * loads, MMIO stores, status check and publish. DMA timing covers source
 * visibility preparation only; descriptor/idle waits are separate wait hooks.
 * Neither hook runs per word; defaults generate no code. */
#ifndef OF_GPU_SUBMIT_PROFILE_BEGIN
#define OF_GPU_SUBMIT_PROFILE_BEGIN(cpu_ring) ((void)0)
#endif
#ifndef OF_GPU_SUBMIT_PROFILE_END
#define OF_GPU_SUBMIT_PROFILE_END(cpu_ring, words) ((void)0)
#endif
static inline void _gpu_select_batch_buffer(uint32_t index) {
    _gpu_batch_index = index & 1u;
    _gpu_batch_dma_addr = _gpu_batch_dma_base +
        (_gpu_batch_index * OF_GPU_BATCH_BUFFER_BYTES);
    _gpu_batch_buf = _gpu_batch_buf_base +
        (_gpu_batch_index * (OF_GPU_BATCH_BUFFER_BYTES / sizeof(uint32_t)));
}
static inline void _gpu_wait_dma_idle_debug(void) {
    /* Bounded like of_gpu_wait: a wedged doorbell DMA otherwise spins
     * here forever with no diagnostic. */
    uint32_t dma_spins = 0;
    while (GPU_STATUS & GPU_STATUS_DMA_BUSY) {
        OF_GPU_WAIT_PROFILE_BEGIN(OF_GPU_WAIT_PROFILE_DMA, dma_spins == 0u);
        OF_GPU_WAIT_HOOK();
        if (++dma_spins == 50000000u)
            __builtin_trap();  /* → fatal_trap dumps GPU state */
    }
    OF_GPU_WAIT_PROFILE_END(OF_GPU_WAIT_PROFILE_DMA, dma_spins != 0u);
    _gpu_batch_inflight_mask = 0;
    if (dma_spins) {
        _gpu_dbg_dma_waits++;
        _gpu_dbg_dma_spin_iters += dma_spins;
    }
}
static inline void _gpu_wait_dma_desc_slot_debug(void) {
    /* The descriptor FIFO is 2 deep and only our two staging buffers
     * ever occupy it: with at most one batch inflight a slot is free by
     * construction — skip the ~20-cycle uncached GPU_STATUS read. */
    if ((_gpu_batch_inflight_mask & (_gpu_batch_inflight_mask - 1u)) == 0u)
        return;

    uint32_t dma_spins = 0;
    while (GPU_STATUS & GPU_STATUS_DMA_DESC_FULL) {
        OF_GPU_WAIT_PROFILE_BEGIN(OF_GPU_WAIT_PROFILE_DMA, dma_spins == 0u);
        OF_GPU_WAIT_HOOK();
        if (++dma_spins == 50000000u)
            __builtin_trap();  /* wedged DMA queue — see of_gpu_wait */
    }
    OF_GPU_WAIT_PROFILE_END(OF_GPU_WAIT_PROFILE_DMA, dma_spins != 0u);
    if (dma_spins) {
        _gpu_dbg_dma_waits++;
        _gpu_dbg_dma_spin_iters += dma_spins;
    }
}
static inline uint32_t _gpu_ring_free_now(void) {
    uint32_t rdptr = GPU_RING_RDPTR;
    _gpu_known_rdptr = rdptr;
    return (rdptr - _gpu_wrptr - 4) & _gpu_ring_mask;
}
static inline uint32_t _gpu_ring_free_known(void) {
    return (_gpu_known_rdptr - _gpu_wrptr - 4) & _gpu_ring_mask;
}
static inline void _gpu_note_ring_free(uint32_t ring_free) {
    if (ring_free < _gpu_dbg_min_ring_free)
        _gpu_dbg_min_ring_free = ring_free;
}
static __attribute__((noinline)) void _gpu_flush_cmd_stream(void) {
    if (_gpu_cmd_words == 0)
        return;
    if (_gpu_batch_buf == NULL)
        __builtin_trap();

    uint32_t submit_words = _gpu_cmd_words;
    uint32_t submit_index = _gpu_batch_index;

    if (_gpu_cpu_ring) {
        OF_GPU_SUBMIT_PROFILE_BEGIN(1);
        /* Space for the complete batch was reserved before staging it. The
         * published pointer moves only after every word reaches ring BRAM. */
        /* Load four words before their MMIO stores to avoid load/use bubbles.
         * Four groups per iteration amortize the branch without keeping a
         * whole 16-word cache line live in registers. */
        const uint32_t *src = _gpu_batch_buf;
        volatile uint32_t *const port = &GPU_RING_WRPTR;
        uint32_t remaining = submit_words;
        while (remaining >= 16u) {
            {
                uint32_t w0 = src[0];
                uint32_t w1 = src[1];
                uint32_t w2 = src[2];
                uint32_t w3 = src[3];
                *port = w0;
                *port = w1;
                *port = w2;
                *port = w3;
            }
            {
                uint32_t w0 = src[4];
                uint32_t w1 = src[5];
                uint32_t w2 = src[6];
                uint32_t w3 = src[7];
                *port = w0;
                *port = w1;
                *port = w2;
                *port = w3;
            }
            {
                uint32_t w0 = src[8];
                uint32_t w1 = src[9];
                uint32_t w2 = src[10];
                uint32_t w3 = src[11];
                *port = w0;
                *port = w1;
                *port = w2;
                *port = w3;
            }
            {
                uint32_t w0 = src[12];
                uint32_t w1 = src[13];
                uint32_t w2 = src[14];
                uint32_t w3 = src[15];
                *port = w0;
                *port = w1;
                *port = w2;
                *port = w3;
            }
            src += 16;
            remaining -= 16;
        }
        while (remaining--) {
            *port = *src++;
        }
        uint32_t status = GPU_STATUS;
        if ((status & (GPU_STATUS_CPU_RING_MODE | GPU_STATUS_CPU_RING_OVERFLOW))
            != GPU_STATUS_CPU_RING_MODE)
            __builtin_trap();
        GPU_CTRL = GPU_CTRL_CPU_RING_PUBLISH;
        OF_GPU_SUBMIT_PROFILE_END(1, submit_words);
        _gpu_cmd_words = 0;
        _gpu_unflushed_sync = 0;
        _gpu_batch_inflight_mask = 0;
        _gpu_select_batch_buffer(submit_index ^ 1u);
        return;
    }

    /* Publish the staged commands to DRAM — path is per-platform.
     *
     * MiSTer: the doorbell DMA has GPU-over-CPU priority at the SDRAM
     * arbiter, so a dirty line whose cbo.flush writeback hasn't physically
     * landed is read back by the GPU as the line's PREVIOUS content —
     * valid-looking command words from two submissions ago in the same
     * staging slot (screen-visible as stale replayed draws + contiguous
     * missing column runs; same failure class as the HW-confirmed
     * white-texel bug).  Uncached stores are ordered by construction:
     * each completes on its AXI B-response through the same
     * single-outstanding fabric the GPU's pull reads, so when the kick
     * lands every word is in SDRAM.  The cached copy stays valid for the
     * CPU (no invalidate), so emission reads/writes stay fast.
     *
     * Pocket: the arbiter doesn't starve the writeback, so the cached
     * cbo.flush + same-master readback drain is already correct there —
     * and far faster than re-writing every command word through the
     * single-outstanding uncached alias (thousands of serialized stores
     * per heavy frame = visible frame-rate loss on the handheld). */
    OF_GPU_SUBMIT_PROFILE_BEGIN(0);
    if (_gpu_publish_uncached < 0)
        _gpu_publish_uncached =
            (of_get_caps()->platform_id == OF_PLATFORM_MISTER);
    if (_gpu_publish_uncached) {
        volatile uint32_t *dst =
            (volatile uint32_t *)of_uncached(_gpu_batch_buf);
        for (uint32_t w = 0; w < submit_words; w++)
            dst[w] = _gpu_batch_buf[w];
        __asm__ volatile("" ::: "memory");
    } else {
        _gpu_flush_cmd_cache_range(_gpu_batch_buf, submit_words * 4u);
        _gpu_drain_cmd_writeback(submit_words * 4u);
    }
    OF_GPU_SUBMIT_PROFILE_END(0, submit_words);
    _gpu_wait_dma_desc_slot_debug();

    /* The publish above is the data-visibility barrier.  The GPU MMIO
     * doorbell registers sit on a single in-order peripheral path, so
     * extra CPU fences between these volatile writes only add latency. */
    GPU_DMA_SRC  = _gpu_batch_dma_addr;
    GPU_DMA_LEN  = submit_words;
    GPU_DMA_KICK = 1;
    __asm__ volatile("" ::: "memory");

    _gpu_batch_inflight_mask |= (1u << submit_index);
    _gpu_cmd_words = 0;
    _gpu_unflushed_sync = 0;

    uint32_t next_index = submit_index ^ 1u;
    if (_gpu_batch_inflight_mask & (1u << next_index))
        _gpu_wait_dma_idle_debug();
    _gpu_select_batch_buffer(next_index);
}
static inline void _gpu_ring_ensure(uint32_t bytes) {
    if (bytes > (OF_GPU_RING_SIZE - 4u))
        __builtin_trap();

    uint32_t ring_free = _gpu_ring_free_known();
    _gpu_note_ring_free(ring_free);
    if (ring_free >= bytes)
        return;

    /* Slow path: if commands are only staged in SDRAM, first publish them
     * through the doorbell DMA so the GPU has something to drain. */
    _gpu_flush_cmd_stream();
    _gpu_wait_dma_idle_debug();

    {
        /* Bounded like of_gpu_wait: if the GPU stops draining the ring
         * (starved bus, wedged pipeline), the old unbounded spin froze
         * the machine here silently — the ring fills within one frame,
         * so a hang lands in this wait long before any fence wait. */
        uint32_t ring_spins = 0;
        do {
            ring_free = _gpu_ring_free_now();
            _gpu_note_ring_free(ring_free);
            if (ring_free >= bytes)
                break;
            OF_GPU_WAIT_PROFILE_BEGIN(OF_GPU_WAIT_PROFILE_RING, ring_spins == 0u);
            OF_GPU_WAIT_HOOK();
            if (++ring_spins == 50000000u)
                __builtin_trap();  /* → fatal_trap dumps GPU state */
        } while (1);
        OF_GPU_WAIT_PROFILE_END(OF_GPU_WAIT_PROFILE_RING, ring_spins != 0u);
        _gpu_dbg_ring_waits++;
        _gpu_dbg_ring_spin_iters += ring_spins;
    }
}
static inline void _gpu_stream_reserve_words(uint32_t words) {
    if (words == 0)
        return;
    if (_gpu_batch_buf == NULL || words > OF_GPU_COMMAND_STREAM_BATCH_WORDS)
        __builtin_trap();
    if (_gpu_cmd_words + words > OF_GPU_COMMAND_STREAM_BATCH_WORDS)
        _gpu_flush_cmd_stream();
    _gpu_ring_ensure(words * 4u);
}
static inline int of_gpu_fence_reached(uint32_t token) {
    return (int32_t)(GPU_FENCE_REACHED - token) >= 0;
}
static inline void of_gpu_wait(uint32_t token) {
    /* Bounded spin — if the GPU hangs (fb_acc never flushes, tex cache
     * stuck in fill, pipeline deadlocked), the old unbounded spin
     * silently froze the machine with no diagnostic.  Timeout triggers
     * an illegal-instruction trap so fatal_trap dumps the GPU state;
     * the registers to inspect on the trap side are:
     *   GPU_STATUS    (0x14) — busy, ring_empty, DMA state/queue
     *   GPU_RING_RDPTR (0x10) — where the GPU last stopped fetching
     *
     * Uses a plain iteration counter rather than a cycle CSR: this
     * VexiiRiscv build is compiled without --performance-counters so
     * rdcycle / mcycle both trap illegal-instruction (mtval=0xc8002873
     * / 0xb8002873 observed).  Iteration count of 50M with a ~10-cycle
     * body gives roughly ~5 s of wait at 100 MHz — generous enough
     * that normal fence completions always beat it, tight enough that
     * a genuine hang surfaces quickly. */
    uint32_t spins = 50000000u;
    while (!of_gpu_fence_reached(token)) {
        OF_GPU_WAIT_PROFILE_BEGIN(OF_GPU_WAIT_PROFILE_FENCE, spins == 50000000u);
        OF_GPU_WAIT_HOOK();
        if (--spins == 0) {
            __builtin_trap();  /* → illegal-instruction trap, mcause=2 */
        }
    }
    OF_GPU_WAIT_PROFILE_END(OF_GPU_WAIT_PROFILE_FENCE, spins != 50000000u);
}
static void reset(void) {
    now=timer_reads=hooks=ns=is=nr=ir=nf=iff=ne=0;events[0]=0;
    _gpu_wrptr=100;_gpu_known_rdptr=104;_gpu_cmd_words=0;
    _gpu_batch_inflight_mask=_gpu_unflushed_sync=_gpu_batch_index=0;
    _gpu_batch_dma_base=0x10000000;_gpu_batch_dma_addr=_gpu_batch_dma_base;
    _gpu_batch_buf_base=storage;_gpu_batch_buf=storage;
    _gpu_dbg_dma_waits=_gpu_dbg_dma_spin_iters=_gpu_dbg_ring_waits=_gpu_dbg_ring_spin_iters=0;
    _gpu_dbg_min_ring_free=OF_GPU_RING_SIZE;
    _gpu_cpu_ring=0;_gpu_publish_uncached=0;
    reg_port=reg_ctrl=reg_src=reg_len=reg_kick=0;
    OF_GPU_WAIT_PROFILE_RESET();
#if TEST_PROFILE
    ofq2_profile_active=1;
#endif
}
static void statuses(uint32_t a,uint32_t b,uint32_t c) {
    status_values[0]=a;status_values[1]=b;status_values[2]=c;ns=3;
}
static void rings(uint32_t a,uint32_t b,uint32_t c) {
    ring_values[0]=a;ring_values[1]=b;ring_values[2]=c;nr=3;
}
static void check_profile(uint32_t r,uint32_t d,uint32_t f,unsigned reads) {
#if TEST_PROFILE
    uint32_t rr,dd,ff;unsigned before=timer_reads;
    gpu_wait_prof_read(&rr,&dd,&ff);gpu_wait_prof_read(&rr,&dd,&ff);
    assert(timer_reads==before && rr==r && dd==d && ff==f);
    assert(timer_reads==reads);
#else
    (void)r;(void)d;(void)f;(void)reads;assert(timer_reads==0);
#endif
}
static void report(const char *name) {
    /* Remove only added timer observations: GPU polls/hooks/state must match
     * the unmodified-header control in both content and order. */
    char trace[1024];unsigned j=0;for(unsigned i=0;i<ne;i++)if(events[i]!='T')trace[j++]=events[i];trace[j]=0;
    printf("%s %s %u %u %u %u %u %u %u %u %u %u %u %u\n",name,trace,is,ir,iff,hooks,
      _gpu_dbg_dma_waits,_gpu_dbg_dma_spin_iters,_gpu_dbg_ring_waits,_gpu_dbg_ring_spin_iters,
      _gpu_batch_inflight_mask,_gpu_cmd_words,reg_ctrl,reg_port);
}
int main(void) {
    reset();statuses(0,0,0);_gpu_batch_inflight_mask=3;_gpu_wait_dma_idle_debug();
    assert(is==1 && hooks==0 && _gpu_batch_inflight_mask==0);check_profile(0,0,0,0);report("idle-ready");
    reset();statuses(4,4,0);_gpu_batch_inflight_mask=3;_gpu_wait_dma_idle_debug();
    assert(is==3 && hooks==2 && _gpu_dbg_dma_waits==1 && _gpu_dbg_dma_spin_iters==2);
    check_profile(0,26,0,2);report("idle-blocked");
    reset();_gpu_batch_inflight_mask=1;_gpu_wait_dma_desc_slot_debug();
    assert(is==0);check_profile(0,0,0,0);report("descriptor-skip");
    reset();statuses(0,0,0);_gpu_batch_inflight_mask=3;_gpu_wait_dma_desc_slot_debug();
    assert(is==1);check_profile(0,0,0,0);report("descriptor-ready");
    reset();statuses(64,64,0);_gpu_batch_inflight_mask=3;_gpu_wait_dma_desc_slot_debug();
    assert(is==3 && hooks==2 && _gpu_batch_inflight_mask==3);check_profile(0,26,0,2);report("descriptor-blocked");
    reset();_gpu_known_rdptr=200;_gpu_stream_reserve_words(4);
    assert(is==0 && ir==0);check_profile(0,0,0,0);report("ring-cached-ready");
    reset();statuses(0,0,0);rings(120,0,0);_gpu_ring_ensure(16);
    assert(is==1 && ir==1 && hooks==0 && _gpu_dbg_ring_waits==1);
    check_profile(0,0,0,0);report("ring-refreshed-ready");
    reset();statuses(0,0,0);rings(104,108,120);_gpu_stream_reserve_words(4);
    assert(is==1 && ir==3 && hooks==2 && _gpu_dbg_ring_spin_iters==2);
    check_profile(26,0,0,2);report("ring-blocked");
    /* Actual CPU-ring flush returns before DMA descriptor/cache submission,
     * but reserve still reaches the ring-space wait. MMIO stores are retained. */
    reset();_gpu_cpu_ring=1;_gpu_cmd_words=3;storage[0]=11;storage[1]=22;storage[2]=33;
    statuses(256,0,0);rings(104,108,120);_gpu_ring_ensure(16);
    assert(is==2 && ir==3 && hooks==2 && reg_port==33 && reg_ctrl==8 && _gpu_cmd_words==0);
    check_profile(26,0,0,2);report("cpu-ring-transport");
    /* Actual DMA flush: descriptor wait, reused-buffer wait, and ring wait
     * are successive episodes. Their categories must not overlap. */
    reset();_gpu_cmd_words=3;_gpu_batch_inflight_mask=3;
    uint32_t seq[]={64,0,4,0,0};memcpy(status_values,seq,sizeof seq);ns=5;
    rings(104,108,120);_gpu_ring_ensure(16);
    assert(is==5 && ir==3 && hooks==4 && _gpu_dbg_dma_waits==2);
    assert(reg_len==3 && reg_kick==1 && reg_src==0x10000000);
    check_profile(26,26,0,6);report("dma-and-ring");
    reset();fence_values[0]=7;nf=1;of_gpu_wait(7);
    assert(iff==1 && hooks==0);check_profile(0,0,0,0);report("fence-ready");
    reset();fence_values[0]=0xffffffff;fence_values[1]=0;fence_values[2]=1;nf=3;of_gpu_wait(1);
    assert(iff==3 && hooks==2);check_profile(0,0,26,2);report("fence-token-wrap");
    reset();now=0xfffffff0;statuses(0,0,0);rings(104,108,120);
#if TEST_PROFILE
    gpu_wait_prof_ticks[0]=0xfffffff0;
#endif
    _gpu_ring_ensure(16);check_profile(10,0,0,2);report("timer-counter-wrap");
    /* Reset/read APIs do not touch timer/MMIO and reset all epochs together. */
    unsigned nr0=timer_reads;OF_GPU_WAIT_PROFILE_RESET();
    assert(timer_reads==nr0);check_profile(0,0,0,TEST_PROFILE?2:0);report("profile-reset");
    return 0;
}
