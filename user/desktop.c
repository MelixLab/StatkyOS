// Desktop.stx — the desktop shell. It owns only the wallpaper and the taskbar
// and paints them into the shared BACK buffer. Every window, border, dock and
// flyout is drawn by the render process (Prism.stx), so ending this process
// never stops application rendering.
#include "ui.h"
static u32 *const back=(void*)BACK;
static Stats st;
static int sw=WIDTH,sh=HEIGHT,theme;
static unsigned lastClk;
static Clock clk;
static int clkOk;
static void blit(u32 *to,const u32 *from,unsigned n){
    asm volatile("rep movsl":"+D"(to),"+S"(from),"+c"(n)::"memory");
}
static int text_w(const char *s,int zh,int asc){
    int w=0;
    for(;*s;s++){u8 c=(u8)*s;if((c&0xc0)==0x80)continue;w+=c>=0x80?zh:asc;}
    return w;
}
// Cache a low-resolution blur while the wallpaper is still unobscured.
// Clock and network refreshes must never resample the painted taskbar.
enum { MICA_STEPS=32, BAR_HEIGHT=52 };
static u32 tint[MICA_STEPS+1];
static void sample_wallpaper(void){
    for(int i=0;i<=MICA_STEPS;i++){
        unsigned r=0,g=0,b=0;
        for(int j=0;j<8;j++)for(int k=-4;k<4;k++){
            int x=clamp(i*sw/MICA_STEPS+k*sw/48,0,sw-1);
            int y=sh-1-j*sh/20;
            u32 c=back[y*sw+x];
            r+=c>>16&255;g+=c>>8&255;b+=c&255;
        }
        tint[i]=((r/64)<<16)|((g/64)<<8)|(b/64);
    }
}
static void wallpaper(void){
    for(int x=0;x<sw;x++){
        int vx=x*WIDTH/sw,u=vx-870,v=vx-220;
        int a=108+u*u/1950,b=290*256-(vx-440)*(vx-440)*256/2000;
        int c=460*256-v*v*256/2360,d=470*256+(vx-1050)*(vx-1050)*256/3100;
        u32 top=mix(theme?0x267877:0xa5ccff,theme?0xcdf2c4:0xe5f5ff,x*256/sw);
        for(int y=0;y<sh;y++){
            int vy=y*HEIGHT/sh;
            u32 col=mix(top,theme?0xaee9cf:0xddf1ff,y*256/sh);
            int z=vy-a;
            if(z>0)col=mix(col,theme?0x72cac1:0x85caff,clamp(z*3,0,240));
            z=vy*256-b;
            if(z>0)col=mix(col,mix(theme?0xc2f4d8:0xbeedff,theme?0x36a6a8:0x2184ec,clamp(z/128+vx/12,0,256)),clamp(z,0,256));
            z=vy*256-c;
            if(z>0)col=mix(col,mix(theme?0x80ded2:0x4fb8ff,theme?0x11627d:0x0749c6,clamp(z/256+vx/7,0,256)),clamp(z,0,256));
            z=vy*256-d;
            if(z>0)col=mix(col,mix(theme?0x32b3ad:0x1479ea,theme?0x12435e:0x07288a,clamp(z/256+vx/8,0,256)),clamp(z,0,256));
            back[y*sw+x]=col;
        }
    }
    sample_wallpaper();
}
static void clock_text(char *out){
    // Prefer the internet clock (NTP) when synced; fall back to the RTC.
    if(st.netTimeOk){
        unsigned t=st.netTime,hh=t/3600%24,mm=t/60%60;
        out[0]='0'+hh/10;out[1]='0'+hh%10;out[2]=':';
        out[3]='0'+mm/10;out[4]='0'+mm%10;out[5]=0;
        return;
    }
    if(clkOk){
        out[0]='0'+clk.hour/10;out[1]='0'+clk.hour%10;out[2]=':';
        out[3]='0'+clk.minute/10;out[4]='0'+clk.minute%10;out[5]=0;
    }else{
        unsigned t=st.uptime/100,hh=t/3600,mm=t/60%60;
        out[0]='0'+hh/10%10;out[1]='0'+hh%10;out[2]=':';
        out[3]='0'+mm/10;out[4]='0'+mm%10;out[5]=0;
    }
}
static int status_net_rect_x(void){return sw-20-36-4-44;}
static void taskbar(void){
    for(int x=0;x<sw;x++){
        int p=x*MICA_STEPS*256/sw,k=p>>8;
        u32 color=mix(tint[k],tint[k+1],p&255);
        for(int j=0;j<BAR_HEIGHT;j++){
            unsigned seed=(unsigned)(j*sw+x)*0x9e3779b9u;
            int grain=((seed^(seed>>16))*0x85ebca6bu)>>30;
            back[(sh-BAR_HEIGHT+j)*sw+x]=mix(color,0xfafafb,j?226+grain-j/14:247);
        }
    }
    char tb[16];clock_text(tb);
    // ':' advances 4px, the other glyphs 8px: subtract the 4px overcount.
    int tw=text_w(tb,14,8)-4;
    label(sw-20-tw+2,sh-37,tb,INK,0);
    int id=19;
    if(st.netPresent)id=st.netLink?20:18;
    icon(status_net_rect_x()+12,sh-36,id,20);
}
static unsigned net_sig(void){
    return (st.netPresent?1u:0)|(st.netLink?2u:0)|((unsigned)st.netSpeed<<2)|(st.netTimeOk?0x80000000u:0);
}
void app(void){
    call(QUERY,(u32)&st);
    sw=st.screenW?st.screenW:WIDTH;sh=st.screenH?st.screenH:HEIGHT;
    target(back,sw,sh);
    theme=st.theme&1;
    wallpaper();taskbar();
    call(COMMIT,(u32)BACK);
    unsigned sig=~1u,netSig=~1u;
    unsigned lastMin=~0u;
    for(;;){
        call(QUERY,(u32)&st);
        int dirty=0;
        if((int)(st.theme&1)!=theme){theme=st.theme&1;target(back,sw,sh);wallpaper();dirty=1;}
        if(st.screenW && ((int)st.screenW!=sw || (int)st.screenH!=sh)){
            sw=st.screenW;sh=st.screenH;target(back,sw,sh);wallpaper();dirty=1;
        }
        unsigned f=((unsigned)st.wm.focus<<1)|(st.netTimeOk?0x80000000u:0);
        unsigned min=(st.netTimeOk?st.netTime:st.uptime/100)/60;
        if(!clkOk || st.uptime-lastClk>=100){if(!call(CLOCK,(u32)&clk))clkOk=1;lastClk=st.uptime;dirty=1;}
        if(f!=sig || net_sig()!=netSig || min!=lastMin){sig=f;netSig=net_sig();lastMin=min;dirty=1;}
        if(dirty){taskbar();call(COMMIT,(u32)BACK);}
        call(WAIT,0);
    }
}
