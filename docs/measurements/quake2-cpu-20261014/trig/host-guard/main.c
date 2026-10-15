#include <math.h>
#include <stdint.h>
#include <string.h>
extern float OFQ2_Sinf(float), OFQ2_Cosf(float), OFQ2_Tanf(float);
static float (*volatile originals[3])(float) = {sinf, cosf, tanf};
static float (*volatile wrappers[3])(float) = {OFQ2_Sinf, OFQ2_Cosf, OFQ2_Tanf};
int main(void) {
 const uint32_t bits[] = {0, 0x80000000u, 1, 0x3f800000u, 0x47800000u, 0x7f800000u, 0x7fc01234u};
 for (unsigned i=0;i<sizeof(bits)/sizeof(bits[0]);i++) for (unsigned op=0;op<3;op++) {
  float v, a, b; uint32_t aa, bb;
  memcpy(&v,&bits[i],4); a=originals[op](v); b=wrappers[op](v);
  memcpy(&aa,&a,4); memcpy(&bb,&b,4); if (aa != bb) return 1;
 }
 return 0;
}
