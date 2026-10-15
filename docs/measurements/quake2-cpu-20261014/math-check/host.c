/* Non-RISC-V calls keep normal libm routing. */
#include <stdint.h>
#include <string.h>
#include <math.h>
#if defined(sinf) || defined(cosf) || defined(tanf)
#error Native builds must not route float trig to the RISC-V cache
#endif
extern float OFQ2_Sinf(float), OFQ2_Cosf(float), OFQ2_Tanf(float);
int main(void)
{
    float (*volatile original[3])(float) = {sinf,cosf,tanf};
    float (*volatile exported[3])(float) = {OFQ2_Sinf,OFQ2_Cosf,OFQ2_Tanf};
    const uint32_t inputs[] = {0,0x80000000u,0x3f000000u,0x3f800000u,
                              0xbf800000u,0x477fffffu,0x47800000u};
    for (unsigned op=0;op<3;op++)
        for (unsigned i=0;i<sizeof(inputs)/sizeof(inputs[0]);i++) {
            float x; uint32_t a,b; memcpy(&x,&inputs[i],4);
            float av=original[op](x), bv=exported[op](x);
            memcpy(&a,&av,4); memcpy(&b,&bv,4);
            if (a!=b) return 1;
        }
    return 0;
}
