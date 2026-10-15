#include <stdint.h>
#include <stdio.h>
#include <assert.h>
static uint32_t now,reads;
static uint32_t fake_clock(void){reads++;return now;}
static uint32_t of_texture_budget_free(void){return 102400;}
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
#if OFQ2_GPU_PROFILE
/* Windows end after presentation. No additional GPU barrier is inserted.
 * The frozen overlay is drawn only after collection has stopped. */
void OFQ2_GPUProfileToggle(void)
{
    if (ofq2_profile_visible)
    {
        ofq2_profile_visible = 0;
        ofq2_profile_active = 0;
        ofq2_profile_warmup = 2;
    }
    else if (ofq2_profile_valid)
    {
        ofq2_profile_visible = 1;
        ofq2_profile_active = 0;
    }
}

const char *OFQ2_GPUProfileLine(unsigned line)
{
    return ofq2_profile_visible && line < 6 ? ofq2_profile_lines[line] : NULL;
}

static uint32_t ofq2_profile_ms10(uint32_t us)
{
    return (uint32_t)((uint64_t)us / ((uint64_t)ofq2_profile_frames * 100u));
}

void OFQ2_GPUProfileFrame(int gameplay)
{
    if (!gameplay)
    {
        ofq2_profile_reset();
        return;
    }
    if (ofq2_profile_visible) return;
    if (ofq2_profile_warmup) { ofq2_profile_warmup--; return; }
    uint32_t now = fake_clock();
    if (!ofq2_profile_active)
    {
        ofq2_profile_counters_clear();
        ofq2_profile_window = now;
        ofq2_profile_active = 1;
        return;
    }
    ofq2_profile_frames++;
    uint32_t elapsed = now - ofq2_profile_window;
    if (elapsed < 2000000u) return;
    if (elapsed <= 4000000u)
    {
        uint32_t fps10 = (uint32_t)((uint64_t)ofq2_profile_frames * 10000000u / elapsed);
        uint32_t frame = ofq2_profile_ms10(elapsed);
        uint32_t ring = ofq2_profile_ms10(ofq2_profile_wait[0]);
        uint32_t dma = ofq2_profile_ms10(ofq2_profile_wait[1]);
        uint32_t fence = ofq2_profile_ms10(ofq2_profile_wait[2]);
        uint32_t copy = ofq2_profile_ms10(ofq2_profile_copy_us);
        snprintf(ofq2_profile_lines[0], 40, "Q2 P1 GPU SNAPSHOT");
        snprintf(ofq2_profile_lines[1], 40, "FPS %u.%u FRAME %u.%u MS", fps10/10, fps10%10, frame/10, frame%10);
        snprintf(ofq2_profile_lines[2], 40, "RING %u.%u DMA %u.%u MS", ring/10, ring%10, dma/10, dma%10);
        snprintf(ofq2_profile_lines[3], 40, "FENC %u.%u COPY %u.%u MS", fence/10, fence%10, copy/10, copy%10);
        snprintf(ofq2_profile_lines[4], 40, "WORDS %u BATCH %u / FRAME", ofq2_profile_words/ofq2_profile_frames, ofq2_profile_batches/ofq2_profile_frames);
        snprintf(ofq2_profile_lines[5], 40, "MODE %s TEX FREE %uK", ofq2_profile_modes == 2 ? "CPU" : ofq2_profile_modes == 1 ? "DMA" : "MIX", of_texture_budget_free()/1024u);
        ofq2_profile_valid = 1;
    }
    /* Formatting is outside the next measurement window. */
    ofq2_profile_counters_clear();
    ofq2_profile_window = fake_clock();
}
#endif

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
