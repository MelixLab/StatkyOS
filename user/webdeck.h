// StatkyOS WebDeck - user-mode Web runtime (StatkyWeb lightweight backend).
//
// WebDeck stays out of the kernel. The kernel only provides the same primitives
// every GUI app uses: a window surface, input events, shared memory and the
// filesystem. This header is the embed API used by the Browser host; other
// applications can include it to host a local HTML view as well.
//
// StatkyWeb 0.2: box-model HTML layout with a CSS subset (class/id/tag
// selectors, colours, backgrounds, borders, radius, padding, margin, width,
// alignment, typography) and a small safe JavaScript preprocessor
// (document.title / document.write / getElementById(...).innerHTML).
#pragma once
#include "ui.h"

#define WD_MAX_ITEMS 1024
#define WD_POOL 32768
enum { WD_TEXT=1, WD_LINK=2, WD_RULE=3, WD_RECT=4, WD_UTEXT=5, WD_ICON=6, WD_LIBICON=7, WD_DISC=8, WD_SEG=9, WD_POLY=10 };
typedef struct {
    short x,y,w,h;
    u16 text,href;             // offsets into WdPage.pool (0 = none)
    u8 kind,size,radius,pad;
    u32 color;
} WdItem;
typedef struct {
    WdItem item[WD_MAX_ITEMS];
    int count,poolUsed,contentH;
    char pool[WD_POOL];
    char title[64];
    u32 bgColor;
} WdPage;

