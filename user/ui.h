#pragma once
#include "../abi.h"
#include "iconlib.h"
extern const u8 font[];
// Statky Native UI (SUI): tiny immediate-mode C drawing layer. Windows and
// native apps draw directly without an external toolkit, much like Win32/GDI.
// Higher-level WinUI-style components live in statdesign.h.
extern const u8 fontcjk[];
enum { INK=0x202124, DIM=0x565b61, LINE=0xe5e6e8, PANEL=0xf5f6f8, ACTIVE=0xe5f1fc, BLUE=0x0067c0, WHITE=0xffffff, GREEN=0x078e79 };
enum {
    UI_RADIUS=10,        // system window corner radius
    UI_CARD_RADIUS=12,   // cards and flyout tiles
    UI_CONTROL_RADIUS=8, // buttons and inputs
    UI_TITLE_H=46        // title bar height
};
#define UI_BORDER 0xc7ccd5
#define UI_BORDER_ACTIVE 0xa8b1bf
#define UI_FIELD 0xd9dee7
#define UI_HOVER 0xe8f1fc
#ifndef STATKY_LIBC
void *memcpy(void *d,const void *s,unsigned n){u8 *a=d;const u8 *b=s;while(n--)*a++=*b++;return d;}
void *memset(void *d,int c,unsigned n){u8 *a=d;while(n--)*a++=(u8)c;return d;}
#endif
static u32 *pixels;
static int width,height;
// Dirty-rectangle clip: active only when pixels == clipBase (the canvas).
// Lets the compositor repaint just a damaged rectangle while dragging.
static u32 *clipBase;
static int clipOn,clipX0,clipY0,clipX1,clipY1,clipW,clipH;
static void clip_to(u32 *base,int x0,int y0,int x1,int y1,int w,int h){clipBase=base;clipOn=1;clipX0=x0;clipY0=y0;clipX1=x1;clipY1=y1;clipW=w;clipH=h;}
static void set_clip(u32 *base,int on,int x0,int y0,int x1,int y1){clipBase=base;clipOn=on;clipX0=x0;clipY0=y0;clipX1=x1;clipY1=y1;}
static void target(u32 *buf,int w,int h){pixels=buf;width=w;height=h;}
// Poll the client rectangle published by the compositor. Returns 1 when the
// logical window size changed, so the caller can re-target its surface.
#ifdef USER
static int client_sync(int *w,int *h){
    unsigned s=winsize_get();
    int nw=(int)(s&4095),nh=(int)((s>>12)&4095);
    if(nw<1 || nh<1 || nw*(long)nh>(long)WIN_MAX_PIXELS)return 0;
    if(nw==*w && nh==*h)return 0;
    *w=nw;*h=nh;return 1;
}
#endif
static int clamp(int a,int lo,int hi){return a<lo?lo:a>hi?hi:a;}
static int ab(int a){return a<0?-a:a;}
static int hit(int x,int y,int a,int b,int w,int h){return x>=a && y>=b && x<a+w && y<b+h;}
static u32 mix(u32 a,u32 b,unsigned t){
    u32 rb=(((a&0xff00ff)*(256-t)+(b&0xff00ff)*t)>>8)&0xff00ff;
    return rb|((((a&0xff00)*(256-t)+(b&0xff00)*t)>>8)&0xff00);
}
// ---- Cached geometry and typography tables ---------------------------------
// Rounded corners used to evaluate a 64-sample integral for every corner pixel
// on every repaint. The result only depends on (radius,x,y), so precompute it
// once per module (17^3 bytes) instead of making cards and scrolling CPU-bound.
static u8 ui_cov[17][17][17];
static int ui_ready;
static int coverage_raw(int x,int y,int r){
    if(x>=r || y>=r)return 256;
    int dx=r-x,dy=r-y;
    if(dx*dx+dy*dy<=r*r)return 256;
    if((dx-1)*(dx-1)+(dy-1)*(dy-1)>=r*r)return 0;
    int sum=0;
    for(int v=1;v<16;v+=2)for(int u=1;u<16;u+=2){
        int a=dx*16-u,b=dy*16-v;sum+=a*a+b*b<=r*r*256;
    }
    return sum*4;
}
static void ui_init(void){
    if(ui_ready)return;
    for(int r=1;r<=16;r++)for(int y=0;y<r;y++)for(int x=0;x<r;x++){
        int v=coverage_raw(x,y,r);
        ui_cov[r][y][x]=(u8)(v>=256?255:v);
    }
    ui_ready=1;
}
static int coverage(int x,int y,int r){
    if(r<=0 || x>=r || y>=r)return 256;
    if(r<=16){
        if(!ui_ready)ui_init();
        int v=ui_cov[r][y][x];
        return v==255?256:v;
    }
    return coverage_raw(x,y,r);
}
static int in_clip(int x,int y){
    return !(clipOn && pixels==clipBase && (x<clipX0 || x>=clipX1 || y<clipY0 || y>=clipY1));
}
// Fast horizontal span fills: opaque spans are emitted in 8-pixel batches
// instead of a bounds+clip-checked dot() call per pixel.
static void fill_span(int x,int y,int w,u32 c){
    if(w<=0 || (unsigned)y>=(unsigned)height)return;
    int x0=x,x1=x+w;
    if(clipOn && pixels==clipBase){
        if(y<clipY0 || y>=clipY1)return;
        if(x0<clipX0)x0=clipX0;
        if(x1>clipX1)x1=clipX1;
    }
    if(x0<0)x0=0;
    if(x1>width)x1=width;
    if(x1<=x0)return;
    u32 *p=pixels+y*width+x0;int n=x1-x0;
    while(n>=8){p[0]=c;p[1]=c;p[2]=c;p[3]=c;p[4]=c;p[5]=c;p[6]=c;p[7]=c;p+=8;n-=8;}
    while(n--)*p++=c;
}
static void dot(int x,int y,u32 c){
    if(!in_clip(x,y))return;
    if((unsigned)x<(unsigned)width && (unsigned)y<(unsigned)height)pixels[y*width+x]=c;
}
static void blend(int x,int y,u32 c,int a){
    if(a<=0 || !in_clip(x,y))return;
    if((unsigned)x<(unsigned)width && (unsigned)y<(unsigned)height){
        if(a>=256){pixels[y*width+x]=c;return;}
        u32 *p=pixels+y*width+x;*p=mix(*p,c,a);
    }
}
static void box(int x,int y,int w,int h,int r,u32 c){
    if(w<=0 || h<=0)return;
    if(clipOn && pixels==clipBase){
        if(y>=clipY1 || y+h<=clipY0 || x>=clipX1 || x+w<=clipX0)return;
    }
    r=clamp(r,0,(w<h?w:h)/2);
    if(!r){for(int j=0;j<h;j++)fill_span(x,y+j,w,c);return;}
    for(int j=0;j<h;j++){
        int dy=j<h/2?j:h-1-j;
        if(dy>=r){fill_span(x,y+j,w,c);continue;}
        int edge=0;
        for(;edge<r;edge++){
            int a=coverage(edge,dy,r);
            if(a==256)break;
            if(a){blend(x+edge,y+j,c,a);blend(x+w-1-edge,y+j,c,a);}
        }
        fill_span(x+edge,y+j,w-2*edge,c);
    }
}
static void line(int x,int y,int a,int b,u32 c){
    int dx=a-x,dy=b-y,n=ab(dx)>ab(dy)?ab(dx):ab(dy);
    if(!n){dot(x,y,c);return;}
    for(int i=0;i<=n;i++){
        int u=x*256+dx*i*256/n,v=y*256+dy*i*256/n;
        if(ab(dx)>=ab(dy)){blend(u>>8,v>>8,c,256-(v&255));blend(u>>8,(v>>8)+1,c,v&255);}
        else{blend(u>>8,v>>8,c,256-(u&255));blend((u>>8)+1,v>>8,c,u&255);}
    }
}
// Shared caption glyphs: 1px minimise rule and 10px close cross inside the
// right-hand 92px zone used by DWM and by custom-chrome apps (Browser, Terminal).
static void caption_controls(int w,int cy,u32 ink){
    box(w-77,cy,12,1,0,ink);
    for(int j=-5;j<=5;j++){dot(w-29+j,cy+j,ink);dot(w-29+j,cy-j,ink);}
}
static int last_glyph_cp=32;
static int cjk_find(unsigned cp){
    const u8 *f=fontcjk;int n=*(const int*)f;const u16 *keys=(const u16*)(f+4);
    int lo=0,hi=n;
    while(lo<hi){int mid=(lo+hi)/2;if(keys[mid]==cp)return mid;if(keys[mid]<cp)lo=mid+1;else hi=mid;}
    return -1;
}
static int cjk_adv(int size){return size==0?16:size==1?16:size==2?22:30;}
// Packed 16x18 glyph: 18 big-endian row bitmasks, then 4-bit alpha for set pixels.
static void cjk_load(const u8 *f,int n,int idx,u8 *g){
    const u32 *offs=(const u32*)(f+4+n*2);
    const u8 *p=f+offs[idx];
    const u8 *m=p,*dp=p+36;int pos=0;
    for(int y=0;y<18;y++){
        int mask=(m[y*2]<<8)|m[y*2+1];
        for(int x=0;x<16;x++){
            u8 a=0;
            if(mask&(0x8000>>x)){u8 b=dp[pos>>1];a=(pos&1)?(b&15):(b>>4);pos++;}
            g[y*16+x]=a;
        }
    }
}
static int cjk_bil18(const u8 *g,int fx,int fy){
    int x0=fx>>4,y0=fy>>4,tx=fx&15,ty=fy&15;
    if(x0>15)x0=15;if(y0>17)y0=17;
    int x1=x0<15?x0+1:x0,y1=y0<17?y0+1:y0;
    int a=g[y0*16+x0]*(16-tx)+g[y0*16+x1]*tx;
    int b=g[y1*16+x0]*(16-tx)+g[y1*16+x1]*tx;
    return ((a*(16-ty)+b*ty)*17)>>8;
}
static void cjk_draw(int x,int y,unsigned cp,int size,u32 color){
    int idx=cjk_find(cp);if(idx<0)return;
    int n=*(const int*)fontcjk;
    u8 g[18*16];
    cjk_load(fontcjk,n,idx,g);
    int sz=cjk_adv(size);
    if(sz==16){
        for(int j=0;j<18;j++)for(int i=0;i<16;i++){
            int a=g[j*16+i];if(a)blend(x+i,y+j,color,a*17);
        }
        return;
    }
    if(sz>16){
        int dw=(sz*16+9)/18,dx=(sz-dw)/2;
        for(int j=0;j<sz;j++){
            int fy=((2*j+1)*144)/sz;
            for(int i=0;i<dw;i++){
                int fx=((2*i+1)*128)/dw;
                int a=cjk_bil18(g,fx,fy);
                if(a*115/100<112)a=0;
                if(a)blend(x+dx+i,y+j,color,255);
            }
        }
        return;
    }
}
static int glyph(const char **s){
    const u8 *p=(const u8*)*s;int k=*p++;
    if(k>=224){k=((k&15)<<12)|((p[0]&63)<<6)|(p[1]&63);p+=2;}
    else if(k>=192)k=((k&31)<<6)|(*p++&63);
    *s=(const char*)p;last_glyph_cp=k;
    int lo=0,hi=*(const int*)font;const u16 *keys=(const u16*)(font+4);
    while(lo<hi){
        int mid=(lo+hi)/2;
        if(keys[mid]==k)return mid;
        if(keys[mid]<k)lo=mid+1;else hi=mid;
    }
    return 0;
}
static const u8 *glyph_start(int size,int *pw,int *ph){
    const int sizes[]={14,16,22,30};
    int count=*(const int*)font,w=sizes[size]+4,h=w+4;
    const u8 *start=font+4+count*2;
    for(int i=0;i<size;i++)start+=count*(1+(sizes[i]+4)*(sizes[i]+8)/2);
    if(pw)*pw=w;if(ph)*ph=h;
    return start;
}
static int label(int x,int y,const char *s,u32 color,int size){
    int w,h;const u8 *start=glyph_start(size,&w,&h);
    while(*s){
        int gi=glyph(&s);
        if(last_glyph_cp>=128 && gi==0 && cjk_find((unsigned)last_glyph_cp)>=0){
            cjk_draw(x,y,(unsigned)last_glyph_cp,size,color);x+=cjk_adv(size);continue;
        }
        const u8 *p=start+gi*(1+w*h/2);
        int advance=*p++;
        if(clipOn && pixels==clipBase && (x>=clipX1 || x+w<=clipX0 || y>=clipY1 || y+h<=clipY0)){
            p+=w*h/2;
        }else{
            for(int j=0;j<h;j++)for(int i=0;i<w;i+=2){
                int a=*p++;
                if(a&240)blend(x+i,y+j,color,(a>>4)*17);
                if(a&15)blend(x+i+1,y+j,color,(a&15)*17);
            }
        }
        x+=advance;
    }
    return x;
}
// Advance width of label() without drawing, for centring text accurately.
static int label_w(const char *s,int size){
    const int sizes[]={14,16,22,30};
    int count=*(const int*)font,w=sizes[size]+4,h=w+4;
    const u8 *start=font+4+count*2;
    for(int i=0;i<size;i++)start+=count*(1+(sizes[i]+4)*(sizes[i]+8)/2);
    int x=0;
    while(*s){int gi=glyph(&s);if(last_glyph_cp>=128 && gi==0 && cjk_find((unsigned)last_glyph_cp)>=0){x+=cjk_adv(size);continue;}const u8 *p=start+gi*(1+w*h/2);x+=*p;}
    return x;
}
static int number(int x,int y,u32 v,const char *unit,u32 color,int size){
    char buf[12];int n=11;buf[n]=0;
    do{buf[--n]='0'+v%10;v/=10;}while(v);
    return label(label(x,y,buf+n,color,size),y,unit,color,size);
}
// ---- Unified controls -------------------------------------------------------
// A filled rounded rectangle with a crisp 1px hairline border. All system
// surfaces use this so cards, buttons and popovers share one visual grammar.
static void ui_border_rect(int x,int y,int w,int h,int r,u32 fill,u32 border){
    if(w<2 || h<2)return;
    box(x,y,w,h,r,border);
    box(x+1,y+1,w-2,h-2,r>1?r-1:0,fill);
}
static void ui_card(int x,int y,int w,int h,int r,u32 fill,u32 border){
    ui_border_rect(x,y,w,h,r,fill,border);
}
static void ui_button(int x,int y,int w,int h,const char *text,int size,int primary,int hover,int disabled){
    u32 fill=disabled?0xe8ebf0:primary?(hover?0x1876ce:BLUE):(hover?UI_HOVER:WHITE);
    u32 edge=disabled?0xd8dde6:primary?mix(BLUE,0x000000,36):UI_FIELD;
    ui_border_rect(x,y,w,h,UI_CONTROL_RADIUS,fill,edge);
    int tw=label_w(text,size);
    int ty=y+(h-(size+4))/2-1;
    label(x+(w-tw)/2,ty,text,disabled?0x9aa3af:primary?WHITE:INK,size);
}
static void ui_input(int x,int y,int w,int h,const char *text,int focus,const char *placeholder){
    ui_border_rect(x,y,w,h,UI_CONTROL_RADIUS,WHITE,focus?mix(BLUE,WHITE,80):UI_FIELD);
    if(focus)box(x+2,y+h-3,w-4,2,1,BLUE);
    if(text && *text)label(x+14,y+(h-18)/2,text,INK,0);
    else if(placeholder)label(x+14,y+(h-18)/2,placeholder,DIM,0);
}
// ---- System icon library (build/iconlib.bin, source: icon/svg/dark) --------
// u32 count; count * { char name[24]; u32 maskOffset; }; then per icon, in
// SIZES order (48,36,24,20), size*size 8-bit alpha masks. Nonzero-winding
// scanline rasterizer in tools/iconlib.js; tint here to any colour.
extern const u8 iconlib[];
static void lib_icon(int x,int y,int id,int size,u32 color){
    const unsigned char *b=iconlib;
    unsigned count=*(const unsigned*)b;
    if((unsigned)id>=count)return;
    int idx=size==36?0:size==24?1:size==20?2:-1;
    if(idx<0)return;
    unsigned base=*(const unsigned*)(b+4+id*28+24);
    unsigned off=idx==0?0:idx==1?1296:1872;
    const u8 *m=b+base+off;
    for(int j=0;j<size;j++)for(int i=0;i<size;i++){
        int a=m[j*size+i];
        if(a)blend(x+i,y+j,color,a);
    }
}
extern const u32 icons[];
// App icon sheet: 10 filled app icons (0..9); system glyphs come from the
// icon library (lib_icon) instead of the old Lucide sheet.
static void icon(int x,int y,int id,int w){
    if(id==22){
        // Storefront with a striped awning, sampled on a 48-unit grid.
        const u32 stripe[]={0x197ddf,0x57d7d1,0x18afa9,0x57d7d1,0x197ddf};
        for(int j=0;j<w;j++)for(int i=0;i<w;i++){
            unsigned r=0,g=0,b=0,n=0;
            for(int k=0;k<4;k++){
                int u=(4*i+1+2*(k&1))*12/w,v=(4*j+1+(k&2))*12/w;
                u32 c=0;
                if(u>=6 && u<42 && v>=16 && v<44 && (v<42 || (u>=8 && u<40)))c=0x2254b8;
                if(v>=27 && v<38 && u>=11 && u<25)c=0xbbefff;
                if(v>=27 && v<44 && u>=29 && u<37)c=WHITE;
                int dx=u-4;
                if(dx>=0 && dx<40){
                    int a=dx%8-4;
                    if((v>=5 && v<=18 && u>=9-(v-5)*5/13 && u<39+(v-5)*5/13)
                       || (v>=18 && a*a+(v-18)*(v-18)<=16))c=stripe[dx/8];
                }
                if(c){r+=c>>16;g+=(c>>8)&255;b+=c&255;n++;}
            }
            if(n)blend(x+i,y+j,(r/n<<16)|(g/n<<8)|b/n,n*64);
        }
        return;
    }
    const int sizes[]={48,36,24,20};
    int off=0;
    for(int i=0;i<4 && sizes[i]!=w;i++)off+=22*sizes[i]*sizes[i];
    if(off>=22*(2304+1296+576+400) || id<0 || id>=22)return;
    const u32 *s=icons+off+id*w*w;
    for(int j=0;j<w;j++)for(int i=0;i<w;i++){
        u32 p=*s++;if(p>>24)blend(x+i,y+j,p&0xffffff,(p>>24)+1);
    }
}

