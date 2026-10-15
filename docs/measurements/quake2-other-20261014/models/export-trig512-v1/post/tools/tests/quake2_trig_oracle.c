/* Guest arithmetic oracle: real bundled RV32 libc plus a candidate wrapper.
 * This deliberately avoids OS boot and supplies an errno lvalue shim; math
 * calls, floating-point instructions, CSR behavior and errno API are real.
 * The test TU has no fast-math/builtin assumptions; candidate TU uses release
 * flags. Link both with LTO to test the shipped optimizer boundary as well. */
#include <stdint.h>
#include <string.h>
#include <math.h>
#ifndef REVIEW_SIN
#define REVIEW_SIN sinf
#define REVIEW_COS cosf
#define REVIEW_TAN tanf
#endif
extern float REVIEW_SIN(float);
extern float REVIEW_COS(float);
extern float REVIEW_TAN(float);
#ifdef REVIEW_CANDIDATE
extern void OFQ2_TrigReset(void);
extern unsigned ofq2_trig_hits,ofq2_trig_misses,ofq2_trig_bypasses;
#endif
static int review_errno;
int *__errno_location(void) { return &review_errno; }
volatile uint32_t review_result[18];
static float (*volatile original[3])(float) = { sinf, cosf, tanf };
static float (*volatile candidate[3])(float) = { REVIEW_SIN, REVIEW_COS, REVIEW_TAN };
static uint32_t random_state = 0x317ae65;
static uint32_t next_random(void)
{
    uint32_t x = random_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return random_state = x;
}
static void check(uint32_t bits, unsigned rm, unsigned op,
                  unsigned seed_flags, int seed_errno)
{
    float x;
    memcpy(&x, &bits, 4);
    uint32_t flags = (rm << 5) | seed_flags;
    uint32_t expected_bits, actual_bits, expected_flags, actual_flags;
    review_errno = seed_errno;
    __asm__ volatile("fscsr %0" : : "r"(flags) : "memory");
    float expected = original[op](x);
    __asm__ volatile("frcsr %0" : "=r"(expected_flags) : : "memory");
    int expected_errno = review_errno;
    memcpy(&expected_bits, &expected, 4);
    review_errno = seed_errno;
    __asm__ volatile("fscsr %0" : : "r"(flags) : "memory");
    float actual = candidate[op](x);
    __asm__ volatile("frcsr %0" : "=r"(actual_flags) : : "memory");
    int actual_errno = review_errno;
    memcpy(&actual_bits, &actual, 4);
    review_result[1]++;
    if (actual_bits != expected_bits || actual_flags != expected_flags ||
        actual_errno != expected_errno)
    {
        if (review_result[2]++ == 0)
        {
            review_result[3]=bits; review_result[4]=rm; review_result[5]=op;
            review_result[6]=seed_flags; review_result[7]=seed_errno;
            review_result[8]=expected_bits; review_result[9]=actual_bits;
            review_result[10]=expected_flags; review_result[11]=actual_flags;
            review_result[12]=expected_errno; review_result[13]=actual_errno;
        }
    }
}
static void exercise(uint32_t bits, unsigned rm)
{
    /* First miss sees unrelated accrued flags. Repeated hits then see clean
     * state and different errno/flags, catching incorrect delta/full snapshots.
     * The second operation must not reuse the first one's value or flags. */
    static const unsigned seeds[] = {9,0,16,1,31,0};
    for (unsigned op=0;op<3;op++)
        for (unsigned pass=0;pass<6;pass++)
            check(bits,rm,op,seeds[pass],pass&1?123:0);
}
void review_test_main(void)
{
#ifdef REVIEW_CANDIDATE
    OFQ2_TrigReset();
#endif
    static const uint32_t edge[] = {
        0,0x80000000,1,0x80000001,0x007fffff,0x807fffff,
        0x00800000,0x80800000,0x397fffff,0x39800000,0x39800001,
        0x3effffff,0x3f000000,0x3f000001,0x3f490fd9,0x3f490fda,
        0x3f490fdb,0x3fc90fda,0x3fc90fdb,0x40490fda,0x40490fdb,
        0x407b53d0,0x407b53d1,0x407b53d2,0x40e231d4,
        0x447fffff,0x44800000,0x44800001,
        0x477fffff,0x47800000,0x47800001,0x49800000,
        0x7f7fffff,0xff7fffff,0x7f800000,0xff800000,
        0x7fc00000,0xffc01234,0x7f800001,0xff800001
    };
    /* Four finite keys collide in the largest supported 256-set hash
     * (and therefore also in the smaller 32- and 64-set hashes).
     * Revisit survivors and evicted entries to expose stale result/flags. */
    uint32_t collision[4]; unsigned found = 0;
    for (uint32_t bits=0x3f000000u;found<4;bits++)
        if (((bits^(bits>>16))*0x9e3779b1u)>>24 == 7)
            collision[found++]=bits;
    static const unsigned visits[] = {0,1,0,2,1,0,3,2,1,0};
    for (unsigned i=0;i<sizeof(visits)/sizeof(visits[0]);i++)
        exercise(collision[visits[i]],0);
    for (unsigned rm=0;rm<5;rm++)
        for (unsigned i=0;i<sizeof(edge)/sizeof(edge[0]);i++)
        {
            exercise(edge[i],rm);
            exercise(edge[i]^0x80000000,rm);
        }
    /* Revisit equal inputs in different rounding modes without eviction. */
    for (unsigned i=0;i<256;i++)
    {
        uint32_t bits = 0x3c000000u + next_random()%0x07000000u;
        if (i&1) bits |= 0x80000000;
        for (unsigned rm=0;rm<5;rm++) exercise(bits,rm);
    }
    /* Random wide exponent and mantissa range, including fallback domain. */
    for (unsigned i=0;i<512;i++) exercise(next_random(),i%5);
#ifdef REVIEW_CANDIDATE
    review_result[15] = ofq2_trig_hits;
    review_result[16] = ofq2_trig_misses;
    review_result[17] = ofq2_trig_bypasses;
    if (!ofq2_trig_hits || !ofq2_trig_misses || !ofq2_trig_bypasses)
        review_result[2]++;
#endif
    review_result[0] = 0x514d4154;
    __asm__ volatile("ebreak" : : : "memory");
    for (;;) {}
}
