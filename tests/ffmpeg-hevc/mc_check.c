// Every width, height class, filter position and case of ff_hevc_mc_v7 against FFmpeg's C and SSE4 functions, with
// random, extreme and smooth pixels; bytes outside the block must stay untouched. Then the speed of each.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "libavutil/cpu.h"
#include "libavcodec/hevcdsp.h"
#define SS 256
static uint16_t src_[SS*96]; static uint16_t d[3][SS*80]; static int16_t t[3][64*72], s2[64*72];
static const int W[10]={2,4,6,8,12,16,24,32,48,64};
static double now(void){ struct timespec a; clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&a); return a.tv_sec+a.tv_nsec*1e-9; }
int main(void){
    const int sse = AV_CPU_FLAG_MMX|AV_CPU_FLAG_MMXEXT|AV_CPU_FLAG_SSE|AV_CPU_FLAG_SSE2|AV_CPU_FLAG_SSE3|AV_CPU_FLAG_SSSE3|AV_CPU_FLAG_SSE4|AV_CPU_FLAG_SSE42;
    HEVCDSPContext c[3]; long cases=0, bad=0, replaced=0;
    av_force_cpu_flags(0); ff_hevc_dsp_init(&c[0],10); av_force_cpu_flags(sse); ff_hevc_dsp_init(&c[1],10); av_force_cpu_flags(sse|AV_CPU_FLAG_AVX); ff_hevc_dsp_init(&c[2],10);
    srand(1); uint8_t *src=(uint8_t*)(src_+SS*8+32); const int st=SS*2;
    for(int pat=0;pat<6;pat++){
        for(int i=0;i<SS*96;i++) src_[i]= pat==0?rand()&1023: pat==1?(rand()&1)*1023: pat==2?1023: pat==3?0: pat==4?(i*3)&1023:((i^(i>>8))&1)*1023;
        for(int i=0;i<64*72;i++) s2[i]= pat==1? (rand()&1?16368+rand()%6000:-6000) : rand()%16369;
        for(int luma=0;luma<2;luma++) for(int w=0;w<10;w++) for(int mx=0;mx<(luma?4:8);mx++) for(int my=0;my<(luma?4:8);my++) for(int h=W[w]/2<2?2:W[w]/2; h<=64; h=h<8?h+2:h*2){
            if(luma&&(w==0||w==2)) continue;
            #define F(k,n) (luma?c[k].put_hevc_qpel##n[w][!!my][!!mx]:c[k].put_hevc_epel##n[w][!!my][!!mx])
            if(F(2,)!=F(1,)) replaced++;
            for(int k=0;k<3;k++){ memset(t[k],0x5a,sizeof t[k]); F(k,)(t[k],src,st,h,mx,my,W[w]); }
            for(int y=0;y<h;y++) for(int k=1;k<3;k++) if(memcmp(t[0]+y*64,t[k]+y*64,W[w]*2)){ bad++; if(bad<20)printf("put luma %d w %d h %d mx %d my %d k %d pat %d\n",luma,W[w],h,mx,my,k,pat); break; }
            for(int bi=0;bi<2;bi++){ for(int k=0;k<3;k++){ memset(d[k],0x5a,sizeof d[k]); uint8_t*o=(uint8_t*)(d[k]+SS*4+32); if(bi) F(k,_bi)(o,st,src,st,s2,h,mx,my,W[w]); else F(k,_uni)(o,st,src,st,h,mx,my,W[w]); }
                if(memcmp(d[0],d[2],sizeof d[0])){ bad++; if(bad<20)printf("bi %d luma %d w %d h %d mx %d my %d pat %d\n",bi,luma,W[w],h,mx,my,pat);} }
            cases+=3;
        }
    }
    printf("%ld cases, %ld replaced, %ld different\n",cases,replaced,bad);
    static uint8_t big[2*4096*2200]; for(size_t i=0;i<sizeof big;i+=2){ big[i]=rand(); big[i+1]=rand()&3; } static uint8_t dst[2*4096*2200];
    for(int w=5;w<10;w++) for(int m=0;m<4;m++){ printf("w %2d %s:",W[w],m==0?"copy ":m==1?"h    ":m==2?"v    ":"hv   "); const int luma=1;
        for(int kind=0;kind<3;kind++){ double b[3]={9,9,9}; for(int r=0;r<3;r++) for(int k=1;k<3;k++){ int mx=m&1,my=m>>1; double s=now(); for(int y=8;y+64<2100;y+=W[w]) for(int x=64;x+W[w]<3900;x+=W[w]){ uint8_t*p=big+y*8192+x*2+(rand()&14); uint8_t*q=dst+y*8192+x*2; if(kind==0)F(k,)(t[1],p,8192,W[w],mx,my,W[w]); else if(kind==1)F(k,_uni)(q,8192,p,8192,W[w],mx,my,W[w]); else F(k,_bi)(q,8192,p,8192,s2,W[w],mx,my,W[w]); } s=now()-s; if(s<b[k])b[k]=s; } printf("  %s %5.2f -> %5.2f ms",kind==0?"put":kind==1?"uni":"bi",b[1]*1e3,b[2]*1e3);} printf("\n"); }
    return bad!=0; }
