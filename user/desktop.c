// Desktop.stx — the desktop shell. It paints the wallpaper into the shared
// BACK buffer. Windows, hairlines, the floating glass dock, status capsule and
// flyouts are composed by Prism.stx above this layer.
#include "ui.h"
#include "wallpaper_data.h"
static u32 *const back=(void*)BACK;
static Stats st;
static int sw=WIDTH,sh=HEIGHT,theme;
static u32 rgb565(unsigned short p){
    unsigned r=(p>>11)&31,g=(p>>5)&63,b=p&31;
    r=(r<<3)|(r>>2);g=(g<<2)|(g>>4);
    b=(b<<3)|(b>>2);
    return (r<<16)|(g<<8)|b;
}
// Original OpenHarmony-inspired "space light" wallpapers: airy ice prism for
// the light theme, deep luminous glass loop for the dark theme. Stored as a
// compact 480x300 RGB565 source and bilinearly upscaled to any panel size.
static void wallpaper(void){
    const unsigned short *src=theme?wall_dark_px:wall_light_px;
    for(int y=0;y<sh;y++){
        int fy=y*WALL_H*256/sh;
        int y0=fy>>8,wy=fy&255;
        if(y0>=WALL_H-1){y0=WALL_H-1;wy=0;}
        int y1=y0<WALL_H-1?y0+1:y0;
        const unsigned short *s0=src+y0*WALL_W,*s1=src+y1*WALL_W;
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
    wallpaper();
    call(COMMIT,(u32)BACK);
    for(;;){
        call(QUERY,(u32)&st);
        int dirty=0;
        if((int)(st.theme&1)!=theme){theme=st.theme&1;dirty=1;}
        if(st.screenW && ((int)st.screenW!=sw || (int)st.screenH!=sh)){
            sw=st.screenW;sh=st.screenH;target(back,sw,sh);dirty=1;
        }
        if(dirty){wallpaper();call(COMMIT,(u32)BACK);}
        call(WAIT,0);
    }
}
