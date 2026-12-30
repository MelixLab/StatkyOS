#pragma once
#include "ui.h"
// Statky Design (SD) — the system's WinUI3-style design language.
// SUI (ui.h) is the bare-metal C drawing layer, comparable to Win32/GDI:
// applications can call it directly with zero external libraries. SD is the
// optional higher-level specification: tokens, glass surfaces, cards, buttons
// and inputs that all native shell surfaces share so the OS looks coherent.
typedef struct {
    u32 accent, accentHover, surface, surfaceAlt, card, border, borderStrong;
    u32 text, muted, danger, field, glass, shadow;
    int radiusWindow, radiusCard, radiusControl, radiusPill, titleH;
} SkTheme;
static const SkTheme skTheme={
    BLUE,0x1876ce,WHITE,0xf4f7fb,0xf7f9fc,UI_BORDER,UI_BORDER_ACTIVE,
    INK,DIM,0xc32943,UI_FIELD,0xf8fafd,0x0f173b,
    UI_RADIUS,UI_CARD_RADIUS,UI_CONTROL_RADIUS,16,UI_TITLE_H
};
static int sk_card(int x,int y,int w,int h,int r,u32 fill,u32 border){
    ui_border_rect(x,y,w,h,r,fill,border);
    return 0;
}
static int sk_button(int x,int y,int w,int h,const char *text,int size,int primary,int hover,int disabled){
    ui_button(x,y,w,h,text,size,primary,hover,disabled);
    return 0;
}
static int sk_input(int x,int y,int w,int h,const char *text,int focus,const char *placeholder){
    ui_input(x,y,w,h,text,focus,placeholder);
    return 0;
}
// Frosted translucent capsule used by the floating dock and status island.
// Unlike sk_card this blends into whatever pixels are already underneath it.
static void sk_glass_panel(int x,int y,int w,int h,int r,int fillAlpha,u32 border){
    if(w<4 || h<4)return;
    u32 fill=skTheme.glass;
    for(int j=0;j<h;j++){
        int dy=j<h/2?j:h-1-j;
        if(dy>=r){for(int k=0;k<w;k++)blend(x+k,y+j,fill,fillAlpha);continue;}
        for(int k=0;k<r;k++){
            int a=coverage(k,dy,r);
            if(a)blend(x+k,y+j,fill,fillAlpha*a/256);
            if(a)blend(x+w-1-k,y+j,fill,fillAlpha*a/256);
        }
        for(int k=r;k<w-r;k++)blend(x+k,y+j,fill,fillAlpha);
    }
    // 1px hairline outline, rounded at the corners.
    int a=210;
    int xa=x+r,xb=x+w-r-1;
    if(xb>=xa)for(int px=xa;px<=xb;px++){blend(px,y,border,a);blend(px,y+h-1,border,a);}
    int ya=y+r,yb=y+h-r-1;
    if(yb>=ya)for(int py=ya;py<=yb;py++){blend(x,py,border,a);blend(x+w-1,py,border,a);}
    for(int cy=0;cy<r;cy++)for(int cx=0;cx<r;cx++){
        int outer=coverage(cx,cy,r);
        int inner=(cx>=1 && cy>=1)?coverage(cx-1,cy-1,r-1):0;
        int ring=outer-inner;
        if(ring<=0)continue;
        int aa=a*ring/256;
        blend(x+cx,y+cy,border,aa);
        blend(x+w-1-cx,y+cy,border,aa);
        blend(x+cx,y+h-1-cy,border,aa);
        blend(x+w-1-cx,y+h-1-cy,border,aa);
    }
}
