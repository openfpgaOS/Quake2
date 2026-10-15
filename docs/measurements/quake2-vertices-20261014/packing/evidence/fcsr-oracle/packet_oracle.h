#include <stdint.h>
typedef struct
{
    float x,y,z,s,t,iw,sx,sy;
    int32_t depth;
    int16_t px,py;
    uint16_t rgb;
    uint8_t a,clipcode,viewcode,attrs_valid,projected_valid;
} ofgl_cvert_t;
typedef struct
{
    ofgl_cvert_t v[3];
    float tw,th;
    int blend,batch_alpha,report,emit_success;
} packet_input;
typedef struct
{
    uint32_t words[17];
    int result,alpha,state_calls,emit_calls,report_calls;
    unsigned order;
} packet_output;
void packet_reference(const packet_input *,packet_output *);
void packet_candidate(const packet_input *,packet_output *);
