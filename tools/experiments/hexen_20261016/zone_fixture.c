/* Actual allocator differential: query agrees with original full-list sum after
 * each operation; both original/candidate must produce the same trace digest. */
#include <assert.h>
#include <limits.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
static int quiet_printf(const char *fmt, ...) { (void)fmt; return 0; }
#define printf quiet_printf
#include ZONE_SOURCE
#undef printf

#define POOL_BYTES 65536
#define SLOTS 128
static struct { byte low[64], pool[POOL_BYTES], high[64]; } arena __attribute__((aligned(64)));
static void *owners[SLOTS];
static jmp_buf failure;
static unsigned errors, checked, allocs, frees, tags, purged, resets;
static unsigned rng=0x46d9b123u;
static uint64_t trace=UINT64_C(1469598103934665603);
static unsigned random32(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void hash(unsigned value){trace^=value;trace*=UINT64_C(1099511628211);}
byte *I_ZoneBase(int *size){*size=POOL_BYTES;return arena.pool;}
int I_CheckZoneCanaries(void){for(unsigned i=0;i<64;i++)if(arena.low[i]!=0xa5||arena.high[i]!=0xa5)return 0;return 1;}
void I_Error(const char *fmt,...){(void)fmt;errors++;longjmp(failure,1);}
boolean W_PointerInWadMapped(const void *ptr,char *name,unsigned int *offset){(void)ptr;(void)name;(void)offset;return false;}
static void verify(void){
 int sum=0, bytes=0, blocks=0;
 for(memblock_t *b=mainzone->blocklist.next;b!=&mainzone->blocklist;b=b->next){
  assert(++blocks<10000);assert(b->size>0);bytes+=b->size;
  if(b->tag==PU_FREE||b->tag>=PU_PURGELEVEL)sum+=b->size;
  hash((unsigned)((byte*)b-arena.pool));hash((unsigned)b->size);hash((unsigned)b->tag);
 }
 assert(bytes==POOL_BYTES-(int)sizeof(memzone_t));
 assert(Z_FreeMemory()==sum);assert(sum>=0&&sum<=POOL_BYTES);
 Z_CheckHeap();assert(I_CheckZoneCanaries());hash((unsigned)sum);
 for(unsigned i=0;i<SLOTS;i++)hash(owners[i]?(unsigned)((byte*)owners[i]-arena.pool):UINT_MAX);
 checked++;
}
static void reset(void){memset(&arena,0xa5,sizeof(arena));memset(owners,0,sizeof(owners));Z_Init();resets++;verify();}
static void allocate(unsigned slot,int size,int tag){
 if(!setjmp(failure)){void *p=Z_Malloc(size,tag,&owners[slot]);assert(p==owners[slot]);allocs++;}
 verify();
}
int main(void){
 reset();
 // Zero-size, exact-fit and unsplittable-tail accounting.
 allocate(0,0,PU_STATIC);Z_Free(owners[0]);frees++;verify();
 int request=Z_FreeMemory()-(int)sizeof(memblock_t)-32;
 allocate(0,request,PU_STATIC);assert(Z_FreeMemory()==0);Z_Free(owners[0]);frees++;verify();
 // Both neighbors coalesce; free/purgeable classification includes headers.
 allocate(0,1024,PU_STATIC);allocate(1,1024,PU_CACHE);allocate(2,1024,PU_LEVEL);
 Z_Free(owners[0]);frees++;verify();Z_Free(owners[2]);frees++;verify();Z_Free(owners[1]);frees++;verify();
 // Retag across and within every supported accounting class.
 allocate(0,777,PU_STATIC);
 const int sequence[]={PU_CACHE,PU_PURGELEVEL,PU_MUSIC,PU_LEVEL,PU_SOUND,PU_STATIC,PU_LEVEL};
 for(unsigned i=0;i<sizeof(sequence)/sizeof(*sequence);i++){Z_ChangeTag(owners[0],sequence[i]);tags++;verify();}
 Z_Free(owners[0]);frees++;verify();
 // Owner transfer does not change accounting, and free nulls the new owner.
 allocate(0,513,PU_STATIC);Z_ChangeUser(owners[0],&owners[1]);owners[0]=NULL;verify();
 Z_Free(owners[1]);frees++;assert(owners[1]==NULL);verify();
 // Exhaust every valid old/new tag pair independently.
 const int matrix_tags[]={PU_STATIC,PU_SOUND,PU_MUSIC,PU_LEVEL,PU_LEVSPEC,PU_PURGELEVEL,PU_CACHE};
 for(unsigned a=0;a<7;a++)for(unsigned b=0;b<7;b++){
  allocate(0,257,matrix_tags[a]);Z_ChangeTag(owners[0],matrix_tags[b]);tags++;verify();
  Z_Free(owners[0]);frees++;verify();
 }
 // Purging must clear owner pointers and keep free bytes unchanged.
 for(unsigned i=0;i<10;i++)allocate(i,4096,PU_CACHE);
 allocate(30,50000,PU_LEVEL);
 for(unsigned i=0;i<10;i++)if(!owners[i])purged++;
 assert(purged>0);verify();reset();
 // Allocation rejection may purge blocks before failure; its final chain and
 // accounting must still match the reference, including invalid inputs.
 allocate(0,-1,PU_STATIC);allocate(0,INT_MAX,PU_STATIC);
 allocate(0,16,PU_FREE);allocate(0,16,PU_NUM_TAGS);
 allocate(0,POOL_BYTES*2,PU_LEVEL);
 const int valid_tags[]={PU_STATIC,PU_SOUND,PU_MUSIC,PU_LEVEL,PU_LEVSPEC,PU_PURGELEVEL,PU_CACHE};
 for(unsigned i=0;i<100000;i++){
  unsigned op=random32()%100,slot=random32()%SLOTS;
  if(op<43&&!owners[slot]){
   int size=(int)(random32()%4097);if((i%97)==0)size=50000;
   allocate(slot,size,valid_tags[random32()%7]);
  }else if(op<67&&owners[slot]){Z_Free(owners[slot]);frees++;verify();
  }else if(op<89&&owners[slot]){Z_ChangeTag(owners[slot],valid_tags[random32()%7]);tags++;verify();
  }else if(op<95){int lo=valid_tags[random32()%7],hi=valid_tags[random32()%7];if(lo>hi){int t=lo;lo=hi;hi=t;}Z_FreeTags(lo,hi);verify();
  }else verify();
  if(i%8191==8190)reset();
 }
 Z_FreeTags(0,INT_MAX);verify();assert(Z_FreeMemory()==POOL_BYTES-(int)sizeof(memzone_t));
 printf("PASS checked=%u allocs=%u frees=%u tags=%u errors=%u purged=%u resets=%u trace=%016llx\n",checked,allocs,frees,tags,errors,purged,resets,(unsigned long long)trace);
}
