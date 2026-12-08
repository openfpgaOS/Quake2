/* The runner inserts real app/SDK functions at FUNCTION_INSERTION below.
 * MMIO, cache maintenance and hardware consumption are bounded host models.
 * This validates transport selection and reset state, not hardware timing. */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define OF_GPU_RING_SIZE 16384u
#define OF_GPU_BATCH_BUFFER_BYTES 16384u
#define OF_GPU_BATCH_BUF_BYTES 32768u
#define OF_GPU_PALOOKUP_STRIDE 16384u
#define OF_GPU_PALOOKUP_BYTES (16u * OF_GPU_PALOOKUP_STRIDE)
#define GPU_STATUS_DMA_BUSY 4u
#define GPU_STATUS_CPU_RING_CAP 128u
#define GPU_STATUS_CPU_RING_MODE 256u
#define GPU_STATUS_CPU_RING_OVERFLOW 512u
#define GPU_CTRL_CPU_RING_PUBLISH 8u
#define GPU_CTRL_CPU_RING_SELECT 16u
#define OF_PLATFORM_MISTER 2u

struct of_capabilities {
    uint32_t gpu_base, sdram_base, sdram_size, sdram_uncached_base, platform_id;
};
static struct of_capabilities caps;
static uint32_t _gpu_base, _gpu_wrptr, _gpu_known_rdptr, _gpu_fence_next;
static uint32_t _gpu_cmd_words, _gpu_batch_dma_base, _gpu_batch_dma_addr;
static uint32_t _gpu_batch_index, _gpu_batch_inflight_mask, _gpu_unflushed_sync;
static uint32_t _gpu_palookup_dma_base, _gpu_dbg_dma_waits, _gpu_dbg_dma_spin_iters;
static uint32_t _gpu_dbg_ring_waits, _gpu_dbg_ring_spin_iters, _gpu_dbg_min_ring_free;
static uint32_t _gpu_state_valid;
static int _gpu_cpu_ring, _gpu_span_hdr_valid, _gpu_publish_uncached;
static uint32_t _gpu_batch_storage[2][4096] __attribute__((aligned(16384)));
static uint8_t _gpu_palookup_storage[OF_GPU_PALOOKUP_BYTES]
    __attribute__((aligned(16384)));
static uint32_t *_gpu_batch_buf_base, *_gpu_batch_buf;
static volatile uint32_t ctrl, pal, texflush, ring_port, dma_src, dma_len, dma_kick;
static uint32_t completed, status;
static unsigned deny_selection, status_reads, cache_flushes, cache_drains;
static unsigned dma_waits, legacy_dma, checks, cases;

#define GPU_CTRL ctrl
#define GPU_PALOOKUP_BASE pal
#define GPU_TEX_FLUSH texflush
#define GPU_FENCE_REACHED completed
#define GPU_RING_WRPTR ring_port
#define GPU_DMA_SRC dma_src
#define GPU_DMA_LEN dma_len
#define GPU_DMA_KICK dma_kick
static uint32_t status_read(void) {
    status_reads++;
    if (ctrl == GPU_CTRL_CPU_RING_SELECT && !deny_selection)
        status |= GPU_STATUS_CPU_RING_MODE;
    return status;
}
#define GPU_STATUS status_read()
static const struct of_capabilities *of_get_caps(void) { return &caps; }
static void *of_uncached(void *p) { return p; }
static void _gpu_flush_cmd_cache_range(void *p, uint32_t n) {
    (void)p; (void)n; cache_flushes++;
}
static void _gpu_drain_cmd_writeback(uint32_t n) { (void)n; cache_drains++; }
static void _gpu_wait_dma_desc_slot_debug(void) { dma_waits++; }
static void _gpu_wait_dma_idle_debug(void) {
    dma_waits++; _gpu_batch_inflight_mask = 0;
}

/* FUNCTION_INSERTION */

static void check(int value, const char *description) {
    checks++;
    if (!value) {
        fprintf(stderr, "FAIL case %u: %s\n", cases, description);
        exit(1);
    }
}

