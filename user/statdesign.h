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
    UI_RADIUS,UI_CARD_RADIUS,UI_CONTROL_RADIUS,24,UI_TITLE_H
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
// ---- Continuous ("G2-like") squircle corners --------------------------------
// A circular arc joins a straight edge with a curvature jump, which reads as
// a kink at large radii. This is a true G2-continuous superellipse corner
// (exponent 2.25): as round as a circular arc, yet the curvature eases to zero
// where it meets each straight edge, like the HarmonyOS capsules/app icons.
#define SK_SQ_MAX 24
static u8 sk_sq_tab[SK_SQ_MAX+1][SK_SQ_MAX+1][SK_SQ_MAX+1];
static u32 sk_pow_lut[257];
static int sk_sq_ready;
static void sk_sq_init(void){
    if(sk_sq_ready)return;
    // t^2.25 in Q16 for t in [0,1] (T=t*256): t^2 * fourth_root(t).
    for(int t=0;t<=256;t++){
        int q=isqrt(t*256),r4=isqrt(q*256);
        sk_pow_lut[t]=(u32)((u32)(t*t)*(u32)r4>>8);
    }
    for(int r=1;r<=SK_SQ_MAX;r++){
        unsigned R=(unsigned)r*8u;
        for(int y=0;y<r;y++)for(int x=0;x<r;x++){
            int hit=0;
            for(int v=0;v<8;v++)for(int u=0;u<8;u++){
                unsigned dx=R-(unsigned)(x*8+u);
                unsigned dy=R-(unsigned)(y*8+v);
                unsigned tx=(dx*256+R/2)/R,ty=(dy*256+R/2)/R;
                if(sk_pow_lut[tx]+sk_pow_lut[ty]<=65536u)hit++;
            }
            sk_sq_tab[r][y][x]=(u8)(hit>=64?255:hit*4);
        }
    }
    sk_sq_ready=1;
}
static int sk_sq_cov(int x,int y,int r){
    if(r<=0 || x>=r || y>=r)return 256;
    if(r>SK_SQ_MAX)r=SK_SQ_MAX;
    if(!sk_sq_ready)sk_sq_init();
    return sk_sq_tab[r][y][x];
}
// ---- Real Mica backdrop (blurred wallpaper + vibrancy + frosted tint) -------
// Samples the desktop wallpaper layer directly (Windows Mica semantics: the
// material refracts the blurred wallpaper, not a flat white rectangle mixed
// over the canvas). A 3x3 wide-kernel tap gives smooth bokeh-like color drift
// across the capsule with negligible cost; saturation is lifted before the
// cool frost tint, and a top sheen + hairline rim supply the glass edge light.
static u32 sk_mica_sample(int sx,int sy,u32 *wall){
    int r=0,g=0,b=0;
    for(int j=-1;j<=1;j++)for(int i=-1;i<=1;i++){
        int xx=clamp(sx+i*10,0,width-1),yy=clamp(sy+j*10,0,height-1);
        u32 c=wall[yy*width+xx];
        r+=c>>16&255;g+=c>>8&255;b+=c&255;
    }
    return (u32)((r/9)<<16|(g/9)<<8|b/9);
}
// Frosted translucent capsule used by the floating dock and status island.
static void sk_glass_panel(int x,int y,int w,int h,int r,int fillAlpha,u32 border){
    if(w<4 || h<4)return;
    // The backdrop is sampled from the wallpaper layer, so the glass result is
    // deterministic per pixel. When a partial damage band is being recomposed
    // only fill pixels inside that band: hover-only updates (dock lift, status
    // hotspots) then cost a small strip instead of the whole capsule.
    int savedClip=clipOn;clipOn=0;
    int i0=0,i1=w,j0=0,j1=h;
    if(savedClip && pixels==clipBase){
        int a=clipX0-x;if(a>i0)i0=a;
        a=clipX1-x;if(a<i1)i1=a;
        a=clipY0-y;if(a>j0)j0=a;
        a=clipY1-y;if(a<j1)j1=a;
    }
    if(i1<=i0 || j1<=j0){clipOn=savedClip;return;}
    const u32 *wallpaper=(const u32*)BACK;
    for(int j=j0;j<j1;j++){
        int dy=j<h/2?j:h-1-j;
        for(int i=i0;i<i1;i++){
            int sx=x+i,sy=y+j;
            int dx=i<w/2?i:w-1-i;
            int cov=(dx>=r || dy>=r)?256:sk_sq_cov(dx,dy,r);
            if(cov>=255)cov=256;
            if(!cov)continue;
            u32 bc=sk_mica_sample(sx,sy,(u32*)wallpaper);
            int br=bc>>16&255,bg=bc>>8&255,bb=bc&255;
            int l=(br*77+bg*150+bb*29)>>8;
            br=clamp(l+(br-l)*5/4,0,255);
            bg=clamp(l+(bg-l)*5/4,0,255);
            bb=clamp(l+(bb-l)*5/4,0,255);
            int ta=fillAlpha+16-32*j/(h>1?h-1:1);if(ta<0)ta=0;if(ta>255)ta=255;
            u32 filled=mix((u32)(br<<16|bg<<8|bb),skTheme.glass,(unsigned)ta);
            int idx=sy*width+sx;
            pixels[idx]=mix(pixels[idx],filled,(unsigned)cov);
        }
    }
    // Hairline rim: cool-white top catchlight, cooler shaded underside.
    int xa=x+r,xb=x+w-r-1;
    if(xb>=xa)for(int px=xa;px<=xb;px++){
        blend(px,y,0xffffff,150);
        blend(px,y+1,0xffffff,34);
        blend(px,y+h-1,border,96);
    }
    int ya=y+r,yb=y+h-r-1;
    if(yb>=ya)for(int py=ya;py<=yb;py++){
        blend(x,py,0xffffff,96);
        blend(x+w-1,py,border,100);
    }
    for(int cy=0;cy<r;cy++)for(int cx=0;cx<r;cx++){
        int outer=sk_sq_cov(cx,cy,r);
        int inner=(cx>=1 && cy>=1)?sk_sq_cov(cx-1,cy-1,r-1):0;
        int ring=outer-inner;
        if(ring<=0)continue;
        int ta=150*ring/256,tb=96*ring/256;
        blend(x+cx,y+cy,0xffffff,ta);
        blend(x+w-1-cx,y+cy,0xffffff,ta);
        blend(x+cx,y+h-1-cy,border,tb);
        blend(x+w-1-cx,y+h-1-cy,border,tb);
    }
    clipOn=savedClip;
}
