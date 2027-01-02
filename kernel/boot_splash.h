// Boot splash: the Statky mark with a clean rotating arc (screen 1, kernel
// init), then the mark swings right and glides left while "Statky OS" is wiped
// in with HarmonyOS Sans SC and a light sweep shimmers across it (screen 2,
// drivers/services loading). Drawn straight to the linear framebuffer from the
// timer IRQ; stops when the compositor presents the first desktop frame.
#include "boot_splash_data.h"
static u8 bootSplashActive,bootSplashInit,bootSplashIconFull,bootSplashSettled,bootSplashShimOn;
static unsigned bootSplashW,bootSplashH,bootSplashPitch,bootSplashT0,bootSplashKD;
static int bootSplashIconPrevX;
static u32 bootSplashIconPix[BOOT_ICON_W*BOOT_ICON_H];
/* ring geometry decoded once into the kernel .bss (keeps hot loop tiny) */
#define BOOT_RING_MAX 2304
static u8 bootRingX[BOOT_RING_MAX],bootRingY[BOOT_RING_MAX],bootRingRad[BOOT_RING_MAX];
static u16 bootRingAng[BOOT_RING_MAX];
static unsigned bootRingN;

static u32 splash_div255(u32 v){return (v*257u)>>16;}
static unsigned splash_smooth(unsigned x){
    if(x>255u)x=255u;
    return (x*x*(765u-2u*x))/65025u;
}
static volatile u32 *splash_fb(void){return (volatile u32*)(u64)video.base;}
static void splash_flush(int x,int y,int w,int h){
    asm volatile("sfence" ::: "memory");
    if(video.bootFlush && x>=0 && y>=0 && w>0 && h>0)video.bootFlush((unsigned)x,(unsigned)y,(unsigned)w,(unsigned)h);
}
static void splash_clear(int x,int y,int w,int h){
    if(!video.base)return;
    if(x<0){w+=x;x=0;} if(y<0){h+=y;y=0;}
    if(x+w>(int)bootSplashW)w=(int)bootSplashW-x;
    if(y+h>(int)bootSplashH)h=(int)bootSplashH-y;
    if(w<=0 || h<=0)return;
    volatile u32 *fb=splash_fb();
    for(int yy=0;yy<h;yy++){
        volatile u32 *row=fb+(u64)(y+yy)*bootSplashPitch+x;
        for(int xx=0;xx<w;xx++)row[xx]=0;
    }
}
static void splash_icon_draw(int cx,int cy,unsigned fade){
    int x0=cx-BOOT_ICON_W/2,y0=cy-BOOT_ICON_H/2;
    if(x0<0 || y0<0 || x0+BOOT_ICON_W>(int)bootSplashW || y0+BOOT_ICON_H>(int)bootSplashH)return;
    volatile u32 *fb=splash_fb();
    const u32 *src=bootSplashIconPix;
    if(fade>=255u){
        for(int y=0;y<BOOT_ICON_H;y++){
            volatile u32 *dst=fb+(u64)(y0+y)*bootSplashPitch+x0;
            for(int x=0;x<BOOT_ICON_W;x++)dst[x]=src[y*BOOT_ICON_W+x];
        }
    }else{
        for(int y=0;y<BOOT_ICON_H;y++){
            volatile u32 *dst=fb+(u64)(y0+y)*bootSplashPitch+x0;
            for(int x=0;x<BOOT_ICON_W;x++){
                u32 p=src[y*BOOT_ICON_W+x];
                unsigned r=(p>>16)&255u,g=(p>>8)&255u,b=p&255u;
                r=(r*fade)>>8;g=(g*fade)>>8;b=(b*fade)>>8;
                dst[x]=(r<<16)|(g<<8)|b;
            }
        }
    }
}
static void splash_ring_draw(unsigned head,unsigned span,unsigned fade,int iconCx){
    if(!bootRingN)return;
    volatile u32 *fb=splash_fb();
    unsigned ox=BOOT_RING_ORIGIN_X,oy=BOOT_RING_ORIGIN_Y;
    int iconL=iconCx-BOOT_ICON_W/2,iconT=360-BOOT_ICON_H/2;
    /* erase the whole annulus pixel set, restoring the icon where it lies
       underneath after the icon's right swing, otherwise black */
    for(unsigned i=0;i<bootRingN;i++){
        unsigned x=bootRingX[i],y=bootRingY[i];
        u32 under=0;
        int ix=(int)x-iconL,iy=(int)y-iconT;
        if((unsigned)ix<(unsigned)BOOT_ICON_W && (unsigned)iy<(unsigned)BOOT_ICON_H)
            under=bootSplashIconPix[(unsigned)iy*BOOT_ICON_W+(unsigned)ix];
        fb[(u64)(oy+y)*bootSplashPitch+(ox+x)]=under;
    }
    unsigned spanNow=span<1u?0u:span;
    if(!fade || !spanNow)return;
    unsigned start=(head-spanNow)&65535u;
    for(unsigned i=0;i<bootRingN;i++){
        unsigned d=(bootRingAng[i]+65536u-start)&65535u;
        if(d>=spanNow)continue;
        unsigned e=d<spanNow-d?d:spanNow-d;
        unsigned aa=e>=127u?255u:(e*255u)/127u;
        unsigned a=splash_div255((u32)bootRingRad[i]*aa);
        a=splash_div255(a*fade);
        if(!a)continue;
        unsigned r=splash_div255(186u*a),g=splash_div255(247u*a),b=splash_div255(236u*a);
        unsigned x=ox+bootRingX[i],y=oy+bootRingY[i];
        u64 off=(u64)y*bootSplashPitch+x;
        u32 under=0;
        int ix=(int)bootRingX[i]-iconL,iy=(int)bootRingY[i]-iconT;
        if((unsigned)ix<(unsigned)BOOT_ICON_W && (unsigned)iy<(unsigned)BOOT_ICON_H)
            under=bootSplashIconPix[(unsigned)iy*BOOT_ICON_W+(unsigned)ix];
        if(under){
            unsigned ia=255u-a;
            unsigned ur=(under>>16)&255u,ug=(under>>8)&255u,ub=under&255u;
            r+=splash_div255(ur*ia);g+=splash_div255(ug*ia);b+=splash_div255(ub*ia);
        }
        fb[off]=(r<<16)|(g<<8)|b;
    }
}
static int splash_icon_xq(unsigned v){
    if(v<6u)return 576*256;
    if(v<32u){
        unsigned e=boot_ease_right[((v-6u)*64u)/26u];
        return 576*256+(56*256*(int)e)/255;
    }
    if(v<35u)return (576+56)*256;
    if(v<91u){
        unsigned e=boot_ease_left[((v-35u)*64u)/56u];
        return (576+56)*256+((BOOT_ICON_FINAL_X_Q8-(576+56)*256)*(int)e)/255;
    }
    return BOOT_ICON_FINAL_X_Q8;
}
static void splash_word_draw(int x0,int p255,int shimTick){
    volatile u32 *fb=splash_fb();
    int boundaryQ8=0x3fffffff;
    if(p255<255)boundaryQ8=(int)((BOOT_TEXT_WT_Q8*(unsigned)p255)/255u);
    int shimOn=0,bcxQ10=0;
    if(shimTick>=0){
        unsigned cyc=((unsigned)shimTick)%230u;
        if(cyc<133u){
            unsigned pp=(cyc*255u)/133u;
            bcxQ10=-93*1024+(int)((486851ull*pp)/255ull);
            shimOn=1;
        }
    }
    const u8 *p=boot_text_blob;
    for(int my=0;my<BOOT_TEXT_H;my++){
        unsigned rows=*p++;
        volatile u32 *row=fb+(u64)(BOOT_TEXT_Y+my)*bootSplashPitch+x0;
        const u8 *base=boot_text_base+my*3;
        for(unsigned r=0;r<rows;r++){
            unsigned rx=*p++;rx|=(unsigned)(*p++)<<8;
            unsigned rl=*p++;
            for(unsigned j=0;j<rl;j++){
                unsigned ma=*p++;
                int mx=(int)rx+(int)j;
                int vis=255;
                if(p255<255){
                    int d=boundaryQ8-(mx<<8);
                    if(d<=0)continue;
                    if(d<(34<<8))vis=(d*255)/(34<<8);
                }
                unsigned br=base[0],bg=base[1],bb=base[2];
                if(shimOn){
                    int termx=(((mx<<10)-bcxQ10)*974)>>10;
                    int dotQ=termx+(my-25)*316;
                    int posQ=512+((dotQ*437)>>16);
                    if(posQ<0)posQ=0;else if(posQ>1024)posQ=1024;
                    const u8 *sp=boot_shim_tbl+(posQ>>4)*3;
                    br+=sp[0];bg+=sp[1];bb+=sp[2];
                    if(br>255)br=255;if(bg>255)bg=255;if(bb>255)bb=255;
                }
                unsigned a=vis<255?(ma*(unsigned)vis)/255u:ma;
                if(!a)continue;
                unsigned r=splash_div255(br*a),g=splash_div255(bg*a),b=splash_div255(bb*a);
                row[mx]=(r<<16)|(g<<8)|b;
            }
        }
    }
}
void boot_splash_start(void){
    if(!video.base || !video.width || !video.height)return;
    bootSplashW=video.width;bootSplashH=video.height;
    bootSplashPitch=video.stride?video.stride/4:bootSplashW;
    bootSplashT0=ticks;bootSplashKD=0;bootSplashIconFull=bootSplashSettled=bootSplashShimOn=0;
    bootSplashIconPrevX=(int)(bootSplashW/2);
    /* decode icon RGB565 + alpha plane into premultiplied pixels on black */
    for(unsigned i=0;i<BOOT_ICON_W*BOOT_ICON_H;i++){
        unsigned v=boot_icon565[i];
        unsigned r=(v>>11)&31u,g=(v>>5)&63u,b=v&31u;
        r=(r<<3)|(r>>2);g=(g<<2)|(g>>4);b=(b<<3)|(b>>2);
        bootSplashIconPix[i]=(r<<16)|(g<<8)|b;
    }
    {
        const u8 *p=boot_icon_alpha;
        for(unsigned y=0;y<BOOT_ICON_H;y++){
            unsigned n=*p++;
            for(unsigned s=0;s<n;s++){
                unsigned x=*p++,len=*p++;
                for(unsigned j=0;j<len;j++){
                    unsigned a=*p++;
                    if(a==255u)continue;
                    u32 *px=&bootSplashIconPix[y*BOOT_ICON_W+x+j];
                    u32 c=*px;
                    unsigned r=(c>>16)&255u,g=(c>>8)&255u,b=c&255u;
                    r=(r*a)/255u;g=(g*a)/255u;b=(b*a)/255u;
                    *px=(r<<16)|(g<<8)|b;
                }
            }
        }
    }
    bootRingN=0;
    {
        const u8 *p=boot_ring_blob;
        for(unsigned y=0;y<BOOT_RING_BOX;y++){
            unsigned n=*p++;
            for(unsigned r=0;r<n;r++){
                unsigned x0=*p++,len=*p++;
                for(unsigned j=0;j<len;j++){
                    unsigned lo=*p++,hi=*p++,ra=*p++;
                    if(bootRingN<BOOT_RING_MAX){
                        bootRingX[bootRingN]=(u8)(x0+j);bootRingY[bootRingN]=(u8)y;
                        bootRingAng[bootRingN]=(u16)(lo|(hi<<8));bootRingRad[bootRingN]=(u8)ra;
                        bootRingN++;
                    }
                }
            }
        }
    }
    splash_clear(0,0,(int)bootSplashW,(int)bootSplashH);
    splash_flush(0,0,(int)bootSplashW,(int)bootSplashH);
    bootSplashActive=bootSplashInit=1;
    logline("Boot splash ready");
}
void boot_splash_kernel_done(void){
    if(bootSplashInit && bootSplashActive && !bootSplashKD)bootSplashKD=ticks?ticks:1u;
}
void boot_splash_irq(void){
    if(!bootSplashActive || !bootSplashInit)return;
    if(!bootSplashKD){
        unsigned t=ticks-bootSplashT0;
        if(t&1u)return;
        unsigned fade=255;
        if(t<30u){
            unsigned in=t*255u/30u;
            fade=splash_smooth(in);
        }
        if(!bootSplashIconFull){
            splash_clear(576-BOOT_ICON_W/2,360-BOOT_ICON_H/2,BOOT_ICON_W,BOOT_ICON_H);
            splash_icon_draw(576,360,fade);
            if(fade>=255u)bootSplashIconFull=1;
        }
        unsigned head=((t*65536u)/BOOT_RING_PERIOD_TICKS)&65535u;
        unsigned span=(65536u*72u)/100u;
        splash_ring_draw(head,span,fade,576);
        splash_flush(BOOT_RING_ORIGIN_X,BOOT_RING_ORIGIN_Y,BOOT_RING_BOX,BOOT_RING_BOX);
        return;
    }
    unsigned v=ticks-bootSplashKD;
    if(!bootSplashSettled){
        if(v&1u)return;
        if(v>92u)v=92u;
        if(v>=35u)splash_clear(488,334,509,63);
        int xq=splash_icon_xq(v);
        int x=(xq+128)>>8;
        int prevX=bootSplashIconPrevX;
        if(x!=prevX || v>=35u){
            splash_clear(prevX-BOOT_ICON_W/2,360-BOOT_ICON_H/2,BOOT_ICON_W,BOOT_ICON_H);
            splash_icon_draw(x,360,255);
            bootSplashIconPrevX=x;
        }
        if(v<=34u){
            unsigned tKD=bootSplashKD-bootSplashT0;
            unsigned base=((tKD*65536u)/BOOT_RING_PERIOD_TICKS)&65535u;
            unsigned K=BOOT_RING_CLOSE_TICKS;
            unsigned add=(65536u*(v*2u*K-v*v))/(2u*K*BOOT_RING_PERIOD_TICKS);
            unsigned head=(base+add)&65535u;
            unsigned sIn=(v*108u)/K;if(sIn>100u)sIn=100u;
            unsigned spanSm=splash_smooth((sIn*255u)/100u);
            unsigned span=(65536u*72u)/100u;
            span+=(unsigned)(((u64)(65536u-span)*spanSm)/255u);
            unsigned aIn=(v*10000u)/(K*78u);if(aIn>100u)aIn=100u;
            unsigned fade=255u-splash_smooth((aIn*255u)/100u);
            splash_ring_draw(head,span,fade,x);
            /* flush ring box union the icon rect (the mark swings past it) */
            int fx0=BOOT_RING_ORIGIN_X,fx1=BOOT_RING_ORIGIN_X+BOOT_RING_BOX;
            if(x-BOOT_ICON_W/2<fx0)fx0=x-BOOT_ICON_W/2;
            if(x+BOOT_ICON_W/2>fx1)fx1=x+BOOT_ICON_W/2;
            splash_flush(fx0,BOOT_RING_ORIGIN_Y,fx1-fx0,BOOT_RING_BOX);
        }else{
            int tx=(xq+76*256+128)>>8;
            if(v>=91u){
                splash_word_draw(tx,255,-1);
                bootSplashSettled=1;
            }else{
                unsigned p=boot_ease_left[((v-35u)*64u)/56u];
                splash_word_draw(tx,(int)p,-1);
            }
            int minX=prevX<x?prevX:x;
            int maxX=prevX>x?prevX:x;
            int fx0=488,fx1=488+509;
            if(minX-BOOT_ICON_W/2<fx0)fx0=minX-BOOT_ICON_W/2;
            if(maxX+BOOT_ICON_W/2>fx1)fx1=maxX+BOOT_ICON_W/2;
            splash_flush(fx0,312,fx1-fx0,97);
        }
        return;
    }
    unsigned st=bootSplashKD+119u;
    if(ticks>=st && ((ticks-st)%4u)==0u){
        unsigned local=ticks-st;
        int on=((local%230u)<133u);
        if(on || bootSplashShimOn){
            int tx=(BOOT_ICON_FINAL_X_Q8+76*256+128)>>8;
            splash_clear(tx,BOOT_TEXT_Y,BOOT_TEXT_W,BOOT_TEXT_H);
            splash_word_draw(tx,255,(int)local);
            splash_flush(tx,BOOT_TEXT_Y,BOOT_TEXT_W,BOOT_TEXT_H);
            bootSplashShimOn=(u8)on;
        }
    }
}
static void boot_splash_stop(void){bootSplashActive=0;}
