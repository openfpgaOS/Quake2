/* Actual sparse builder, release finite-math optimization plus the dedicated
 * float-cast-overflow sanitizer omitted by ordinary undefined sanitizer. */
#define TEST_VERTEX_LIGHTMAP 1
#define main HistoryMain
#include "quake2_lightmap_history_test.c"
#undef main
int main(void)
{
    mtexinfo_t tex={0};cplane_t plane={0};msurface_t surf={0};
    glpoly_t poly={0};uint32_t page[128*128];
    const uint32_t invalid[]={0x7fc00001u,0x7f800001u,0xffc00001u,0x7f800000u,0xff800000u};
    surf.texinfo=&tex;surf.plane=&plane;surf.polys=&poly;
    surf.light_s=31;surf.light_t=23;surf.extents[0]=surf.extents[1]=16;
    poly.numverts=1;
    for(unsigned j=0;j<sizeof(invalid)/sizeof(invalid[0]);j++)
    for(unsigned axis=0;axis<2;axis++)
    {
        poly.verts[0][5]=31.5f/128.0f;poly.verts[0][6]=23.5f/128.0f;
        memcpy(&poly.verts[0][5+axis],invalid+j,4);
        memset(page,0x55,sizeof(page));
        assert(R_BuildVertexLightMap(&surf,(byte *)page,128*4,NULL)==0);
        for(unsigned k=0;k<128*128;k++)assert(page[k]==0x55555555u);
    }
    puts("PASS:10nonfiniteUVcasesrejectatomicallybeforefloat-to-intcast");
    return 0;
}
