#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
typedef uint8_t byte;
typedef int32_t fixed_t;
typedef uint32_t angle_t;
#define SCREENHEIGHT 200
#define SCREENWIDTH 320
#define MAXVISPLANES 8
#define LIGHTZSHIFT 20
#define MAXLIGHTZ 128
#define FRACBITS 16
#define ANGLETOFINESHIFT 19
#define ANG90 0x40000000u
#define RANGECHECK
#define I_Error(...) error()
typedef struct {int height,picnum,lightlevel,special,minx,maxx;byte top[320];} visplane_t;
static jmp_buf failure;
static int expect_error;
static void error(void) {assert(expect_error);longjmp(failure,1);}
static int viewwidth=320,viewheight=200;
static short floorclip[320],ceilingclip[320],openings[320],*lastopening;
static visplane_t visplanes[MAXVISPLANES],*lastvisplane;
static fixed_t planeheight,viewx,viewy,centerxfrac=160<<16,basexscale,baseyscale;
static fixed_t cachedheight[200],cacheddistance[200],cachedxstep[200],cachedystep[200];
static byte cachedstepsvalid[200];
static unsigned cachedlightindex[200];
static fixed_t yslope[200],distscale[320],finecosine[8192],finesine[8192];
static angle_t viewangle,xtoviewangle[321];
static byte light[128],*planezlight[128],*fixedcolormap,*ds_colormap;
static byte planezlightrow[128];
static int ds_x1,ds_x2,ds_y;
static fixed_t ds_xfrac,ds_yfrac,ds_xstep,ds_ystep;
static int gpu_accept,trace_enabled=1;
static uint32_t random_state=0x73ae891;
static uint32_t next(void){uint32_t x=random_state;x^=x<<13;x^=x>>17;x^=x<<5;return random_state=x;}
static fixed_t FixedMul(fixed_t a,fixed_t b){return (fixed_t)(((int64_t)a*b)>>16);}
static fixed_t FixedDiv(fixed_t a,fixed_t b){assert(b);return (fixed_t)(((int64_t)a*65536)/b);}
static void record(int a,int b,int c,int d,int e,int f,int g,int h){int32_t row[]={a,b,c,d,e,f,g,h};if(trace_enabled)assert(fwrite(row,sizeof(row),1,stdout)==1);}
static void R_DrawSpan(void){record(2,ds_y,ds_x1,ds_x2,ds_xfrac,ds_yfrac,ds_xstep,ds_ystep);record(3,(int)(ds_colormap-light),0,0,0,0,0,0);}
static void alternate(void){R_DrawSpan();}
static void (*spanfunc)(void)=R_DrawSpan;
static int R_GPU_PlaneSpanLight(int y,int x1,int x2,int l){record(1,y,x1,x2,l,gpu_accept,0,0);return gpu_accept;}
/* ACTUAL_FUNCTIONS */
int main(int argc,char **argv){
 (void)argv;
 (void)cachedstepsvalid;(void)cachedlightindex;trace_enabled=argc==1;
 for(int i=0;i<128;i++){planezlight[i]=&light[i];planezlightrow[i]=(byte)(i%64);}
 for(int i=0;i<8192;i++){finecosine[i]=(int)(next()%131073)-65536;finesine[i]=(int)(next()%131073)-65536;}
 for(int i=0;i<320;i++){distscale[i]=65536+(int)(next()%65536);xtoviewangle[i]=next();}
 for(int frame=0;frame<240;frame++){
   viewx=(int)(next()%20000000)-10000000;viewy=(int)(next()%20000000)-10000000;viewangle=next();
   for(int y=0;y<200;y++)yslope[y]=65536+(int)(next()%65536);
   R_ClearPlanes();
   for(int i=0;i<200;i++){
     int y=(int)(next()%200),x=(int)(next()%300);
     planeheight=(next()&1)&&cachedheight[y]>0?cachedheight[y]:1+(int)(next()%20000000);
     spanfunc=(next()%3)?R_DrawSpan:alternate;gpu_accept=next()&1;
     fixedcolormap=(next()%3)?NULL:light+127;
     R_MapPlane(y,x,x+(int)(next()%(320-x)));
   }
 }
 if(argc>1){
   trace_enabled=0;
   R_ClearPlanes();planeheight=0;spanfunc=R_DrawSpan;gpu_accept=0;fixedcolormap=NULL;
   R_MapPlane(99,0,319);
   assert(ds_xstep==0&&ds_ystep==0&&ds_xfrac==viewx&&ds_yfrac==-viewy);
   assert(ds_colormap==planezlight[0]);
   lastvisplane=visplanes+MAXVISPLANES;
   visplanes[0].minx=0;visplanes[0].maxx=2;memset(visplanes[0].top,0,sizeof(visplanes[0].top));
   expect_error=1;
   if(!setjmp(failure)){(void)R_CheckPlane(&visplanes[0],0,2);assert(!"visplane overflow accepted");}
   puts("PASS zero-height first span and visplane split bound");
 }
 return 0;
}
