#include "packet_oracle.h"
#include <string.h>
volatile uint32_t review_result[18];
static uint32_t random_state=0x964a3281;
static uint32_t next_random(void)
{
    uint32_t x=random_state;
    x^=x<<13;x^=x>>17;x^=x<<5;
    return random_state=x;
}
static float from_bits(uint32_t bits)
{
    float v;memcpy(&v,&bits,4);return v;
}
static void check(packet_input *in,unsigned round,unsigned scenario)
{
    packet_output a,b;
    memset(&a,0,sizeof(a));memset(&b,0,sizeof(b));
    uint32_t csr=(round<<5) | (scenario & 31u);
    uint32_t flags_a,flags_b;
    __asm__ volatile("fscsr %0"::"r"(csr):"memory");
    packet_reference(in,&a);
    __asm__ volatile("frcsr %0":"=r"(flags_a)::"memory");
    __asm__ volatile("fscsr %0"::"r"(csr):"memory");
    packet_candidate(in,&b);
    __asm__ volatile("frcsr %0":"=r"(flags_b)::"memory");
    review_result[1]++;
    if (memcmp(&a,&b,sizeof(a)) || flags_a != flags_b)
    {
        if (review_result[2]++==0)
        {
            review_result[3]=round;review_result[4]=scenario;
            review_result[11]=flags_a;review_result[12]=flags_b;
            const uint32_t *aa=(const uint32_t *)&a,*bb=(const uint32_t *)&b;
            for (unsigned i=0;i<sizeof(a)/4;i++)
                if (aa[i]!=bb[i])
                {
                    review_result[5]=i;review_result[6]=aa[i];review_result[7]=bb[i];break;
                }
            memcpy((void *)&review_result[8],&in->v[0].s,4);
            memcpy((void *)&review_result[9],&in->v[0].t,4);
            memcpy((void *)&review_result[10],&in->v[0].iw,4);
        }
    }
    review_result[15]+=a.emit_calls!=0;
    review_result[16]+=a.emit_calls==0;
    review_result[17]+=a.state_calls!=0;
}
void review_test_main(void)
{
    static const uint32_t uv[] = {
        0,0x80000000,1,0x80000001,0x3effffff,0x3f000000,0x3f000001,
        0xbf000001,0x3f7fffff,0x3f800000,0x3f800001,0xbf800001,
        0x42ffffff,0x43000000,0x43000001,0xc3000001,
        0x46ffffff,0x47000000,0x47000001,0x4affffff,0x4b000000,
        0x7f7fffff,0xff7fffff,0x7f800000,0xff800000,0x7fc12345
    };
    static const uint32_t reciprocal[] = {
        0,0x80000000,1,0x80000001,0x007fffff,0x00800000,
        0x2b8cbccc,0x35800000,0x39800000,0x3dcccccd,0x3f800000,
        0xbf800000,0x40000000,0x7f7fffff,0x7f800000,0x7fc00000
    };
    packet_input in={0};
    for (unsigned rm=0;rm<5;rm++)
    {
        for (unsigned i=0;i<12000;i++)
        {
            in.tw=(float)(1u<<(i%11));in.th=(float)(1u<<((i/11)%11));
            in.blend=(i%3)==0;in.batch_alpha=i%256;
            in.report=(i%17)==0;in.emit_success=(i%19)!=0;
            for (unsigned k=0;k<3;k++)
            {
                ofgl_cvert_t *v=&in.v[k];
                if (i<4000)
                {
                    v->s=from_bits(uv[(i+k)%(sizeof(uv)/4)]);
                    v->t=from_bits(uv[(i/7+2*k)%(sizeof(uv)/4)]);
                    v->iw=from_bits(reciprocal[(i/13+k)%(sizeof(reciprocal)/4)]);
                }
                else
                {
                    v->s=from_bits((next_random()&0x807fffffu)|((120+i%25)<<23));
                    v->t=from_bits((next_random()&0x807fffffu)|((120+(i/3)%25)<<23));
                    v->iw=from_bits((next_random()&0x007fffffu)|((92+(i/7)%36)<<23));
                }
                v->px=(int16_t)next_random();v->py=(int16_t)next_random();
                v->rgb=next_random();v->depth=next_random();
                v->a=(i%23)==0?0:(uint8_t)next_random();
            }
            check(&in,rm,i);
        }
    }
    review_result[0]=0x514d4154;
    __asm__ volatile("ebreak":::"memory");
    for (;;) {}
}
