#include <stdint.h>
#include <stdio.h>
#include <assert.h>

static uint32_t exact_depth(uint32_t cw, unsigned *steps)
{
    const uint64_t numerator = UINT64_C(1) << 38;
    uint32_t q = (uint32_t)(0x1p38f / (float)cw);
    uint64_t product = (uint64_t)q * cw;
    unsigned n = 0;
    while (product > numerator) { --q; product -= cw; ++n; }
    while (numerator - product >= cw) { ++q; product += cw; ++n; }
    *steps = n;
    return q;
}
int main(void)
{
    unsigned max_steps=0, counts[16]={0};
    for(uint32_t cw=4096;cw<=1048576;cw++) {
        unsigned n;
        uint32_t expected=(UINT64_C(1)<<38)/cw;
        uint32_t got=exact_depth(cw,&n);
        assert(got==expected);
        assert(n<16);
        counts[n]++;
        if(n>max_steps) max_steps=n;
    }
    printf("1044481 exact quotients; max correction steps %u\n",max_steps);
    for(unsigned i=0;i<=max_steps;i++) printf("%u corrections: %u denominators\n",i,counts[i]);
}
