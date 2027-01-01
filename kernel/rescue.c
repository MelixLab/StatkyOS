// Dwm cannot present its own fault. Use the last canvas and the same
// dialog layout, without starting another compositor or trusting client IPC.
#include "drivers.h"
#pragma clang diagnostic ignored "-Wunused-function"
#define memcpy rescue_memcpy
#define memset rescue_memset
#include "../user/ui.h"
#include "../user/recovery.h"
const u8 fontcjk[4]={0,0,0,0};
int rescue_poll(u32 *buf,int failed,int first){
    static unsigned old;
    static u32 saved[16*20];
    static int px,py;
    int w=video.width,h=video.height,x=(w-REC_W)/2,y=(h-REC_H)/2;
    unsigned m=input.pointer();
    int mx=clamp(m&4095,0,w-1),my=clamp((m>>12)&4095,0,h-1);
    int confirm=0,key;
    while((key=input.key()))if(key==10 || key==13)confirm=1;
    if(!first && (confirm || ((m&0x1000000) && !(old&0x1000000) &&
        dialog_hit(mx-x,my-y,DIALOG_REQUIRED)==REC_OK)))return 1;
    if(!first && old==m)return 0;
    target(buf,w,h);
    if(first){
        recovery_box(x,y,"窗口管理器 (Prism.stx)",failed,0);
    }else{
        for(int j=0;j<20 && py+j<h;j++)for(int i=0;i<16 && px+i<w;i++)
            dot(px+i,py+j,saved[j*16+i]);
        Rect prev={px,py,clamp(w-px,0,16),clamp(h-py,0,20)};
        video.paint(buf,&prev);
    }
    for(int j=0;j<20 && my+j<h;j++)for(int i=0;i<16 && mx+i<w;i++)
        saved[j*16+i]=buf[(my+j)*w+mx+i];
    for(int j=0;j<18;j++)for(int i=0;i<=j*2/3;i++)
        if(j<13 || i<5)dot(mx+i,my+j,i==0 || i==j*2/3 || j==17?WHITE:INK);
    Rect r=first?(Rect){0,0,w,h}:(Rect){mx,my,clamp(w-mx,0,16),clamp(h-my,0,20)};
    video.paint(buf,&r);
    old=m;px=mx;py=my;
    return 0;
}
