#define TEST_VERTEX_LIGHTMAP 1
#define main HistoryMain
#include "quake2_lightmap_history_test.c"
#undef main

int main(void)
{
    HistoryMain();
    lightstyle_t styles[256] = {0};
    dlight_t lights[4] = {0};
    r_newrefdef.lightstyles = styles;
    r_newrefdef.dlights = lights;
    r_newrefdef.num_dlights = 4;
    r_framecount = 100;
    mtexinfo_t tex = {0};
    cplane_t plane = {0};
    msurface_t s = {0};
    uint32_t expected[128*128], actual[128*128];
    byte data[4*17*17*3], used[17*17];
    glpoly_t *p = calloc(1, sizeof(glpoly_t) + 64*VERTEXSIZE*sizeof(float));
    assert(p);
    unsigned pairs=0, reached=0, adding=0, dark=0;
    s.polys=p; s.texinfo=&tex; s.plane=&plane;
    s.light_s=31; s.light_t=23;
    tex.vecs[0][0]=tex.vecs[1][1]=1;
    plane.normal[2]=1;
    for (int trial=0;trial<4000;trial++)
    {
        int width=2+Random()%16, height=2+Random()%16;
        int maps=trial%5;
        s.extents[0]=(width-1)*16; s.extents[1]=(height-1)*16;
        s.samples=trial%7 ? data : NULL;
        s.dlightframe=trial%2 ? r_framecount : -1;
        s.dlightbits=Random()&15;
        s.texturemins[0]=(int)(Random()%100)-50;
        s.texturemins[1]=(int)(Random()%100)-50;
        for (int k=0;k<4;k++)
        {
            s.styles[k]=k<maps ? k : 255;
            for (int c=0;c<3;c++) styles[k].rgb[c]=trial%9 ? RandomFloat(-0.1f,3.0f) : 1;
            lights[k].intensity=RandomFloat(0,850);
            for (int c=0;c<3;c++)
            {
                lights[k].origin[c]=RandomFloat(-50,300);
                lights[k].color[c]=RandomFloat(-0.5f,2);
            }
        }
        /* Each axis fits int, but summing both before radius rejection
         * would overflow. The original full builder rejects them separately. */
        if (trial % 31 == 0)
            for (int k=0;k<4;k++)
                lights[k].origin[0]=lights[k].origin[1]=
                    (trial & 1) ? -1.6e9f : 1.6e9f;
        modulate.value=trial%9 ? RandomFloat(0.2f,2) : 1;
        gl_state.minlight_set=trial%2;
        for (unsigned k=0;k<sizeof(data);k++) data[k]=(byte)Random();
        memset(used,0,sizeof(used));
        p->numverts=1+Random()%32;
        for (int v=0;v<p->numverts;v++)
        {
            int x=Random()%width, y=Random()%height;
            used[y*width+x]=1;
            /* Pixel boundaries as well as interior nearest samples. */
            p->verts[v][5]=(s.light_s+x+(trial%2 ? 0 : 0.5f))/128.0f;
            p->verts[v][6]=(s.light_t+y+(trial%2 ? 0 : 0.5f))/128.0f;
        }
        memset(expected,0x55,sizeof(expected)); memset(actual,0x55,sizeof(actual));
        R_BuildLightMap(&s,(byte *)expected,128*4);
        assert(R_BuildVertexLightMap(&s,(byte *)actual,128*4,NULL));
        for (int y=0;y<128;y++) for(int x=0;x<128;x++)
            assert(actual[y*128+x] ==
                (x<width && y<height && used[y*width+x] ? expected[y*128+x] : 0x55555555u));
        /* The same straight to the backend's colours, each corner's own. */
        {
            of_facelight_t found[MAX_DLIGHTS];
            uint16_t luxel[32], rgb[34];
            int count=s.dlightframe==r_framecount ? R_FaceLights(&s,found) : 0;
            for (int v=0;v<p->numverts;v++)
                luxel[v]=(int)(p->verts[v][6]*128)*128+(int)(p->verts[v][5]*128);
            for (int v=0;v<34;v++) rgb[v]=0xabcd;
            R_LightTablesCheck();	/* once a picture; every trial here has its own */
            int any=R_CornerLight(&s,luxel,p->numverts,found,count,rgb);
            assert(any==0 || any==1);
            for (int v=p->numverts;v<34;v++) assert(rgb[v]==0xabcd);
            for (int v=0;v<p->numverts;v++)
            {
                uint32_t e=expected[(luxel[v]/128-s.light_t)*128+luxel[v]%128-s.light_s];
                assert(rgb[v]==(((e&248u)<<8) | ((e&0xfc00u)>>5) | ((e&0xf80000u)>>19)));
            }
            /* No light adds to a corner: these are the colours without lights. */
            if (!any)
            {
                int frame=s.dlightframe;
                s.dlightframe=-1;
                memset(expected,0x55,sizeof(expected));
                R_BuildLightMap(&s,(byte *)expected,128*4);
                s.dlightframe=frame;
                for (int v=0;v<p->numverts;v++)
                {
                    uint32_t e=expected[(luxel[v]/128-s.light_t)*128+luxel[v]%128-s.light_s];
                    assert(rgb[v]==(((e&248u)<<8) | ((e&0xfc00u)>>5) | ((e&0xf80000u)>>19)));
                }
            }
            if (s.dlightframe==r_framecount)
                { pairs+=__builtin_popcount(s.dlightbits); reached+=count; adding+=any; dark+=!any; }
            /* A corner beside the surface: not this way. */
            luxel[p->numverts-1]=(s.light_t+height)*128+s.light_s;
            assert(R_CornerLight(&s,luxel,p->numverts,found,count,rgb)==-1);
            luxel[p->numverts-1]=s.light_t*128+s.light_s-1;
            assert(R_CornerLight(&s,luxel,p->numverts,found,count,rgb)==-1);
        }
        /* Failure must be atomic, leaving the full builder an untouched page. */
        p->verts[p->numverts-1][5]=-1;
        memset(actual,0x55,sizeof(actual));
        assert(!R_BuildVertexLightMap(&s,(byte *)actual,128*4,NULL));
        for (int k=0;k<128*128;k++) assert(actual[k]==0x55555555u);
    }
    s.extents[0]=s.extents[1]=16*16;
    p->numverts=65;
    for (int v=0;v<65;v++)
    {
        p->verts[v][5]=(s.light_s+v%17+0.5f)/128.0f;
        p->verts[v][6]=(s.light_t+v/17+0.5f)/128.0f;
    }
    assert(!R_BuildVertexLightMap(&s,(byte *)actual,128*4,NULL));
    /* Admission must reject both quiet/signalling NaNs and infinities before
     * casts, including release builds using finite-math optimizations. */
    const uint32_t invalid[] = {0x7fc00001u, 0x7f800001u, 0xffc00001u, 0x7f800000u, 0xff800000u};
    p->numverts=1;
    for (unsigned j=0;j<sizeof(invalid)/sizeof(invalid[0]);j++)
    for (unsigned axis=0;axis<2;axis++)
    {
        p->verts[0][5]=(s.light_s+0.5f)/128.0f;
        p->verts[0][6]=(s.light_t+0.5f)/128.0f;
        memcpy(&p->verts[0][5+axis], &invalid[j], sizeof(float));
        memset(actual,0x55,sizeof(actual));
        assert(!R_BuildVertexLightMap(&s,(byte *)actual,128*4,NULL));
        for (int k=0;k<128*128;k++) assert(actual[k]==0x55555555u);
    }
    free(p);
    printf("%u lights on marked surfaces, %u may reach one; %u surfaces lit at a corner, %u not\n",pairs,reached,adding,dark);
    assert(reached<pairs && reached>1000 && adding>500 && dark>100);
    puts("PASS: 4000 exact sparse/full comparisons, 0-4 styles, missing samples, negative lights, gamma/minlight, UV edges and atomic fallback");
    return 0;
}