static int wd_measure(const char *s,int size){
    static const int heights[]={14,16,22,30};
    unsigned count=*(const u32*)font,n=0;
    const u8 *p=font+4+2*count;
    for(int i=0;i<size;i++)p+=count*(1+(heights[i]+4)*(heights[i]+8)/2);
    unsigned stride=1+(heights[size]+4)*(heights[size]+8)/2;
    while(*s){int gi=glyph(&s);if(last_glyph_cp>=128 && cjk_find((unsigned)last_glyph_cp)>=0){n+=cjk_adv(size);continue;}n+=p[gi*stride];}
    return (int)n;
}
static void wd_reset(WdPage *p,const char *title){
    p->count=0;p->poolUsed=0;p->contentH=0;p->pool[0]=0;p->poolUsed=1;
    p->title[0]=0;p->bgColor=0xffffff;
    if(title){int n=0;for(;title[n] && n<63;n++)p->title[n]=title[n];p->title[n]=0;}
}
static int wd_put(WdPage *p,const char *s,int n){
    if(!s || n<=0)return 0;
    if(p->poolUsed+n+1>WD_POOL)return 0;
    int off=p->poolUsed;
    for(int i=0;i<n;i++)p->pool[p->poolUsed++]=s[i];
    p->pool[p->poolUsed]=0;p->poolUsed++;
    return off;
}
static int wd_str(WdPage *p,const char *s){
    int n=0;while(s && s[n])n++;
    return wd_put(p,s,n);
}
static WdItem *wd_new(WdPage *p){
    if(p->count>=WD_MAX_ITEMS)return 0;
    WdItem *it=&p->item[p->count++];
    it->x=it->y=it->w=it->h=0;it->text=it->href=0;
    it->kind=WD_TEXT;it->size=0;it->radius=0;it->pad=0;it->color=INK;
    return it;
}
static int wd_reserve(WdPage *p){
    if(p->count>=WD_MAX_ITEMS)return -1;
    WdItem *it=&p->item[p->count];
    it->x=it->y=it->w=it->h=0;it->text=it->href=0;
    it->kind=WD_RECT;it->size=0;it->radius=0;it->pad=0;it->color=WHITE;
    return p->count++;
}
static void wd_add_rect(WdPage *p,int x,int y,int w,int h,int r,u32 color){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_RECT;it->x=(short)x;it->y=(short)y;it->w=(short)w;it->h=(short)h;
    it->radius=(u8)clamp(r,0,255);it->color=color;
}
static void wd_add_line(WdPage *p,int x,int y,int w,u32 color){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_RULE;it->x=(short)x;it->y=(short)y;it->w=(short)w;it->h=1;it->color=color;
}
static void wd_add_text(WdPage *p,int x,int y,const char *s,u32 color,int size){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_TEXT;it->x=(short)x;it->y=(short)y;it->size=(u8)size;
    it->color=color;it->text=(u16)wd_str(p,s);it->w=(short)wd_measure(s,size);it->h=18;
}
static void wd_add_icon(WdPage *p,int x,int y,int id,int size){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_LIBICON;it->x=(short)x;it->y=(short)y;it->w=(short)size;it->h=(short)size;
    it->href=(u16)id;it->pad=(u8)size;it->color=INK;
}
// System icon library glyph (build/iconlib.bin), tinted to any colour.
static void wd_add_libicon(WdPage *p,int x,int y,int id,int size,u32 color){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_LIBICON;it->x=(short)x;it->y=(short)y;it->w=(short)size;it->h=(short)size;
    it->href=(u16)id;it->pad=(u8)size;it->color=color;
}
static void wd_add_link_rect(WdPage *p,int x,int y,int w,int h,const char *href){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_LINK;it->x=(short)x;it->y=(short)y;it->w=(short)w;it->h=(short)h;
    it->href=(u16)wd_str(p,href);it->text=0;
}
// Copy a run of text plus its link target (taken from an existing pool entry).
static void wd_emit(WdPage *p,int x0,int y,const char *s,int n,u32 color,int size,int href,int underline,int *hasLine){
    int off=wd_put(p,s,n);
    if(!off || p->count>=WD_MAX_ITEMS)return;
    int hoff=href;
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=href?WD_LINK:(underline?WD_UTEXT:WD_TEXT);
    it->size=(u8)size;it->color=color;it->text=(u16)off;it->href=(u16)hoff;
    it->pad=(u8)(underline?1:0);
    it->x=(short)x0;it->y=(short)y;it->h=18;
    it->w=(short)wd_measure(p->pool+off,size);
    if(hasLine)*hasLine=1;
}
static void wd_add_disc(WdPage *p,int x,int y,int w,int h,u32 color){
    if(w<=0||h<=0)return;
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_DISC;it->x=(short)x;it->y=(short)y;it->w=(short)w;it->h=(short)h;it->color=color;
}
static void wd_add_seg(WdPage *p,int x1,int y1,int x2,int y2,u32 color){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_SEG;it->x=(short)x1;it->y=(short)y1;it->w=(short)x2;it->h=(short)y2;it->color=color;
}
static void wd_add_poly(WdPage *p,const short *xy,int n,u32 color){
    if(n<3||n>255)return;
    int bytes=n*4;
    if(p->poolUsed+bytes+1>WD_POOL)return;
    int off=wd_put(p,(const char*)xy,bytes);
    if(!off)return;
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_POLY;it->text=(u16)off;it->pad=(u8)n;it->color=color;
}
static void wd_fmt_time(char *out,int cap,int posMs,int durMs){
    (void)durMs;
    int sec=posMs/1000;if(sec<0)sec=0;
    int mm=sec/60,ss=sec%60;
    int k=0;
    if(mm>=10 && k<cap-1)out[k++]=(char)('0'+mm/10);
    if(k<cap-1)out[k++]=(char)('0'+mm%10);
    if(k<cap-1)out[k++]=':';
    if(k<cap-1)out[k++]=(char)('0'+ss/10);
    if(k<cap-1)out[k++]=(char)('0'+ss%10);
    out[k]=0;
}
static void wd_render_player(WdPage *p,int posMs,int durMs,int playing){
    p->bgColor=0x0E1015;
    int sx=120,sy=10,sw=600,sh=337;
    wd_add_rect(p,sx-1,sy-1,sw+2,sh+2,11,0x2A303B);
    wd_add_rect(p,sx,sy,sw,sh,10,0x11141A);
    // SMPTE-inspired color bars (software-generated frame)
    static const u32 bars[7]={0xB8B8B8,0xB8B800,0x00B8B8,0x00B800,0xB800B8,0xB80000,0x0000B8};
    int bw=sw/7;
    int bh=(sh*66)/100;
    for(int i=0;i<7;i++){
        int x=sx+i*bw;
        int w=(i==6)?(sx+sw-x):bw;
        wd_add_rect(p,x,sy,w,bh,0,bars[i]);
    }
    // lower band with moving sweep so frame refresh is visible
    int frame=(posMs/40);
    int sweep=(frame*6)%sw;
    wd_add_rect(p,sx,sy+bh,sw,sh-bh,0,0x151922);
    wd_add_rect(p,sx+sweep,sy+bh,42,sh-bh,0,0xFB7299);
    if(sweep>sw-42){
        wd_add_rect(p,sx,sy+bh,42-(sw-sweep),sh-bh,0,0xFB7299);
    }
    // frame counter
    char fc[32];int fn=0;
    fc[fn++]='F';fc[fn++]='R';fc[fn++]='A';fc[fn++]='M';fc[fn++]='E';fc[fn++]=' ';
    int f=frame%1000000;char tmp[12];int tn=0;
    if(f==0)tmp[tn++]='0';
    while(f>0 && tn<11){tmp[tn++]=(char)('0'+f%10);f/=10;}
    for(int i=tn-1;i>=0&&fn<30;i--)fc[fn++]=tmp[i];
    fc[fn]=0;
    wd_add_rect(p,sx+18,sy+18,108,28,6,0x11141A);
    wd_add_text(p,sx+28,sy+24,fc,0xFFFFFF,1);
    // play overlay when paused
    if(!playing){
        int cx=sx+sw/2,cy=sy+sh/2;
        wd_add_disc(p,cx-34,cy-34,68,68,0xFB7299);
        short tri[6]={(short)(cx-9),(short)(cy-15),(short)(cx-9),(short)(cy+15),(short)(cx+17),(short)cy};
        wd_add_poly(p,tri,3,0xFFFFFF);
        wd_add_link_rect(p,sx,sy,sw,sh,"statky://action/player-toggle");
    }
    // control strip
    int cy=sy+sh+10;
    int playw=88;
    wd_add_rect(p,sx,cy,playw,34,17,0xFB7299);
    wd_add_text(p,sx+24,cy+8,playing?"暂停":"播放",0xFFFFFF,1);
    wd_add_link_rect(p,sx,cy,playw,34,"statky://action/player-toggle");
    // restart
    wd_add_rect(p,sx+100,cy,68,34,17,0x252B36);
    wd_add_text(p,sx+116,cy+8,"重播",0xFFFFFF,1);
    wd_add_link_rect(p,sx+100,cy,68,34,"statky://action/player-restart");
    // timeline
    int tx=sx+184,ty=cy+14,tw=sw-184-104;
    wd_add_rect(p,tx,ty,tw,6,3,0x343B48);
    int pct=durMs>0?(posMs*1000/durMs):0;
    if(pct<0)pct=0;if(pct>1000)pct=1000;
    int fw=tw*pct/1000;
    if(fw>0)wd_add_rect(p,tx,ty,fw>6?fw:6,6,3,0xFB7299);
    if(fw<4)fw=4;
    wd_add_disc(p,tx+fw-5,ty-2,10,10,0xFFFFFF);
    char t1[24],t2[24],tl[64];int ti=0;
    wd_fmt_time(t1,sizeof t1,posMs,durMs);
    wd_fmt_time(t2,sizeof t2,durMs,durMs);
    for(int i=0;t1[i]&&ti<30;i++)tl[ti++]=t1[i];
    tl[ti++]='/';
    for(int i=0;t2[i]&&ti<60;i++)tl[ti++]=t2[i];
    tl[ti]=0;
    wd_add_text(p,tx+tw+12,cy+8,tl,0xB8C0CE,0);
    // footer labels
    wd_add_text(p,sx,cy+50,"Statky 自研播放器内核 · 测试图样",0xFFFFFF,1);
    wd_add_text(p,sx,cy+74,"帧时钟 / 播放暂停 / 进度控制 / 软件刷新已接入；B 站 H.264+AAC 解码器待接入。",0x8791A3,0);
    wd_add_text(p,sx,cy+96,"当前播放的是播放器自检图样（非网络视频流），用于验证逐帧刷新与控制链路。",0x8791A3,0);
    p->contentH=cy+136;
}
static void wd_draw_disc(int x,int y,int w,int h,u32 c){
    if(w<=0||h<=0)return;
    int cx=x+w/2;
    for(int j=0;j<h;j++){
        int dy=(2*j+1)-h;
        int rem=h*h-dy*dy;
        if(rem<0)rem=0;
        int half=(w*isqrt(rem))/(2*h);
        int x0=cx-half,x1=cx+half;
        if(x1>x0)box(x0,y+j,x1-x0,1,0,c);
    }
}
static void wd_draw_poly(WdPage *p,WdItem *it,int oy){
    int n=it->pad;if(n<3)return;
    const u8 *b=(const u8*)(p->pool+it->text);
    int px[256],py[256];
    int minY=32767,maxY=-32768;
    for(int i=0;i<n;i++){
        px[i]=(short)((u16)b[i*4]|((u16)b[i*4+1]<<8));
        py[i]=(short)((u16)b[i*4+2]|((u16)b[i*4+3]<<8));
        if(py[i]<minY)minY=py[i];if(py[i]>maxY)maxY=py[i];
    }
    if(maxY-minY>1400)return;
    int xs[256];
    for(int y=minY;y<=maxY;y++){
        int sy=y+oy;if(sy<0||sy>=height)continue;
        int cnt=0;
        for(int i=0;i<n;i++){
            int j=(i+1)%n;int yi=py[i],yj=py[j];
            if((yi<=y && yj>y)||(yj<=y && yi>y)){
                int x=px[i]+((y-yi)*(px[j]-px[i]))/(yj-yi);
                if(cnt<256)xs[cnt++]=x;
            }
        }
        for(int a=1;a<cnt;a++){int v=xs[a],k=a-1;while(k>=0&&xs[k]>v){xs[k+1]=xs[k];k--;}xs[k+1]=v;}
        for(int a=0;a+1<cnt;a+=2){
            int x0=xs[a],x1=xs[a+1];if(x1>x0)box(x0,sy,x1-x0,1,0,it->color);
        }
    }
}
static void wd_draw(WdPage *p,int viewY,int viewH,int scroll){
    for(int i=0;i<p->count;i++){
        WdItem *it=&p->item[i];
        if(it->kind==WD_SEG){
            line(it->x,viewY+it->y-scroll,it->w,viewY+it->h-scroll,it->color);continue;
        }
        if(it->kind==WD_POLY){wd_draw_poly(p,it,viewY-scroll);continue;}
        int x=it->x,y=viewY+it->y-scroll;
        if(y+it->h<viewY || y>viewY+viewH)continue;
        if(it->kind==WD_RECT){if(it->w>0 && it->h>0)box(x,y,it->w,it->h,it->radius,it->color);}
        else if(it->kind==WD_DISC){wd_draw_disc(x,y,it->w,it->h,it->color);}
                else if(it->kind==WD_LIBICON){lib_icon(x,y,(int)it->href,(int)it->pad,it->color);}
        else if(it->kind==WD_RULE)box(x,y,it->w,1,0,it->color);
        else{
            const char *t=p->pool+it->text;
            if(!*t)continue;
            label(x,y,t,it->color,it->size);
            if(it->kind==WD_UTEXT || (it->kind==WD_LINK && it->pad)){
                int uy=y+(it->size==0?17:it->size==1?20:it->size==2?26:34);
                box(x,uy,it->w,1,0,it->color);
            }
        }
    }
}
// Hit test for links. Returns the href string or 0.
static const char *wd_hit_link(WdPage *p,int x,int y,int viewY,int scroll){
    for(int i=p->count-1;i>=0;i--){
        WdItem *it=&p->item[i];
        if(it->kind!=WD_LINK || !it->href)continue;
        int iy=viewY+it->y-scroll;
        if(hit(x,y,it->x,iy,it->w,it->h))return p->pool+it->href;
    }
    return 0;
}

#include "webrender.h"
