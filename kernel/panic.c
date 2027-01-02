#include "drivers.h"
#include "../drivers/io.h"
extern const u8 emergency[];
static volatile u32 *screen;
static unsigned vw=WIDTH,vh=HEIGHT;
static u32 palWhite[16],palMuted[16];
static u8 glyphBits[2048];

static unsigned rd16(const u8 *p){return p[0]|((unsigned)p[1]<<8);}
static u32 mix(unsigned a,unsigned r,unsigned g,unsigned b){
    return (((22*(15-a)+r*a)/15)<<16)|(((60*(15-a)+g*a)/15)<<8)|((130*(15-a)+b*a)/15);
}
static const u8 *atlas(unsigned off){return emergency+off;}

static int find_glyph(const u8 *at,unsigned cp){
    unsigned n=at[0];
    for(unsigned i=0;i<n;i++)if(at[4+i]==cp)return (int)i;
    return -1;
}
static unsigned unpack_glyph(const u8 *at,unsigned idx){
    unsigned n=at[0];
    const u8 *m=at+4+n+idx*5;
    unsigned w=m[3],h=m[4];
    if(!w||!h)return 0;
    const u8 *tab=at+4+n+n*5;
    unsigned off=rd16(tab+idx*2),end=rd16(tab+(idx+1)*2);
    const u8 *src=tab+(n+1)*2+off;
    unsigned len=end-off,si=0,di=0,cap=h*((w+1)/2);
    if(cap>sizeof glyphBits)cap=sizeof glyphBits;
    while(si<len && di<cap){
        u8 c=src[si++];
        if(c&128){
            unsigned k=(c&127)+2;
            u8 v=si<len?src[si++]:0;
            while(k-- && di<cap)glyphBits[di++]=v;
        }else{
            unsigned k=c+1;
            while(k-- && si<len && di<cap)glyphBits[di++]=src[si++];
        }
    }
    return di;
}
static int draw_text(const u8 *at,int x,int y,const char *s,const u32 *pal,int upper){
    while(*s){
        unsigned cp=(u8)*s++;
        if(upper && cp>='a' && cp<='z')cp-=32;
        int idx=find_glyph(at,cp);
        if(idx<0)idx=find_glyph(at,'?');
        if(idx<0)continue;
        unsigned n=at[0];
        const u8 *m=at+4+n+(unsigned)idx*5;
        unsigned adv=m[0],w=m[3],h=m[4];
        int xo=(signed char)m[1],yo=(signed char)m[2];
        if(w && h && unpack_glyph(at,(unsigned)idx)){
            unsigned rb=(w+1)/2;
            for(unsigned gy=0;gy<h;gy++){
                int py=y+yo+(int)gy;
                if((unsigned)py>=vh)continue;
                for(unsigned gx=0;gx<w;gx++){
                    unsigned byte=glyphBits[gy*rb+(gx>>1)];
                    unsigned a=(gx&1)?(byte&15):(byte>>4);
                    if(!a)continue;
                    int px=x+xo+(int)gx;
                    if((unsigned)px<vw)screen[(unsigned)py*vw+(unsigned)px]=pal[a];
                }
            }
        }
        x+=(int)adv;
        if(x>=(int)vw)break;
    }
    return x;
}
static void hline(int y){
    if(vw<220 || (int)y>= (int)vh-4)return;
    u32 c=mix(3,255,255,255);
    for(unsigned x=96;x+96<vw;x++)screen[(unsigned)y*vw+x]=c;
}
static void field(int y,const char *s,u32 value){
    char hex[]="0x00000000";
    for(int j=9;j>=2;j--){hex[j]="0123456789ABCDEF"[value&15];value>>=4;}
    logline(s);logline(hex);
    if(!screen)return;
    const u8 *body=atlas(rd16(emergency));
    draw_text(body,100,y,s,palMuted,0);
    draw_text(body,396,y,hex,palWhite,0);
}
void fatal(const char *reason,unsigned v,unsigned error,unsigned ip,unsigned address,unsigned pid){
    asm volatile("cli; cld");
    if(video.panic_begin)video.panic_begin();
    logline("STATKY STOP");logline(reason);
    screen=(volatile u32*)video.base;
    vw=video.width?video.width:WIDTH;vh=video.height?video.height:HEIGHT;
    for(unsigned a=0;a<16;a++){
        palWhite[a]=mix(a,255,255,255);
        palMuted[a]=mix(a,198,216,245);
    }
    if(screen){
        for(unsigned j=0;j<vw*vh;j++)screen[j]=0x163c82;
        const u8 *body=atlas(rd16(emergency));
        const u8 *head=atlas(rd16(emergency+2));
        const u8 *hero=atlas(rd16(emergency+4));
        // Windows 11 style hierarchy: large sad face, bold stop reason, then
        // regular body copy, all rendered from antialiased HarmonyOS outlines.
        draw_text(hero,96,34,":(",palWhite,0);
        draw_text(head,100,166,reason,palWhite,1);
        draw_text(body,100,222,"Statky OS Panic ! The system stopped to protect your data.",palWhite,0);
        hline(276);
        int row=296;
        field(row,"Stop code",v);row+=46;
        if(pid!=~0u){
            field(row,"Error",error);row+=46;
            field(row,"Instruction",ip);row+=46;
        }else if(v==0x44534b01){
            draw_text(body,100,row+8,"Prism.stx did not restart within 4 seconds.",palMuted,0);
            draw_text(body,100,row+50,"Desktop input and display are unavailable.",palMuted,0);
            row+=92;
        }
        if(v==14){field(row,"Fault address",address);row+=46;}
        if(pid!=~0u){field(row,"Active PID",pid);row+=46;}
        hline(612);
        draw_text(body,100,636,"Press R to restart the virtual machine.",palMuted,0);
    }
    if(video.panic_flush)video.panic_flush();
    // The panels above wrote straight into VRAM, which does not refresh by
    // itself on VMware/QEMU SVGA. Flush the whole frame through the display
    // driver so the blue screen actually shows up.
    if(screen && video.paint){
        Rect full={0,0,vw,vh};
        video.paint((const u32*)screen,&full);
    }
    for(;;){
        unsigned s=inb(0x64);
        if(s&1){u8 k=inb(0x60);if(!(s&32) && k==0x13)outb(0x64,0xfe);}
        asm volatile("pause");
    }
}
void panic(const char *reason){fatal(reason,0x53544f50,0,0,0,~0u);}