static int draw_art(int x,int y,int size,const AppArt *art){
    if(art->magic!=ART_MAGIC || !art->hasIcon)return 0;
    for(int j=0;j<size;j++)for(int i=0;i<size;i++){
        unsigned c=art->pixels[(j*32/size)*32+i*32/size];
        unsigned rgb=((c>>8&15)<<16)|((c>>4&15)<<8)|(c&15);
        if(c>>12)blend(x+i,y+j,rgb*17,(c>>12)*17+1);
    }
    return 1;
}
// Antialiased vector navigation glyphs on a 20x20 grid (1/8 pixel units).
static int isqrt(int v){int lo=0,hi=1024;while(lo<hi){int m=(lo+hi+1)>>1;if(m*m<=v)lo=m;else hi=m-1;}return lo;}
static int nav_dist(int px,int py,int ax,int ay,int bx,int by){
    int dx=bx-ax,dy=by-ay,l=dx*dx+dy*dy;
    int t=l?((px-ax)*dx+(py-ay)*dy)*256/l:0;
    if(t<0)t=0;if(t>256)t=256;
    int qx=ax+(dx*t>>8)-px,qy=ay+(dy*t>>8)-py;
    return isqrt(qx*qx+qy*qy);
}
static void nav_line(int x,int y,int ax,int ay,int bx,int by,u32 c,int hw){
    int x0=(ax<bx?ax:bx)-hw-8,x1=(ax>bx?ax:bx)+hw+8;
    int y0=(ay<by?ay:by)-hw-8,y1=(ay>by?ay:by)+hw+8;
    if(x0<0)x0=0;if(y0<0)y0=0;if(x1>152)x1=152;if(y1>152)y1=152;
    for(int j=y0>>3;j<=y1>>3;j++)for(int i=x0>>3;i<=x1>>3;i++){
        int d=nav_dist(i*8+4,j*8+4,ax,ay,bx,by);
        int a=hw+4-d;if(a<=0)continue;if(a>8)a=8;
        blend(x+i,y+j,c,a*32);
    }
}
static void nav_icon(int x,int y,int id,u32 c){
    if(id==0||id==1){          // back / forward chevrons
        int ex=id?56:104,mx=id?104:56;
        nav_line(x,y,ex,32,mx,80,c,7);
        nav_line(x,y,mx,80,ex,128,c,7);
    }
}
// Reload / loading control on the same 20x20 grid as the nav chevrons.
// spin < 0 draws the idle circular reload arrow; spin >= 0 draws a rotating
// 270-degree progress arc for an in-flight load.
static void nav_reload(int x,int y,u32 c,int spin){
    static const short cs[15]={0,-265,-512,-724,-887,-989,-1024,-989,-887,-724,-512,-265,0,265,512};
    static const short sn[15]={1024,989,887,724,512,265,0,-265,-512,-724,-887,-989,-1024,-989,-887};
    int px[15],py[15];
    if(spin<0){
        for(int k=0;k<15;k++){px[k]=80+((cs[k]*48)>>10);py[k]=80-((sn[k]*48)>>10);}
        for(int k=0;k<14;k++)nav_line(x,y,px[k],py[k],px[k+1],py[k+1],c,6);
        nav_line(x,y,116,28,95,17,c,6);
        nav_line(x,y,116,28,93,41,c,6);
        return;
    }
    static const short cc[16]={1024,924,707,383,0,-383,-707,-924,-1024,-924,-707,-383,0,383,707,924};
    static const short ss[16]={0,383,707,924,1024,924,707,383,0,-383,-707,-924,-1024,-924,-707,-383};
    for(int k=0;k<16;k++){px[k]=80+((cc[k]*46)>>10);py[k]=80-((ss[k]*46)>>10);}
    int st=spin&15;
    for(int k=0;k<12;k++)nav_line(x,y,px[(st+k)&15],py[(st+k)&15],px[(st+k+1)&15],py[(st+k+1)&15],c,6);
}

static inline const char *volume_title(unsigned v){
    return v==0?"系统 /":v==1?"个人 /home":v==2?"数据 /disk2":"数据 /disk3";
}
static inline void disk_capacity(char *dst,unsigned mib){
    unsigned value=mib>=1024?mib/1024:mib;
    char rev[12];int n=0;
    do{rev[n++]='0'+value%10;value/=10;}while(value);
    while(n)*dst++=rev[--n];
    if(mib>=1024 && mib%1024){*dst++='.';*dst++='0'+mib%1024*10/1024;}
    const char *unit=mib>=1024?" GiB":" MiB";
    do{*dst++=*unit;}while(*unit++);
}
