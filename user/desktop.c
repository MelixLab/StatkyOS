// Desktop.stx — the desktop shell. It paints the wallpaper into the shared
// BACK buffer. Windows, hairlines, the floating glass dock, status capsule and
// flyouts are composed by Prism.stx above this layer.
//
// Wallpapers are real system assets under /System/Wallpapers: light.rgb565 and
// dark.rgb565 are 480x300 little-endian RGB565 images, streamed in 4 KiB chunks
// through StatkyFS and bilinearly upscaled to any panel size. Nothing is
// hard-coded into this binary; if an asset is missing a quiet procedural
// fallback keeps the desktop usable.
#include "ui.h"
static u32 *const back=(void*)BACK;
static Stats st;
static int sw=WIDTH,sh=HEIGHT,theme;
static FsReq fsreq;
#define WALL_W 480
#define WALL_H 300
static unsigned short wallbuf[WALL_W*WALL_H];
static int wallOk;
static int same(const char *a,const char *b){
    while(*a && *b && *a==*b){a++;b++;}
    return *a==*b;
}
static int path_inode(const char *path){
    int node=0;
    while(*path=='/')path++;
    while(*path){
        char comp[28];int n=0;
        while(*path && *path!='/' && n<27)comp[n++]=*path++;
        comp[n]=0;
        while(*path=='/')path++;
        if(!comp[0])continue;
        fsreq.vol=0;fsreq.parent=(unsigned)node;fsreq.count=0;fsreq.result=0;
        if(call(FSTABLE,(u32)&fsreq) || fsreq.result<0)return -1;
        int found=-1;
        for(unsigned i=0;i<fsreq.count;i++){
            if(same(fsreq.entries[i].name,comp)){found=(int)fsreq.entries[i].inode;break;}
        }
        if(found<0)return -1;
        node=found;
    }
    return node;
}
static int load_wall(const char *name){
    char path[48]="/System/Wallpapers/";
    int n=0;while(path[n])n++;
    const char *p=name;
    while(*p && n<46)path[n++]=*p++;
    path[n]=0;
    int inode=path_inode(path);
    if(inode<0)return 0;
    unsigned total=WALL_W*WALL_H*2u;
    for(unsigned off=0;off<total;){
        fsreq.vol=0;fsreq.inode=(unsigned)inode;fsreq.offset=off;fsreq.size=0;fsreq.result=0;
        if(call(FSREAD,(u32)&fsreq) || fsreq.result<=0)return 0;
        unsigned got=(unsigned)fsreq.result;
        if(got>total-off)got=total-off;
        u8 *d=(u8*)wallbuf+off;
        for(unsigned i=0;i<got;i++)d[i]=fsreq.data[i];
        off+=got;
    }
    return 1;
}
static u32 rgb565(unsigned short p){
    unsigned r=(p>>11)&31,g=(p>>5)&63,b=p&31;
    r=(r<<3)|(r>>2);g=(g<<2)|(g>>4);
    b=(b<<3)|(b>>2);
    return (r<<16)|(g<<8)|b;
}
// Minimal procedural fallback in case /System/Wallpapers is unavailable.
static u32 fallback_px(int x,int y){
    int gx=x*255/(sw>1?sw-1:1);
    int gy=y*255/(sh>1?sh-1:1);
    if(theme){
        int r=16+gy*12/255,g=28+gy*20/255,b=54+gy*34/255;
        int d=(gx-70)/3;if(d<0)d=-d;
        int glow=255-d*2;if(glow<0)glow=0;
        r+=(glow>>4);g+=glow/5;b+=glow/3;
        if(r>255)r=255;if(g>255)g=255;if(b>255)b=255;
        return (u32)(r<<16|g<<8|b);
    }
    int r=226+gy*18/255,g=237+gy*10/255,b=250+gy*3/255;
    int d=(gx-190)/3;if(d<0)d=-d;
    int glow=140-d;if(glow>0){r-=glow/3;g-=glow/5;b-=glow/12;}
    if(r<0)r=0;if(g<0)g=0;if(b<0)b=0;
    return (u32)(r<<16|g<<8|b);
}
static void paint_fallback(void){
    for(int y=0;y<sh;y++)for(int x=0;x<sw;x++)back[y*sw+x]=fallback_px(x,y);
}
static void load_theme(void){
    wallOk=load_wall(theme?"dark.rgb565":"light.rgb565");
}
static void wallpaper(void){
    if(!wallOk){paint_fallback();return;}
    for(int y=0;y<sh;y++){
        int fy=y*WALL_H*256/sh;
        int y0=fy>>8,wy=fy&255;
        if(y0>=WALL_H-1){y0=WALL_H-1;wy=0;}
        int y1=y0<WALL_H-1?y0+1:y0;
        const unsigned short *s0=wallbuf+y0*WALL_W,*s1=wallbuf+y1*WALL_W;
        for(int x=0;x<sw;x++){
            int fx=x*WALL_W*256/sw;
            int x0=fx>>8,wx=fx&255;
            if(x0>=WALL_W-1){x0=WALL_W-1;wx=0;}
            int x1=x0<WALL_W-1?x0+1:x0;
            u32 c00=rgb565(s0[x0]),c10=rgb565(s0[x1]);
            u32 c01=rgb565(s1[x0]),c11=rgb565(s1[x1]);
            int r=((int)(c00>>16&255)*(256-wx)+(int)(c10>>16&255)*wx)>>8;
            int g=((int)(c00>>8&255)*(256-wx)+(int)(c10>>8&255)*wx)>>8;
            int b=((int)(c00&255)*(256-wx)+(int)(c10&255)*wx)>>8;
            int r1=((int)(c01>>16&255)*(256-wx)+(int)(c11>>16&255)*wx)>>8;
            int g1=((int)(c01>>8&255)*(256-wx)+(int)(c11>>8&255)*wx)>>8;
            int b1=((int)(c01&255)*(256-wx)+(int)(c11&255)*wx)>>8;
            r=(r*(256-wy)+r1*wy)>>8;
            g=(g*(256-wy)+g1*wy)>>8;
            b=(b*(256-wy)+b1*wy)>>8;
            back[y*sw+x]=(u32)(r<<16|g<<8|b);
        }
    }
}
void app(void){
    call(QUERY,(u32)&st);
    sw=st.screenW?st.screenW:WIDTH;sh=st.screenH?st.screenH:HEIGHT;
    target(back,sw,sh);
    theme=st.theme&1;
    load_theme();
    wallpaper();
    call(COMMIT,(u32)BACK);
    for(;;){
        call(QUERY,(u32)&st);
        int dirty=0;
        if((int)(st.theme&1)!=theme){theme=st.theme&1;load_theme();dirty=1;}
        if(st.screenW && ((int)st.screenW!=sw || (int)st.screenH!=sh)){
            sw=st.screenW;sh=st.screenH;target(back,sw,sh);dirty=1;
        }
        if(dirty){wallpaper();call(COMMIT,(u32)BACK);}
        call(WAIT,0);
    }
}