static void exercise(uint32_t hw_status, uint32_t fence, int old_cpu_ring,
                     int deny, int expect_cpu) {
    cases++;
    status = hw_status; completed = fence; deny_selection = deny;
    legacy_dma = !(hw_status & GPU_STATUS_CPU_RING_CAP);
    status_reads = cache_flushes = cache_drains = dma_waits = 0;
    ctrl = pal = texflush = ring_port = dma_src = dma_len = dma_kick = 0;
    _gpu_cpu_ring = old_cpu_ring;
    _gpu_span_hdr_valid = 1;
    _gpu_state_valid = 3;
    _gpu_wrptr = _gpu_known_rdptr = 16;
    _gpu_cmd_words = 7;
    _gpu_batch_inflight_mask = 3;
    _gpu_unflushed_sync = 1;
    _gpu_batch_index = 1;
    _gpu_publish_uncached = 0;
    uintptr_t a = (uintptr_t)_gpu_batch_storage;
    uintptr_t b = (uintptr_t)_gpu_palookup_storage;
    uintptr_t lo = a < b ? a : b;
    uintptr_t hi = a + sizeof(_gpu_batch_storage);
    if (hi < b + sizeof(_gpu_palookup_storage))
        hi = b + sizeof(_gpu_palookup_storage);
    check(hi <= UINT32_MAX, "fixture needs low host addresses (-no-pie)");
    caps = (struct of_capabilities){0x80000000u, (uint32_t)lo,
        (uint32_t)(hi-lo), (uint32_t)lo, 1};

    check(gpu_init_for_doom(&caps) == 1, "initializer succeeds");
    check(_gpu_cpu_ring == expect_cpu, "selected transport matches hardware");
    check(_gpu_span_hdr_valid == 0, "stale span header invalidated");
    check(_gpu_state_valid == 0, "stale surface state invalidated");
    check(_gpu_fence_next == fence + 1u, "new fence follows retained completion");
    check(!of_gpu_fence_reached(_gpu_fence_next), "new fence cannot match stale completion");
    check(_gpu_cmd_words == 0 && _gpu_batch_inflight_mask == 0 &&
          _gpu_unflushed_sync == 0, "staging/inflight state reset");
    check(_gpu_wrptr == 0 && _gpu_known_rdptr == 0, "ring pointers reset");
    check(_gpu_batch_buf == _gpu_batch_storage[0] && _gpu_batch_index == 0,
          "first scratch buffer selected");
    check(pal == (uint32_t)b && texflush == 1, "palette and texture state initialized");

    /* Actual SDK publication, including its >=16-word MMIO copy path. */
    const uint32_t token = _gpu_fence_next;
    for (unsigned i = 0; i < 19; i++) _gpu_batch_buf[i] = 0x01020300u + i;
    _gpu_batch_buf[18] = token;
    _gpu_cmd_words = 19;
    _gpu_unflushed_sync = 1;
    _gpu_flush_cmd_stream();
    if (expect_cpu) {
        check(ctrl == GPU_CTRL_CPU_RING_PUBLISH && ring_port == token,
              "CPU-ring words published");
        check(dma_kick == 0 && cache_flushes == 0 && cache_drains == 0 &&
              dma_waits == 0, "CPU ring avoids DMA and command cache handoff");
    } else {
        check(dma_kick == 1 && dma_len == 19 && dma_src == (uint32_t)a,
              "legacy DMA descriptor published");
        check(cache_flushes == 1 && cache_drains == 1,
              "legacy command visibility barriers retained");
    }
    check(_gpu_cmd_words == 0 && _gpu_unflushed_sync == 0 &&
          _gpu_batch_index == 1, "submission retires scratch buffer");
    /* Busy/refusing cores are only fallback-selection cases; no claim that
     * unsupported DMA can render on a core that refuses CPU-ring selection. */
    if (expect_cpu || legacy_dma) {
        completed = token;
        check(of_gpu_fence_reached(token), "new completion is observable");
    }
}

int main(void) {
    exercise(GPU_STATUS_CPU_RING_CAP, 0, 0, 0, 1);
    exercise(GPU_STATUS_CPU_RING_CAP, 0x12345678u, 1, 0, 1);
    exercise(GPU_STATUS_CPU_RING_CAP, UINT32_MAX, 1, 0, 1);
    exercise(0, 0, 0, 0, 0);
    exercise(0, 731, 1, 0, 0); /* reinitialize CPU-ring app on legacy core */
    exercise(GPU_STATUS_CPU_RING_CAP | GPU_STATUS_DMA_BUSY, 93, 1, 0, 0);
    exercise(GPU_STATUS_CPU_RING_CAP, 93, 1, 1, 0);
    printf("PASS %u cases, %u checks\n", cases, checks);
    return 0;
}
