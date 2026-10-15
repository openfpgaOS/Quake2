/* Record actual packets across cache lifecycle; compare separate baseline
 * and candidate executions so a reference draw cannot refresh candidate keys. */
#define main renderer_existing_main
#include "renderer_mock.c"
#undef main

typedef struct { int xyz; float s,t; } seam_vertex;
static seam_vertex vertices[] = {
    {0,0,0},{256,1,0},{512,.5f,1},{0,.25f,-0.0f},
    {1,1.25f,-.5f},{2,.75f,.125f},{3,.5f,.5f},{0,-0.0f,0.0f}
};
static const unsigned short colliding[]={0,1,2,3,1,2,0,3,1,7,1,2};
static const unsigned short local[]={0,4,5,3,4,5,0,3,4,7,4,5};
static float positions[2][513][4];
static uint8_t colors[8][4];
static unsigned packets,batches,clipped_cases,dropped_cases;
static FILE *trace;

static void record(unsigned scenario)
{
    uint32_t header[]={scenario,(uint32_t)draws};
    assert(fwrite(header,sizeof(header),1,trace)==1);
    for (int i=0;i<draws;i++)
    {
        cpu_triangle_t t=recorded_cpu_triangle(i);
        /* The mock struct is zero initialized, including its tail padding. */
        assert(fwrite(&t,sizeof(t),1,trace)==1);
        assert(fwrite(&alpha_seen[i],sizeof(alpha_seen[i]),1,trace)==1);
    }
    packets+=draws;batches++;clipped_cases+=draws>4;dropped_cases+=draws==0;
}
static void configure(unsigned frame)
{
    float (*p)[4]=positions[frame&1];
    float shift=(float)(frame%997)*.001f;
    p[0][0]=-2+shift;p[0][1]=-2;p[0][2]=-16;
    p[256][0]=2;p[256][1]=-2;p[256][2]=-16;
    p[512][0]=0;p[512][1]=2;p[512][2]=-16;
    memcpy(p[1],p[256],sizeof(p[1]));p[1][2]-=1;
    memcpy(p[2],p[512],sizeof(p[2]));p[2][0]+=.125f;
    memcpy(p[3],p[0],sizeof(p[3]));p[3][1]+=.5f;
    switch (frame%31)
    {
        case 3:p[0][2]=-.25f;break;
        case 7:p[0][0]=100000.0f;break;
        case 11:{uint32_t nan=0x7fc12345;memcpy(&p[0][0],&nan,4);break;}
        case 13:p[0][2]=1;break;
        case 17:p[0][0]=-100000.0f;break;
    }
    setup_world_arrays(p[0]);
    OFGL_SetWorldDraw(0);gpu_geometry=0;
    ofgl_TexCoordPointer(2,GL_FLOAT,sizeof(vertices[0]),&vertices[0].s);
    ofgl_EnableClientState(GL_COLOR_ARRAY);
    ofgl_ColorPointer(4,GL_UNSIGNED_BYTE,0,colors);
    for (unsigned i=0;i<8;i++)
        for (unsigned j=0;j<4;j++) colors[i][j]=(uint8_t)(frame+31*i+17*j);
    ofgl_tex2d_on[0]=ofgl_tex2d_enabled=frame%23!=0;
    ofgl_flat_tex.width=1u<<(3+frame%5);ofgl_flat_tex.height=1u<<(3+(frame/5)%5);
    ofgl_blend_on=frame%5==0;
    ofgl_depth_scale=frame%2?1:16;
    if (frame%31==0)
    {
        const float mins[]={-3,-3,-18},maxs[]={3,3,-14};
        OFGL_SetDrawBounds(mins,maxs);
    }
    else OFGL_SetDrawBounds(NULL,NULL);
    reset_geometry_recording();
}
static void alias_draw(unsigned frame)
{
    configure(frame);
    OFGL_DrawAliasElements(&vertices[0].xyz,sizeof(vertices[0]),
        positions[frame&1][0],frame&1?colliding:local,12);
    record(frame);
}
/* Revisit only after 255 batches while ordinary draws leave these slots
 * untouched. Changing positions and colors makes a stale-generation hit
 * observable in the emitted packet, independently of metadata layout. */
