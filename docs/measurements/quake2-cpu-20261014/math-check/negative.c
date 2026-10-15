/* Deliberately broken result-only cache: misses flags on hits. */
#include <stdint.h>
#include <string.h>
#include <math.h>
#undef sinf
#undef cosf
#undef tanf
unsigned ofq2_trig_hits,ofq2_trig_misses,ofq2_trig_bypasses;
static uint32_t key[3],result[3],valid;
void OFQ2_TrigReset(void) { valid=0; ofq2_trig_hits=ofq2_trig_misses=ofq2_trig_bypasses=0; }
static float bad(float x, unsigned op)
{
    uint32_t bits; memcpy(&bits,&x,4);
    if ((valid&(1u<<op)) && key[op]==bits) {
        ofq2_trig_hits++;
        memcpy(&x,&result[op],4);
        return x;
    }
    ofq2_trig_misses++;
    static float (*volatile funcs[3])(float)={sinf,cosf,tanf};
    float y=funcs[op](x);
    key[op]=bits;memcpy(&result[op],&y,4);valid|=1u<<op;
    return y;
}
float OFQ2_Sinf(float x) { return bad(x,0); }
float OFQ2_Cosf(float x) { return bad(x,1); }
float OFQ2_Tanf(float x) { return bad(x,2); }