static void dormant_draw(unsigned frame)
{
    static seam_vertex dormant[]={{127,0,0},{128,1,0},{129,.5f,1}};
    static const unsigned short indices[]={0,1,2};
    configure(frame);
    float (*p)[4]=positions[frame&1];
    float shift=(float)(frame%997)*.002f;
    p[127][0]=-2+shift;p[127][1]=-2;p[127][2]=-16;
    p[128][0]=2+shift;p[128][1]=-2;p[128][2]=-16;
    p[129][0]=shift;p[129][1]=2;p[129][2]=-16;
    ofgl_TexCoordPointer(2,GL_FLOAT,sizeof(dormant[0]),&dormant[0].s);
    OFGL_DrawAliasElements(&dormant[0].xyz,sizeof(dormant[0]),p[0],indices,3);
    record(frame|0x30000000u);
}
static void generic_draw(unsigned frame)
{
    configure(frame);
    float expanded[8][3];
    for (int i=0;i<8;i++) memcpy(expanded[i],positions[frame&1][vertices[i].xyz],12);
    ofgl_VertexPointer(3,GL_FLOAT,0,expanded);
    ofgl_DrawElements(GL_TRIANGLES,12,GL_UNSIGNED_SHORT,frame&1?colliding:local);
    record(frame|0x10000000u);
}
static void mixed_and_wide(unsigned frame,float (*wide)[4])
{
    configure(frame);
    memcpy(wide,positions[frame&1],sizeof(positions[0]));
    for (unsigned k=0;k<3;k++)
    {
        unsigned low=k? k:0;
        memcpy(wide[65536+k],wide[low],16);
        wide[65536+k][0]+=1.25f;
    }
    ofgl_VertexPointer(3,GL_FLOAT,4*sizeof(float),wide);
    ofgl_Disable(GL_TEXTURE_2D);ofgl_DisableClientState(GL_COLOR_ARRAY);
    const ofq2_texture_t *texture;float tw,th;
    assert(ofgl_begin3d(&texture,&tw,&th));
    ofgl_tri3d(0,1,2,tw,th);
    ofgl_tri3d(65536,65537,65538,tw,th);
    ofgl_alias_tri(0,4,5,(const byte *)vertices,sizeof(vertices[0]),tw,th);
    ofgl_tri3d(0,1,2,tw,th);
    ofgl_alias_tri(3,4,5,(const byte *)vertices,sizeof(vertices[0]),tw,th);
    ofgl_end3d();record(frame|0x20000000u);
}
int main(int argc,char **argv)
{
    assert(argc==2);trace=fopen(argv[1],"wb");assert(trace);
    assert(RI_InitContext(NULL));
    /* Do not insert a generic reference draw here: stale alias keys must
     * survive long enough for repeated generation wrap to be tested. */
    for (unsigned i=0;i<1024;i++) alias_draw(i);
    for (unsigned i=1024;i<1536;i++)
        if (i&1) alias_draw(i);else generic_draw(i);
    for (unsigned cycle=0;cycle<3;cycle++)
    {
        dormant_draw(2000+cycle*256);
        for (unsigned i=1;i<255;i++) alias_draw(2000+cycle*256+i);
        dormant_draw(2255+cycle*256);
    }
    float (*wide)[4]=calloc(65539,sizeof(*wide));assert(wide);
    for (unsigned i=1536;i<1824;i++) mixed_and_wide(i,wide);
    free(wide);assert(!fclose(trace));
    assert(packets>4000&&clipped_cases&&dropped_cases);
    fprintf(stderr,"PASS batches=%u packets=%u clipped=%u dropped=%u\n",batches,packets,clipped_cases,dropped_cases);
    RI_ShutdownContext();return 0;
}
