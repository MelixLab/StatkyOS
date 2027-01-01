// Prism.stx — the system render process (compositor). It is the only task with
// direct display access: it composites every application window, draws the
// system border (or honours STYLE_BORDERLESS), the dock, flyouts and pointer.
// The desktop shell only paints the wallpaper and taskbar into BACK.
#include "ui.h"
#include "statdesign.h"
#include "recovery.h"
typedef struct { int x,y,w,h,visible; unsigned seen; int max; } Window;
typedef struct { char text[64]; } Notif;
static Window win[PKG_SLOTS];
static int rclick;
static Stats st;
static int askReady;
static int focus,theme,drag,dx,dy,hover,refresh;
static int sw=WIDTH,sh=HEIGHT;
static u32 *const canvas=(void*)CANVAS;
static u32 *const back=(void*)BACK;
static WmState wm;
static unsigned wmSeen;
static u32 saved[24*28];
static int mx,my;
// Damage rectangle for the next frame. damOn=0 means full-screen present.
// Window drags and open/minimise animations only repaint this rectangle.
static int damOn,damX0,damY0,damX1,damY1;
static void dam_clear(void){damOn=0;}
static void dam_add(int x0,int y0,int x1,int y1){
    if(x0<0)x0=0;if(y0<0)y0=0;if(x1>sw)x1=sw;if(y1>sh)y1=sh;
    if(x1<=x0 || y1<=y0)return;
    if(!damOn){damOn=1;damX0=x0;damY0=y0;damX1=x1;damY1=y1;}
    else{if(x0<damX0)damX0=x0;if(y0<damY0)damY0=y0;if(x1>damX1)damX1=x1;if(y1>damY1)damY1=y1;}
}
// Z-order over every slot that has a window: the seven system applications,
// the package manager (slot 11) and the installed packages (slots 12..13).
#define ORDER_N (TASK_SLOTS-4)
static int order[ORDER_N];
static AppList apps;
static unsigned shown[TASK_SLOTS];
static const char *titles[]={"桌面","活动监视器","便笺","文件管理器","切换壁纸","设置","工具","文件查看器","桌面","测试","终端","包管理中心"};
static int dock[TASK_SLOTS]={3,1,2,5,6,10,11,4,BROWSER_SLOT};
static int lift[TASK_SLOTS],dockCount=9;
enum { ANIM_NONE=0, ANIM_OPEN, ANIM_MIN, ANIM_CLOSE, ANIM_MAX, ANIM_RESTORE };
static const unsigned animDur[]={0,22,20,16,16,16};
static unsigned animKind[PKG_SLOTS],anim[PKG_SLOTS];
static int animX[PKG_SLOTS],animY[PKG_SLOTS],animW[PKG_SLOTS],animH[PKG_SLOTS];
static u32 frame[TW*(X11_MAX_H+46)];
// Which window currently owns the shared frame buffer and its content hash.
static int frameOwner=-1;
static unsigned frameSig[PKG_SLOTS];
static Notif notifs[4];
static int notifCount;
static char toastText[64];
static unsigned toastAt,toastUntil;
static int toast_on(void){return toastText[0] && (int)(st.uptime-toastAt)<220;}
static int swActive,swTarget;
static unsigned swAt;
static unsigned topmenuAt,lockAt;
static int lockWas,desktopShown;static unsigned desktopMask;
static unsigned lastTitleClick;static int lastTitleWin;
static int ease_out(int,int);
static void scaled_window(int,int,int,int,int,int,int);
static void draw_window_shadow(int,int,int,int,int,Window*,int);
static int panel,powerMenu,locked,viewer,viewerSlot,askFor,startOpen,startHov=-1,startClose,startPw;
static MessageEvent message;
static int msgOpen,dialogX,dialogY,dialogDrag,grabX,grabY;
static unsigned startAt;
static char startQuery[20];
static int shotNewest=-1,shotCount,shotW[2],shotH[2];
static Clock clk;
static unsigned lastClk;
static int clkOk;
static const unsigned modes[4][2]={{1024,768},{1152,720},{1280,720},{1280,800}};
static const char *wdname[]={"日","一","二","三","四","五","六"};
static int app_icon(int i){if(i==7)return 5;if(i==6)return 9;if(i==5)return 8;if(i==11)return 8;if(i>=APP_FIRST)return apps.slot[i].window.icon;if(i>=PKG_SLOT0)return 5;return i;}
static ArtQuery windowArt[(TASK_SLOTS-APP_FIRST)];
static unsigned windowGeneration[(TASK_SLOTS-APP_FIRST)];
static void draw_app(int x,int y,int slot,int size){
    unsigned id=app_icon(slot);
    if(slot>=APP_FIRST && slot<APP_FIRST+(TASK_SLOTS-APP_FIRST) && (id&ART_DYNAMIC)){
        unsigned k=slot-APP_FIRST;
        ArtQuery *r=windowArt+k;
        if(windowGeneration[k]!=id || r->instance!=apps.slot[slot].instance){
            r->inode=slot;r->instance=apps.slot[slot].instance;r->art.magic=0;
            if(!call(APP_ART,(u32)r))windowGeneration[k]=id;
        }
        if(draw_art(x,y,size,&r->art))return;
        id=5;
    }
    icon(x,y,id,size);
}
static char pkgTitle[PKG_MAX][30];
static const char *title_of(int i){
    if(i>=APP_FIRST)return apps.slot[i].window.title[0]?apps.slot[i].window.title:apps.slot[i].name;
    if(i>=PKG_SLOT0){
        int k=i-PKG_SLOT0;
        return pkgTitle[k][0]?pkgTitle[k]:"程序";
    }
    return titles[i];
}
static int pkg_slot(int i){return i>=PKG_SLOT0 && i<PKG_SLOT0+PKG_MAX;}
static void post_event(int i,unsigned event){
    PostedEvent e={i,st.proc[i].instance,event};
    call(POST_EVENT,(u32)&e);
}
static void open_window(int);
// Copy non-overlapping scanlines in batches without requiring SSE state.
static void copy_pixels(u32 *dst,const u32 *src,unsigned n){
    while(n>=8){
        asm volatile(
          "movl 0(%1),%%eax; movl 4(%1),%%edx; movl %%eax,0(%0); movl %%edx,4(%0);"
          "movl 8(%1),%%eax; movl 12(%1),%%edx; movl %%eax,8(%0); movl %%edx,12(%0);"
          "movl 16(%1),%%eax; movl 20(%1),%%edx; movl %%eax,16(%0); movl %%edx,20(%0);"
          "movl 24(%1),%%eax; movl 28(%1),%%edx; movl %%eax,24(%0); movl %%edx,28(%0);"
          ::"r"(dst),"r"(src):"eax","edx","memory");
        dst+=8;src+=8;n-=8;
    }
    asm volatile("rep movsl":"+D"(dst),"+S"(src),"+c"(n)::"memory");
}
// Canvas blits honour the dirty-rectangle clip; other targets copy as-is.
static void blit(u32 *to,const u32 *from,unsigned n){
    if(!clipOn || to<clipBase || to>=clipBase+(unsigned)(clipW*clipH)){
        copy_pixels(to,from,n);return;
    }
    while(n){
        int off=(int)(to-clipBase),x=off%clipW,y=off/clipW;
        unsigned row=(unsigned)(clipW-x);if(row>n)row=n;
        if(y>=clipY0 && y<clipY1){
            int a=x<clipX0?clipX0-x:0,b=(int)(x+row)>clipX1?clipX1-x:(int)row;
            if(b>a){
                u32 *p=to+a;const u32 *q=from+a;unsigned c=(unsigned)(b-a);
                copy_pixels(p,q,c);
            }
        }
        to+=row;from+=row;n-=row;
    }
}
static void show(int x,int y,int w,int h){
    if(damOn && x==0 && y==0 && w==sw && h==sh){
        x=damX0;y=damY0;w=damX1-damX0;h=damY1-damY0;damOn=0;
    }
    Rect r={x,y,clamp(w,0,sw-x),clamp(h,0,sh-y)};
    if(r.w>0 && r.h>0)call(PRESENT,(u32)&r);
}
static void show_cursor(int x,int y){
    Rect r={x,y,clamp(sw-x,0,24),clamp(sh-y,0,28)};
    if(r.w && r.h)call(PRESENT_CURSOR,(u32)&r);
}
static int text_w(const char *s,int zh,int asc){
    int w=0;
    for(;*s;s++){u8 c=(u8)*s;if((c&0xc0)==0x80)continue;w+=c>=0x80?zh:asc;}
    return w;
}
static int sapp(char *d,int n,const char *s){while(*s)d[n++]=*s++;d[n]=0;return n;}
static int appnum(char *d,int n,unsigned v){
    char b[12];int k=11;b[k]=0;
    do{b[--k]='0'+v%10;v/=10;}while(v);
    return sapp(d,n,b+k);
}
static void push_notif(const char *s){
    if(notifCount<4)notifCount++;
    for(int i=notifCount-1;i>0;i--)notifs[i]=notifs[i-1];
    sapp(notifs[0].text,0,s);
    sapp(toastText,0,s);
    toastAt=st.uptime;toastUntil=st.uptime+220;
}
static void clock_text(char *out,int seconds){
    // Prefer the internet clock (NTP) when synced; fall back to the RTC.
    if(st.netTimeOk){
        unsigned t=st.netTime;             // local Unix time
        unsigned hh=t/3600%24,mm=t/60%60,ss=t%60;
        out[0]='0'+hh/10;out[1]='0'+hh%10;out[2]=':';
        out[3]='0'+mm/10;out[4]='0'+mm%10;
        if(seconds){out[5]=':';out[6]='0'+ss/10;out[7]='0'+ss%10;out[8]=0;}
        else out[5]=0;
        return;
    }
    if(clkOk){
        out[0]='0'+clk.hour/10;out[1]='0'+clk.hour%10;out[2]=':';
        out[3]='0'+clk.minute/10;out[4]='0'+clk.minute%10;
        if(seconds){out[5]=':';out[6]='0'+clk.second/10;out[7]='0'+clk.second%10;out[8]=0;}
        else out[5]=0;
    }else{
        unsigned t=st.uptime/100;
        unsigned hh=t/3600,mm=t/60%60,ss=t%60;
        out[0]='0'+hh/10%10;out[1]='0'+hh%10;out[2]=':';
        out[3]='0'+mm/10;out[4]='0'+mm%10;
        if(seconds){out[5]=':';out[6]='0'+ss/10;out[7]='0'+ss%10;out[8]=0;}
        else out[5]=0;
    }
}
static int weekday_of(unsigned y,unsigned m,unsigned d){
    static const int t[]={0,3,2,5,0,3,5,1,4,6,2,4};
    if(m<3)y--;
    return (int)((y+y/4-y/100+y/400+t[m-1]+d)%7);
}
static void date_text(char *out){
    unsigned y=clkOk?clk.year:2026,m=clkOk?clk.month:1,d=clkOk?clk.day:1;
    int n=0;
    n=appnum(out,n,y);n=sapp(out,n," 年");
    n=appnum(out,n,m);n=sapp(out,n," 月");
    n=appnum(out,n,d);n=sapp(out,n," 日 星期");
    sapp(out,n,wdname[weekday_of(y,m,d)]);
}
// Floating dock layout: a separate system island (start button) beside a long
// frosted app island, both detached from the screen edges like macOS.
#define DOCK_GAP 14
#define DOCK_PAD 10
#define DOCK_RADIUS 24
#define STATUS_RADIUS 24
static int dock_top_y(void){return sh-DOCK_BOTTOM-DOCK_H;}
static int dock_step(void){
    int avail=sw-68-DOCK_GAP-20-24;
    int step=(dockCount>0?avail/dockCount:48);
    return clamp(step,32,48);
}
static int dock_sys_w(void){return 68;}
static int dock_app_w(void){return dockCount*dock_step()+DOCK_PAD*2;}
static int dock_sys_x(void){
    int total=dock_sys_w()+DOCK_GAP+dock_app_w();
    int x=(sw-total)/2;if(x<8)x=8;
    return x;
}
static int dock_app_x(void){return dock_sys_x()+dock_sys_w()+DOCK_GAP;}
static void dock_metrics(int *bx,int *by,int *bw){
    *bw=dock_app_w();*bx=dock_app_x();*by=dock_top_y();
}
static int dock_icon_x(int i){return dock_app_x()+DOCK_PAD+i*dock_step();}
static int dock_start_x(void){return dock_sys_x()+(dock_sys_w()-48)/2;}
static void dock_center(int id,int *cx,int *cy){
    for(int i=0;i<dockCount;i++)if(dock[i]==id){*cx=dock_icon_x(i)+24;*cy=dock_top_y()+DOCK_H/2;return;}
    *cx=sw/2;*cy=dock_top_y()+DOCK_H/2;
}
static int work_bottom(void){return sh-DOCK_BOTTOM-DOCK_H-10;}
// Bottom-right status capsule: network, volume, a two-line time/year block and
// an integrated show-desktop button at its right edge. It shares the dock
// height and baseline with the launch islands.
static int statusHot,netHot,volHot,sliverHot;
static int volume=65,muted,volmenu,netmenu,voldrag;
static unsigned netmenuAt,volmenuAt;
static int volume_glyph_x(void);
static int status_x(void){return sw-18-STATUS_W;}
static int status_y(void){return dock_top_y();}
static int desktop_btn_x(void){return status_x()+STATUS_W-30;}
static int desktop_hit_x(void){return status_x()+STATUS_W-38;}
static void status_net_rect(int *x,int *w){
    *w=38;
    *x=status_x()+6;
}
static int status_net_rect_x(void){int x,w;status_net_rect(&x,&w);return x;}
static void status_vol_rect(int *x,int *w){
    *w=38;
    *x=status_x()+44;
}
static int status_vol_rect_x(void){int x,w;status_vol_rect(&x,&w);return x;}
// Small vector speaker glyph (kept in code so the shared icon atlas does not
// grow; Prism's module region is tight).
static void volume_glyph(int x,int y,int mute,u32 col){
    box(x+2,y+7,4,6,1,col);
    for(int j=2;j<18;j++){
        int l=6;
        if(j<7)l=6+(7-j)*6/5;
        else if(j>13)l=6+(j-13)*6/5;
        if(l<12)box(x+l,y+j,12-l,1,0,col);
    }
    if(mute){
        for(int k=0;k<2;k++){
            line(x+14,y+6+k,x+19,y+11+k,col);
            line(x+19,y+6+k,x+14,y+11+k,col);
        }
    }else{
        for(int k=0;k<2;k++){
            int rad=4+k*3;
            for(int j=-rad;j<=rad;j++){
                int dx=isqrt(rad*rad-j*j);
                box(x+12+dx,y+10+j,1,1,0,col);
            }
        }
    }
}
static int volume_glyph_x(void){
    int vx,vw;status_vol_rect(&vx,&vw);
    return vx+9;
}
static void volmenu_metrics(int *x,int *y,int *w,int *h){
    *w=252;*h=132;
    int vx,vw;status_vol_rect(&vx,&vw);
    *x=clamp(vx+vw/2-*w/2,6,sw-*w-6);
    *y=status_y()-*h-10;
}
static void volmenu_slider(int *x,int *w){
    int wx,wy,ww,wh;volmenu_metrics(&wx,&wy,&ww,&wh);
    *x=wx+56;*w=ww-56-24;
}
static void apply_volume_at(int mouseX){
    int tx,tw;volmenu_slider(&tx,&tw);
    int nv=clamp(mouseX-tx,0,tw)*100/(tw>0?tw:1);
    if(nv!=volume || muted){volume=nv;muted=0;refresh=1;}
}
static void year_text(char *out){
    unsigned y=clkOk?clk.year:2026;
    appnum(out,0,y);
}
static int status_year_right(void){return status_x()+STATUS_W-44;}
// Taskbar right-click menu (control centre / power). Opened by right-clicking
// the taskbar or the dock; items are laid out vertically at the cursor.
static int topmenu,menuX,menuY;
static const char *menuItems[]={"控制中心","电源"};
#define MENU_N 2
#define MENU_W 148
#define MENU_ITEM_H 36
static void menu_metrics(int *x,int *y,int *w,int *h){
    int mh=MENU_N*MENU_ITEM_H+12;
    *w=MENU_W;*h=mh;
    *x=clamp(menuX,6,sw-MENU_W-6);
    *y=clamp(menuY,6,sh-mh-6);
}
// Network flyout opened by clicking the network icon in the tray.
static void netmenu_metrics(int *x,int *y,int *w,int *h){
    *w=268;*h=172;
    int nx,nw;status_net_rect(&nx,&nw);
    *x=clamp(nx+24-*w/2,6,sw-*w-6);
    *y=status_y()-*h-10;
}
static void render_netmenu(void){
    int x,y,w,h;netmenu_metrics(&x,&y,&w,&h);
    unsigned dt=st.uptime-netmenuAt;if(dt>12)dt=12;
    int e=ease_out(dt,12),alpha=e,off=(256-e)*12/256;
    if(alpha<=0)return;
    target(frame,w,h);
    box(0,0,w,h,0,WHITE);
    label(18,16,"网络",INK,1);
    box(18,46,w-36,1,0,LINE);
    const char *nm=st.netName[0]?st.netName:"未检测到网卡";
    label(18,58,nm,INK,0);
    if(!st.netPresent){
        label(18,86,"无网络设备",DIM,0);
    }else if(st.netLink){
        box(18,88,7,7,3,GREEN);
        char sp[40];int n=sapp(sp,0,"已连接 ");
        n=appnum(sp,n,st.netSpeed?st.netSpeed:0);sapp(sp,n," Mbps");
        label(32,84,sp,INK,0);
        label(18,114,"IPv4  10.0.2.15",DIM,0);
        label(18,140,st.netTimeOk?"互联网时间已同步":"未同步互联网时间",st.netTimeOk?GREEN:DIM,0);
    }else{
        box(18,88,7,7,3,0xc32943);
        label(32,84,"未连接",0xc32943,0);
        label(18,114,"请检查网线或交换机",DIM,0);
    }
    target(canvas,sw,sh);
    scaled_window(x,y+off,w,h,alpha,w,h);
    frameOwner=-1;
}
// Volume flyout: speaker mute button + live slider. The OS still has no audio
// driver on the QEMU target, so the device line is explicit about that while
// the tray control and state are fully wired for when audio arrives.
static void render_volmenu(void){
    int x,y,w,h;volmenu_metrics(&x,&y,&w,&h);
    unsigned dt=st.uptime-volmenuAt;if(dt>12)dt=12;
    int e=ease_out(dt,12),alpha=e,off=(256-e)*12/256;
    if(alpha<=0)return;
    target(frame,w,h);
    box(0,0,w,h,0,WHITE);
    label(18,12,"声音",INK,1);
    char pc[16];
    if(muted)sapp(pc,0,"静音");
    else{int n=appnum(pc,0,volume);sapp(pc,n,"%");}
    label(w-18-label_w(pc,0),15,pc,muted?0xc32943:DIM,0);
    label(18,40,"未检测到音频设备",DIM,0);
    box(18,64,w-36,1,0,LINE);
    volume_glyph(20,80,muted,muted?0x8a94a6:BLUE);
    int tx,tw;volmenu_slider(&tx,&tw);
    int ltx=tx-x,ly=88;
    box(ltx,ly,tw,4,2,0xe3e9f2);
    int fill=muted?0:volume*tw/100;
    if(fill>0)box(ltx,ly,fill,4,2,muted?0x9aa6b8:BLUE);
    int kx=ltx+fill;if(kx<ltx+2)kx=ltx+2;if(kx>ltx+tw-2)kx=ltx+tw-2;
    box(kx-7,ly-5,14,14,7,muted?0x9aa6b8:BLUE);
    box(kx-5,ly-3,10,10,5,WHITE);
    label(18,h-24,"点击或拖动滑块调节音量",DIM,0);
    target(canvas,sw,sh);
    scaled_window(x,y+off,w,h,alpha,w,h);
    frameOwner=-1;
}
static void render_status(void){
    // Hover affordances are composited after the glass capsule below.
    char tb[16],yr[8];clock_text(tb,0);year_text(yr);
    int tw=label_w(tb,1),yw=label_w(yr,0);
    int cw=tw>yw?tw:yw;
    int rx=status_year_right();
    int tx=rx-tw;
    int nx,nw;status_net_rect(&nx,&nw);
    int vx,vw;status_vol_rect(&vx,&vw);
    int sy=status_y();
    int h=statusHot=hit(mx,my,rx-cw-4,sy+4,cw+12,STATUS_H-8);
    if(h)box(tx,sy+STATUS_H-8,tw,2,1,BLUE);
    int nh=netHot=hit(mx,my,nx,sy+4,nw,STATUS_H-8);
    if(nh)box(nx+9,sy+STATUS_H-8,20,2,1,BLUE);
    int vh=volHot=hit(mx,my,vx,sy+4,vw,STATUS_H-8);
    if(vh)box(vx+9,sy+STATUS_H-8,20,2,1,BLUE);
    sliverHot=hit(mx,my,desktop_hit_x(),sy+4,34,STATUS_H-8);
    if(sliverHot)box(desktop_btn_x()+3,sy+STATUS_H-8,18,2,1,BLUE);
}
// Floating frosted status capsule, composed above windows like the dock.
static void render_status_panel(void){
    int sx=status_x(),sy=status_y();
    sk_glass_panel(sx,sy,STATUS_W,STATUS_H,STATUS_RADIUS,154,0xc7d6ea);
    int id=19;
    if(st.netPresent)id=st.netLink?20:18;
    int ix=status_net_rect_x();icon(ix+9,sy+(STATUS_H-20)/2,id,20);
    volume_glyph(volume_glyph_x(),sy+(STATUS_H-20)/2,muted,volmenu||volHot?BLUE:0x24344d);
    char tb[16],yr[8];clock_text(tb,0);year_text(yr);
    int rx=status_year_right();
    int tw=label_w(tb,1);
    label(rx-tw,sy+7,tb,INK,1);
    int yw=label_w(yr,0);
    label(rx-yw,sy+30,yr,DIM,0);
    // Integrated show-desktop button: hairline separator + small vertical bar.
    box(sx+STATUS_W-36,sy+14,1,STATUS_H-28,0,0xb9c9dc);
    int bx=desktop_btn_x();
    if(sliverHot)box(bx+2,sy+12,20,32,8,0xe4eefb);
    box(bx+11,sy+21,2,14,1,sliverHot?BLUE:0x24344d);
    render_status();
}
static int cursorOn;
static void cursor(int draw){
    if((draw && cursorOn) || (!draw && !cursorOn))return;
    cursorOn=draw?1:0;
    for(int j=0;j<28 && my+j<sh;j++)for(int i=0;i<24 && mx+i<sw;i++){
        u32 *p=canvas+(my+j)*sw+mx+i;
        if(!draw){*p=saved[j*24+i];continue;}
        saved[j*24+i]=*p;
        int edge=0,fill=0;
        for(int a=0;a<3;a++)for(int b=0;b<3;b++){
            int x=i*3+a-3,y=j*3+b-3;
            int shaft=ab(3*x-y-4);
            int outside=(x>=0 && y>=0 && x*10<=y*9 && y<=52 && (y<=52-x || y<=39)) ||
                (y>=30 && y<=63 && shaft<=21);
            int inside=(x>=4 && y>=8 && x*10<=y*9-52 && y<=46 && (y<=43-x || y<=35)) ||
                (y>=28 && y<=59 && shaft<=11);
            edge+=outside;fill+=inside;
        }
        if(edge)*p=mix(*p,WHITE,edge*28);
        if(fill)*p=mix(*p,0x111a2a,fill*28);
    }
}
static int ease_out(int t,int d){
    t=clamp(t,0,d);int v=256-t*256/d;
    return 256-v*v*v/65536;
}
static int ease_io(int t,int d){
    t=clamp(t,0,d);int u=t*256/d;
    return u*u*(768-2*u)/65536;
}
static const u32 ui_border_ink=UI_BORDER;
static void scaled_window(int x,int y,int dw,int dh,int alpha,int swin,int hwin){
    if(dw<4 || dh<4 || alpha<=0)return;
    int r=UI_RADIUS*dh/hwin;if(r<3)r=3;if(r>16)r=16;
    // Animated windows and flyouts share the same soft shadow as stationary
    // windows; strength tracks their fade alpha so popovers grow in naturally.
    draw_window_shadow(x,y,dw,dh,r,0,alpha);
    int vx0=x,vy0=y,vx1=x+dw,vy1=y+dh;
    if(clipOn && canvas==clipBase){
        if(vx0<clipX0)vx0=clipX0;if(vy0<clipY0)vy0=clipY0;
        if(vx1>clipX1)vx1=clipX1;if(vy1>clipY1)vy1=clipY1;
    }
    if(vx0<0)vx0=0;if(vy0<0)vy0=0;if(vx1>sw)vx1=sw;if(vy1>sh)vy1=sh;
    if(vx0>=vx1 || vy0>=vy1)return;
    int i0=vx0-x,i1=vx1-x;
    static int column[2048];
    for(int i=i0;i<i1;i++)column[i]=i*swin/dw;
    for(int j=vy0-y;j<vy1-y;j++){
        int yy=y+j;
        int dyMin=j<dh/2?j:dh-1-j;
        int sy=j*hwin/dh;
        const u32 *row=frame+sy*swin;
        // Opaque middle rows with no horizontal edge in the clip: copy directly.
        if(dyMin>=r && alpha>=256 && i0>0 && i1<dw && dw==swin){
            u32 *dst=canvas+yy*sw+x;
            copy_pixels(dst+i0,row+i0,(unsigned)(i1-i0));
            continue;
        }
        if(dyMin>=r && alpha>=256 && i0>0 && i1<dw){
            u32 *dst=canvas+yy*sw+x;
            for(int i=i0;i<i1;i++)dst[i]=row[column[i]];
            continue;
        }
        if(dyMin>=r){
            u32 *dst=canvas+yy*sw+vx0;
            for(int i=i0;i<i1;i++,dst++){
                u32 c=row[column[i]];
                if((i==0 || i==dw-1))c=mix(c,ui_border_ink,190);
                *dst=mix(*dst,c,alpha);
            }
            continue;
        }
        for(int i=i0;i<i1;i++){
            int xx=x+i;
            int mask=256;
            if(dyMin<r){
                if(i<r)mask=coverage(i,dyMin,r);
                else if(i>=dw-r)mask=coverage(dw-1-i,dyMin,r);
            }
            if(!mask)continue;
            u32 c=row[column[i]];
            if(j==0 || j==dh-1 || i==0 || i==dw-1)c=mix(c,ui_border_ink,190);
            int a=alpha*mask/256;
            if(a>=256)dot(xx,yy,c);
            else blend(xx,yy,c,a);
        }
    }
}
// Client surfaces and POST events stay in logical pixels. The compositor
// owns the screen-space rectangle, including the 46px title bar.
static int windowScale=1024;
static int scale_for(int w,int h){
    // Applications render at their native logical size (one screen pixel per
    // logical pixel). The compositor never magnifies a surface, so window
    // text stays crisp at every resolution; a bigger desktop simply shows
    // the same sharp windows with more wallpaper around them.
    (void)w;(void)h;
    return 1024;
}
static int scaled(int n){return (n*windowScale+512)/1024;}
static int win_x(Window *p){return p->max?0:p->x;}
static int win_y(Window *p){return p->max?0:p->y;}
static int win_w(Window *p){return p->max?sw:scaled(p->w);}
// The Terminal (slot 10) and the WebDeck browser have no system title bar:
// their own tab strip is the top row of the window and holds the controls.
static int browser_win(Window *p){
    int i=(int)(p-win);
    return i>=APP_FIRST && i<TASK_SLOTS && (i==BROWSER_SLOT || apps.slot[i].window.icon==21);
}
static int chrome_h(Window *p){return ((p-win)==10 || browser_win(p))?0:46;}
static int win_h(Window *p){return p->max?work_bottom():scaled(p->h+chrome_h(p));}
static void toggle_max(int i){
    Window *p=win+i;
    if(!p->visible || animKind[i])return;
    animX[i]=win_x(p);animY[i]=win_y(p);animW[i]=win_w(p);animH[i]=win_h(p);
    int was=p->max;
    p->max=!p->max;
    animKind[i]=was?ANIM_RESTORE:ANIM_MAX;anim[i]=st.uptime;
    frameOwner=-1;drag=0;refresh=1;
}
static int title_control(Window *p,int x,int y){
    int w=win_w(p),h=win_h(p);
    x-=win_x(p);y-=win_y(p);
    if(!hit(x,y,0,0,w,h))return 0;
    int ch=chrome_h(p);if(!ch)return 0;
    x=x*p->w/w;y=y*(p->h+ch)/h;
    if(y>=ch || x<p->w-92)return 0;
    return x>=p->w-50?2:1;
}
// Centre-aligned bilinear sampling; keep the original blit at 100%.
static u32 scanline[2048];
static int sampleX[2048];
static int sample_at(int i,int src,int dst){
    int pos=clamp((2*i+1)*src*128/dst-128,0,(src-1)*256);
    // Narrow interpolation at fractional scales to preserve thin type.
    int t=pos&255;
    return (pos&~255)+clamp((t-128)*3/2+128,0,255);
}
static const u32 *window_row(int y,int w,int h,int srcW,int srcH){
    if(w==srcW && h==srcH)return frame+y*w;
    int fy=sample_at(y,srcH,h),sy=fy>>8;
    const u32 *a=frame+sy*srcW,*b=sy+1<srcH?a+srcW:a;
    for(int x=0;x<w;x++){
        int fx=sampleX[x],i=fx>>8,j=i+1<srcW?i+1:i;
        u32 c=a[i];
        if(c==a[j] && c==b[i] && c==b[j])scanline[x]=c;
        else scanline[x]=mix(mix(c,a[j],fx&255),mix(b[i],b[j],fx&255),fy&255);
    }
    return scanline;
}
// Sample the clean desktop, excluding the taskbar and all other windows.
// The four blurred corners keep the material continuous across the title
// and navigation areas, even when the compositor scales the client.
static u32 mica_sample(int x,int y){
    unsigned r=0,g=0,b=0;
    for(int j=-3;j<=3;j++)for(int i=-3;i<=3;i++){
        int sx=clamp(x+i*sw/24,0,sw-1);
        int sy=clamp(y+j*sh/16,0,sh-53);
        u32 c=back[sy*sw+sx];
        r+=c>>16&255;g+=c>>8&255;b+=c&255;
    }
    return ((r/49)<<16)|((g/49)<<8)|b/49;
}
static void mica_frame(Window *p,int id,int active,u32 fused){
    int w=p->w,h=p->h+chrome_h(p);
    int x0=win_x(p),x1=x0+win_w(p)-1,y0=win_y(p),y1=y0+win_h(p)-1;
    u32 tl=mica_sample(x0,y0),tr=mica_sample(x1,y0);
    u32 bl=mica_sample(x0,y1),br=mica_sample(x1,y1);
    u32 key=id==5?fused:0xeef3fa;
    int rows=id==1||id==5?h:id==3?98:46;
    int step=65536/w;
    for(int y=0;y<rows;y++){
        int t=y*256/h;
        u32 left=mix(mix(tl,bl,t),0xf8f8f9,active?226:240);
        u32 right=mix(mix(tr,br,t),0xf8f8f9,active?226:240);
        u32 *dst=frame+y*w;
        int n=y>=46 && id==1?229:w;
        for(int x=0;x<n;x++){
            u32 c=mix(left,right,(x*step)>>8);
            if(y<46 || dst[x]==key){dst[x]=c;continue;}
            u32 ink=dst[x];
            if(id==1 && (ink==0xdfe7f0 || ink==0xe3e8ef)){
                dst[x]=mix(c,0x778290,26);continue;
            }
            // Rebase antialiased glyph edges on the new backdrop. Preserve
            // opaque white controls, saturated icon colours and chart data.
            if(ink>=0xf7f7f7 || (id==1 && x>=213))continue;
            int r=ink>>16&255,g=ink>>8&255,b=ink&255;
            if(ab(r-g)>21 || ab(g-b)>21 || r<76)continue;
            int weight=clamp((r-76)*256/164,0,256);
            int dr=(int)(c>>16)-(int)(key>>16);
            int dg=(int)(c>>8&255)-(int)(key>>8&255);
            int db=(int)(c&255)-(int)(key&255);
            dst[x]=((r+(dr*weight>>8))<<16)|((g+(dg*weight>>8))<<8)|(b+(db*weight>>8));
        }
    }
}
// Soft ambient shadow: one cached falloff profile shared by every edge and a
// real rounded-box distance for the corners. Only the ring outside the window
// is touched, and the loop is clipped to the damaged rectangle, so moving a
// window does not shade the whole screen.
enum { SHADOW_R=28, SHADOW_Y=6 };
static u8 shadow_fall[SHADOW_R+1];
static void init_shadow(void){
    for(int d=0;d<=SHADOW_R;d++){
        int t=SHADOW_R-d;
        int a=t*t*46/(SHADOW_R*SHADOW_R);
        shadow_fall[d]=(u8)a;
    }
}
static void draw_window_shadow(int x,int y,int w,int h,int r,Window *cover,int strength){
    int x0=x-SHADOW_R,x1=x+w+SHADOW_R,y0=y-SHADOW_R,y1=y+h+SHADOW_R;
    if(clipOn && canvas==clipBase){
        if(x0<clipX0)x0=clipX0;if(y0<clipY0)y0=clipY0;
        if(x1>clipX1)x1=clipX1;if(y1>clipY1)y1=clipY1;
    }
    if(x0<0)x0=0;if(y0<0)y0=0;if(x1>sw)x1=sw;if(y1>sh)y1=sh;
    if(x0>=x1 || y0>=y1 || strength<=0)return;
    int cx0=x+r,cx1=x+w-r-1,cy0=y+r,cy1=y+h-r-1;
    for(int py=y0;py<y1;py++){
        for(int px=x0;px<x1;px++){
            if(cover && px>=win_x(cover)+8 && px<win_x(cover)+win_w(cover)-8 &&
               py>=win_y(cover)+8 && py<win_y(cover)+win_h(cover)-8)continue;
            int d;
            if(px>=x && px<x+w && py>=y && py<y+h){
                // Only the four rounded corner cut-outs (and 1px border AA)
                // are exposed inside the window bounds. Shade them using the
                // unshifted silhouette so no bright square notches or bottom
                // strips appear where the window meets its shadow.
                int dx=0,dy=0;
                if(px<x+r)dx=px-(x+r);
                else if(px>=x+w-r)dx=px-(x+w-r-1);
                if(py<y+r)dy=py-(y+r);
                else if(py>=y+h-r)dy=py-(y+h-r-1);
                if(!dx || !dy)continue;
                int dist=isqrt(dx*dx+dy*dy);
                if(dist<=r)continue;
                d=dist-r;
            }else if(px<x && py>=cy0 && py<cy1+1)d=x-px;
            else if(px>=x+w && py>=cy0 && py<cy1+1)d=px-(x+w-1);
            else if(py<y && px>=cx0 && px<cx1+1)d=y-py;
            else if(py>=y+h && px>=cx0 && px<cx1+1)d=py-(y+h-1);
            else{
                int qx=px<x+r?x+r:x+w-r-1;
                int qy=py<y+r?y+r:y+h-r-1;
                int dx=px-qx,dy=py-qy;
                d=isqrt(dx*dx+dy*dy)-r;
            }
            if(d<0 || d>SHADOW_R)continue;
            int a=shadow_fall[d]*strength/256;
            if(a)blend(px,py,0x0f173b,a);
        }
    }
}
// Crisp 1px hairline border around the complete window silhouette, including
// rounded corners (outer coverage minus 1px-inset inner coverage). This is the
// system frame Windows/macOS applications get from their compositor, not from
// each app's improvised toolbar.
static void draw_window_border(int x,int y,int w,int h,int r,int active){
    u32 c=active?UI_BORDER_ACTIVE:UI_BORDER;
    int a=active?220:180;
    int xa=x+r,xb=x+w-r-1;
    if(xb>=xa)for(int px=xa;px<=xb;px++){blend(px,y,c,a);blend(px,y+h-1,c,a);}
    int ya=y+r,yb=y+h-r-1;
    if(yb>=ya)for(int py=ya;py<=yb;py++){blend(x,py,c,a);blend(x+w-1,py,c,a);}
    for(int cy=0;cy<r;cy++)for(int cx=0;cx<r;cx++){
        int outer=coverage(cx,cy,r);
        int inner=(cx>=1 && cy>=1)?coverage(cx-1,cy-1,r-1):0;
        int ring=outer-inner;
        if(ring<=0)continue;
        int aa=a*ring/256;
        blend(x+cx,y+cy,c,aa);
        blend(x+w-1-cx,y+cy,c,aa);
        blend(x+cx,y+h-1-cy,c,aa);
        blend(x+w-1-cx,y+h-1-cy,c,aa);
    }
}
static void draw_window(int i,Window *cover){
    Window *p=win+i;
    unsigned kind=animKind[i];
    if(!p->visible && !kind)return;
    // Dirty-rectangle clip: a window that does not intersect the damaged
    // rectangle is skipped entirely (no surface copy, no mica, no shadow).
    if(clipOn && canvas==clipBase && !kind){
        int x0=win_x(p)-SHADOW_R-2,y0=win_y(p)-SHADOW_R-2;
        int x1=win_x(p)+win_w(p)+SHADOW_R+2,y1=win_y(p)+win_h(p)+SHADOW_R+SHADOW_Y+2;
        if(x1<clipX0 || x0>=clipX1 || y1<clipY0 || y0>=clipY1)return;
    }
    int w=p->w,h=p->h+chrome_h(p);
    int light=(i==focus) || kind!=ANIM_NONE;
    unsigned fused=(st.styleFlags[i]&STYLE_FUSED)?(st.styleColor[i]&0xffffff):0;
    int control=title_control(p,mx,my);
    // The window frame (title bar + client surface copy) is rebuilt only when
    // its appearance or content actually changed. Dragging a window reuses
    // the cached frame instead of copying the whole surface every move.
    unsigned fsig=(unsigned)light | ((unsigned)control<<1) | ((unsigned)(st.styleFlags[i]&7)<<3) | (fused<<8);
    fsig=fsig*31u+st.proc[i].updates;
    if(frameOwner!=i || frameSig[i]!=fsig){
        frameOwner=i;frameSig[i]=fsig;
        target(frame,w,h);
        const u32 *src=i==5?(const void*)SETBUF:i==6?(const void*)TOOLSBUF:i==7?(const void*)VIEWBUF:i==10?(const void*)TERMBUF:
            i==11?(const void*)PACKBUF:i>=APP_FIRST?(const void*)APPBUF(i):i==PKG_SLOT0?(const void*)PKGBUF0:pkg_slot(i)?(const void*)PKGBUF1:(const void*)(TM+(i-1)*SIZE);
        if(i==10 || browser_win(p)){
            // Terminal / WebDeck browser draw their own tab strip and window
            // controls in the top row: the whole surface is the window.
            blit(frame,src,p->w*p->h);
        }else{
        blit(frame+46*w,src,p->w*p->h);
        if(fused && i!=5)box(0,0,w,46,0,fused);
        else mica_frame(p,i,light,fused);
        u32 ink=INK;
        draw_app(16,11,i,24);
        label(49,11,title_of(i),ink,1);
        box(w-77,23,12,1,0,ink);
        for(int j=-5;j<=5;j++){
            dot(w-29+j,23+j,ink);dot(w-29+j,23-j,ink);
        }
        // Keep each application's original title-bar grammar: only fused
        // surfaces and the file viewer ask for a hairline under the title.
        if((fused && i!=5) || i==7)box(0,45,w,1,0,LINE);
        }
    }
    // A cached frame lives on `pixels == frame`; restore the canvas target.
    target(canvas,sw,sh);
    int srcW=w,srcH=h;
    w=win_w(p);h=win_h(p);
    if(kind==ANIM_MAX || kind==ANIM_RESTORE){
        unsigned dur=animDur[kind];unsigned tt=st.uptime-anim[i];if(tt>dur)tt=dur;
        int e=ease_out(tt,dur);
        int tx=win_x(p),ty=win_y(p),tw=win_w(p),th=win_h(p);
        int x=animX[i]+(tx-animX[i])*e/256,y=animY[i]+(ty-animY[i])*e/256;
        int dw=animW[i]+(tw-animW[i])*e/256,dh=animH[i]+(th-animH[i])*e/256;
        scaled_window(x,y,dw,dh,256,srcW,srcH);
        return;
    }
    if(!kind){
        int x=win_x(p),y=win_y(p),r=UI_RADIUS;
        if(w!=srcW || h!=srcH)
            for(int a=0;a<w;a++)sampleX[a]=sample_at(a,srcW,w);
        draw_window_shadow(x,y,w,h,r,cover,256);
        // Composite the cached frame with rounded top and bottom corners in one
        // pass. The interior is copied as whole rows; only the corner radius
        // bands are blended per pixel.
        for(int b=0;b<h;b++){
            int yy=y+b;
            if(yy<0 || yy>=sh)continue;
            if(clipOn && canvas==clipBase && (yy<clipY0 || yy>=clipY1))continue;
            int dy=b<h/2?b:h-1-b;
            int edge=dy<r?r:0;
            const u32 *row=window_row(b,w,h,srcW,srcH);
            u32 *dst=canvas+yy*sw+x;
            if(!edge){
                blit(dst,row,w);
            }else{
                for(int a=0;a<edge;a++){
                    int k=coverage(a,dy,r);
                    if(k>=256){dst[a]=row[a];dst[w-1-a]=row[w-1-a];}
                    else if(k){dst[a]=mix(dst[a],row[a],k);dst[w-1-a]=mix(dst[w-1-a],row[w-1-a],k);}
                }
                blit(dst+edge,row+edge,w-2*edge);
            }
        }
        // Draw the frame outline over the composited body so it stays crisp
        // over translucent mica title bars and light client backgrounds.
        draw_window_border(x,y,w,h,r,light);
        return;
    }
    unsigned dur=animDur[kind];
    unsigned tt=st.uptime-anim[i];if(tt>dur)tt=dur;
    int cx,cy;dock_center(i,&cx,&cy);
    int wc=win_x(p)+w/2,hc=win_y(p)+h/2;
    int e,scale,alpha,ccx=wc,ccy=hc,dyOff=0;
    if(kind==ANIM_OPEN){
        e=ease_out(tt,dur);
        scale=32+(256-32)*e/256;
        ccx=cx+(wc-cx)*e/256;ccy=cy+(hc-cy)*e/256;
        alpha=e*5;if(alpha>256)alpha=256;
    }else if(kind==ANIM_MIN){
        e=ease_io(tt,dur);
        scale=256-(256-32)*e/256;
        ccx=wc+(cx-wc)*e/256;ccy=hc+(cy-hc)*e/256;
        alpha=256-e*240/256;
    }else{
        e=ease_out(tt,dur);
        scale=256-e*26/256;
        alpha=256-e;
        dyOff=e*12/256;
    }
    int dw=w*scale/256,dh=h*scale/256;
    if(dw<8)dw=8;
    if(dh<8)dh=8;
    scaled_window(ccx-dw/2,ccy-dh/2+dyOff,dw,dh,alpha,srcW,srcH);
}
// Screen rectangle a window occupies while animating at time tt (for damage).
static void anim_rect(int i,unsigned tt,int *x0,int *y0,int *x1,int *y1){
    Window *p=win+i;unsigned kind=animKind[i];
    if(!kind)return;
    int w=win_w(p),h=win_h(p);
    unsigned dur=animDur[kind];if(tt>dur)tt=dur;
    if(kind==ANIM_MAX || kind==ANIM_RESTORE){
        int e=ease_out(tt,dur);
        int tx=win_x(p),ty=win_y(p),tw=win_w(p),th=win_h(p);
        int x=animX[i]+(tx-animX[i])*e/256,y=animY[i]+(ty-animY[i])*e/256;
        int dw=animW[i]+(tw-animW[i])*e/256,dh=animH[i]+(th-animH[i])*e/256;
        *x0=x-SHADOW_R-6;*y0=y-SHADOW_R-6;*x1=x+dw+SHADOW_R+6;*y1=y+dh+SHADOW_R+SHADOW_Y+6;return;
    }
    int cx,cy;dock_center(i,&cx,&cy);
    int wc=win_x(p)+w/2,hc=win_y(p)+h/2;
    int e,scale,ccx=wc,ccy=hc,dyOff=0;
    if(kind==ANIM_OPEN){
        e=ease_out(tt,dur);
        scale=32+(256-32)*e/256;
        ccx=cx+(wc-cx)*e/256;ccy=cy+(hc-cy)*e/256;
    }else if(kind==ANIM_MIN){
        e=ease_io(tt,dur);
        scale=256-(256-32)*e/256;
        ccx=wc+(cx-wc)*e/256;ccy=hc+(cy-hc)*e/256;
    }else{
        e=ease_out(tt,dur);
        scale=256-e*26/256;
        dyOff=e*12/256;
    }
    int dw=w*scale/256,dh=h*scale/256;
    if(dw<8)dw=8;
    if(dh<8)dh=8;
    int m=SHADOW_R+6;
    *x0=ccx-dw/2-m;*y0=ccy-dh/2+dyOff-m;*x1=ccx-dw/2+dw+m;*y1=ccy-dh/2+dyOff+dh+m;
}
static int dock_hover(int x,int y){
    int ax=dock_app_x(),by=dock_top_y(),step=dock_step();
    int x0=ax+DOCK_PAD,x1=x0+dockCount*step;
    if(y<by || y>=by+DOCK_H || x<x0 || x>=x1)return -1;
    int i=(x-x0)/step;
    return i>=0 && i<dockCount?i:-1;
}
static int start_hover(int x,int y){
    return hit(x,y,dock_sys_x(),dock_top_y(),dock_sys_w(),DOCK_H);
}
static void render_desktop(void){
    target(canvas,sw,sh);
    // Always rebuild the damaged rectangle from the clean desktop layer.
    // No underlay snapshots or stale partial-pixel paths are involved, which
    // makes window moves, flyouts and overlapping windows deterministic.
    // When a dirty rectangle is active only copy that band, not the whole
    // 3.3 MiB framebuffer, so dragging stays responsive under software VGA.
    if(clipOn && canvas==clipBase){
        for(int yy=clipY0;yy<clipY1;yy++)
            blit(canvas+yy*sw+clipX0,back+yy*sw+clipX0,clipX1-clipX0);
    }else blit(canvas,back,sw*sh);
    render_status();
    Window *cover=0;
    for(int k=ORDER_N-1;k>=0;k--){
        int id=order[k];
        if(win[id].visible && !animKind[id]){cover=win+id;break;}
    }
    for(int i=0;i<ORDER_N;i++)
        draw_window(order[i],win+order[i]==cover?0:cover);
    int by=dock_top_y();
    if(damOn && damY1<=by-SHADOW_R && hover<0)return;
    int sx=dock_sys_x(),swd=dock_sys_w(),ax=dock_app_x(),aw=dock_app_w();
    // Two independent frosted capsules, detached from the bottom edge and
    // separated by a small gap: system launcher island + application island.
    draw_window_shadow(sx,by,swd,DOCK_H,DOCK_RADIUS,0,170);
    draw_window_shadow(ax,by,aw,DOCK_H,DOCK_RADIUS,0,160);
    sk_glass_panel(sx,by,swd,DOCK_H,DOCK_RADIUS,156,0xc7d6ea);
    sk_glass_panel(ax,by,aw,DOCK_H,DOCK_RADIUS,150,0xc7d6ea);
    int size=clamp(dock_step()-10,24,36),tile=44;
    int cy=by+DOCK_H/2;
    for(int i=0;i<dockCount;i++){
        int x=dock_icon_x(i),id=dock[i];
        int running=id!=4 && win[id].visible;
        int rise=(lift[i]*6+3)/7;
        if(hover==i)ui_border_rect(x+24-tile/2,cy-tile/2-rise/2,tile,tile,12,0xffffff,0xcfdcea);
        draw_app(x+24-size/2,cy-size/2-rise,id,size);
        if(running){
            int w=focus==id?14:5;
            box(x+24-w/2,by+DOCK_H-9,w,3,1,focus==id?BLUE:0x7f8b99);
        }
    }
    if(startOpen || start_hover(mx,my)){
        int scx=sx+swd/2;
        ui_border_rect(scx-tile/2,cy-tile/2,tile,tile,12,0xffffff,0xcfdcea);
    }
    icon(sx+(swd-size)/2,cy-size/2,0,size);
    if(hover>=0 && lift[hover]>=4){
        int x=dock_icon_x(hover),id=dock[hover];
        int w=id>=PKG_SLOT0?text_w(title_of(id),14,8)+26:id==2?54:id==4?84:id==5?66:id==6?54:id==10?42:98;
        int tx=x+24-w/2;
        if(tx<6)tx=6;
        if(tx+w>sw-6)tx=sw-6-w;
        int ty=by-44+(7-lift[hover])*3;
        box(tx,ty,w,33,11,0x17233b);
        label(tx+13,ty+5,title_of(id),WHITE,0);
    }
    render_status_panel();
}
// Control centre flyout. Drawn into `frame` first, then composited onto the
// canvas with a slide-up + fade animation as it opens and closes.
static int cc_pw(void){return 390;}
static int cc_ph(void){return 412;}
static int cc_px(void){return sw-cc_pw()-24;}
static int cc_py(void){return 50;}
// Card radius matches scaled_window's corner mask (16) so no frame leftover
// shows at the corners while the flyout animates.
static void draw_cc(void){
    int pw=cc_pw(),ph=cc_ph();
    box(0,0,pw,ph,0,WHITE);
    char tm[12];clock_text(tm,0);
    label(24,18,"控制中心",INK,1);
    label(pw-24-5*8,20,tm,BLUE,0);
    const char *tl[]={"切换壁纸","分辨率","截屏","截图查看","锁屏","电源"};
    const char *ts[]={"主题与背景","","保存当前画面","","锁定桌面","关机 / 重启"};
    int tw=(pw-24*2-12)/2,th=64;
    for(int k=0;k<6;k++){
        int col=k%2,row=k/2;
        int x=24+col*(tw+12),y=52+row*(th+10);
        sk_card(x,y,tw,th,UI_CARD_RADIUS,skTheme.card,0xdde4ef);
        u32 accent=BLUE;
        if(k==2 || k==3)accent=0x008f86;
        if(k==4)accent=0x8651db;
        if(k==5)accent=0xc32943;
        box(x+12,y+14,4,20,2,accent);
        label(x+24,y+11,tl[k],INK,1);
        if(k==1){
            char rb[24];int n=0;
            n=appnum(rb,n,st.screenW?st.screenW:WIDTH);
            n=sapp(rb,n," × ");
            n=appnum(rb,n,st.screenH?st.screenH:HEIGHT);
            label(x+24,y+34,rb,DIM,0);
        }else if(k==3){
            char cb[24];int n=sapp(cb,0,"截图");n=appnum(cb,n,shotCount);sapp(cb,n," 张");
            label(x+24,y+34,cb,DIM,0);
        }else label(x+24,y+34,ts[k],DIM,0);
    }
    int ny=52+3*(th+10)+2;
    box(24,ny,pw-48,1,0,LINE);
    label(24,ny+12,"通知",DIM,0);
    if(!notifCount)label(24,ny+38,"暂无通知",DIM,0);
    else for(int i=0;i<3 && i<notifCount;i++){
        int yy=ny+38+i*30;
        if(yy+16>ph-8)break;
        box(24,yy+6,6,6,3,BLUE);
        label(40,yy,notifs[i].text,INK,0);
    }
}
static unsigned panelAt;
static int panelClose;
static void close_cc(void){
    if(panel && !panelClose){panelClose=1;panelAt=st.uptime;}
}
static void open_cc(void){
    if(!panel){panel=1;panelClose=0;panelAt=st.uptime;}
    else if(panelClose){panelClose=0;panelAt=st.uptime;}
}
static void render_cc(void){
    int pw=cc_pw(),ph=cc_ph();
    unsigned dur=14;
    unsigned dt=st.uptime-panelAt;if(dt>dur)dt=dur;
    if(panelClose && dt>=dur){panel=0;panelClose=0;return;}
    int w=pw,h=ph;
    target(frame,w,h);
    draw_cc();
    target(canvas,sw,sh);
    int e,alpha,off;
    if(!panelClose){e=ease_out(dt,dur);alpha=e;off=(256-e)*14/256;}
    else{e=ease_out(dur-dt,dur);alpha=e;off=(256-e)*14/256;}
    if(alpha<=0)return;
    scaled_window(cc_px(),cc_py()+off,w,h,alpha,w,h);
    frameOwner=-1;
}
static void render_power(void){
    for(int i=0;i<sw*sh;i++)canvas[i]=mix(canvas[i],0x0f173b,120);
    int w=430,h=286;
    int x=(sw-w)/2,y=(sh-h)/2;
    box(x-4,y-4,w+8,h+8,22,0xb9c6dc);
    box(x,y,w,h,20,WHITE);
    label(x+32,y+26,"电源菜单",INK,2);
    label(x+32,y+64,"选择要执行的操作",DIM,0);
    int bw=(w-64-12)/2,bh=48;
    const char *lab[]={"锁屏","重启","关机","取消"};
    for(int k=0;k<4;k++){
        int col=k%2,row=k/2;
        int bx=x+32+col*(bw+12),by=y+102+row*(bh+12);
        u32 fill=0xf1f5fc,txt=INK;
        if(k==2){fill=0xbf2644;txt=WHITE;}
        if(k==3)fill=0xeef2fa;
        box(bx,by,bw,bh,12,fill);
        int tw=text_w(lab[k],16,8);
        label(bx+(bw-tw)/2,by+13,lab[k],txt,1);
    }
}
static void render_lock(void){
    target(canvas,sw,sh);
    blit(canvas,back,sw*sh);
    unsigned ft=st.uptime-lockAt;if(ft>14)ft=14;
    int dark=132*ease_out((int)ft,14)/256;
    for(int i=0;i<sw*sh;i++)canvas[i]=mix(canvas[i],0x0b1022,dark);
    int cw=520,cg=286;
    int x=(sw-cw)/2,y=(sh-cg)/2;
    box(x-5,y-5,cw+10,cg+10,26,0x2a3550);
    box(x,y,cw,cg,22,0xffffff);
    icon(x+cw/2-24,y+20,0,48);
    int tx=x+cw/2;
    char tm[12];clock_text(tm,1);
    int tw=text_w(tm,18,18);
    label(tx-tw/2,y+86,tm,INK,3);
    char dt[64];date_text(dt);
    tw=text_w(dt,16,8);
    label(tx-tw/2,y+150,dt,DIM,1);
    const char *hint="点击或按任意键解锁";
    tw=text_w(hint,16,8);
    box(tx-tw/2-18,y+210,tw+36,36,18,0xeef3ff);
    label(tx-tw/2,y+219,hint,BLUE,0);
}
static void render_viewer(void){
    if(viewerSlot<0||!shotCount){
        viewer=0;return;
    }
    const u32 *img=(const u32*)(viewerSlot?SHOT2:SHOT1);
    int iw=shotW[viewerSlot],ih=shotH[viewerSlot];
    if(iw==sw && ih==sh)blit(canvas,img,sw*sh);
    else{
        for(int i=0;i<sw*sh;i++)canvas[i]=0x101828;
        int ox=(sw-iw)/2,oy=(sh-ih)/2;
        for(int j=0;j<ih;j++){
            int yy=oy+j;if(yy<0||yy>=sh)continue;
            u32 *dst=canvas+yy*sw;
            const u32 *src=img+j*iw;
            for(int i=0;i<iw;i++){
                int xx=ox+i;if(xx<0||xx>=sw)continue;
                dst[xx]=src[i];
            }
        }
    }
    int bw=376,bh=46,bx=(sw-bw)/2,by=sh-66;
    box(bx,by,bw,bh,14,0x17233b);
    const char *lab[]={"上一张","下一张","删除","关闭"};
    for(int k=0;k<4;k++){
        int x=bx+10+k*90;
        if(k==2 && shotCount<1)continue;
        int tw=text_w(lab[k],14,8);
        label(x+42-tw/2,by+13,lab[k],WHITE,0);
        if(k&&k<3)box(x-8,by+12,1,22,0,0x35435e);
    }
    char cnt[24];int n=sapp(cnt,0,"截图 ");
    n=appnum(cnt,n,shotCount);
    sapp(cnt,n," 张");
    box(24,50,96,30,11,0x17233b);
    label(40,57,cnt,WHITE,0);
}
static void render_ask(void){
    static const char *names[PKG_SLOTS]={"Prism.stx","Pulse.stx","Memo.stx","Atlas.stx",
        "Beacon.stx","Settings.stx","Tools.stx","Viewer.stx","Desktop.stx","",
        "Terminal.stx","Package.stx"};
    const char *name=names[askFor]?names[askFor]:title_of(askFor);
    recovery_box(dialogX,dialogY,name,!!(st.failed&(1u<<askFor)),1);
}
static void place_dialog(void){
    dialogX=(sw-REC_W)/2;dialogY=(sh-REC_H)/2;
    askReady=dialogDrag=drag=viewer=0;dam_clear();refresh=1;
}
static void render_message(void){
    MessageBox *m=&message.box;
    char title[128];int n=0;
    if(message.owner>=PKG_SLOT0 && message.owner<TASK_SLOTS){
        n=sapp(title,0,title_of(message.owner));n=sapp(title,n," - ");
    }
    sapp(title,n,m->title[0]?m->title:(m->kind==MSG_ERROR?"错误":"消息"));
    system_dialog(dialogX,dialogY,title,m->text,0,m->kind,DIALOG_SINGLE);
}
static void resolve_ask(int choice){
    int pid=askFor;
    if(!pid || choice==REC_NONE)return;
    askFor=askReady=0;
    call(DECIDE,(choice<<8)|pid);
    call(QUERY,(u32)&st);
    refresh=1;
}
// Start menu: search, pinned apps and a power button with a submenu.
// Installed packages join the pinned list automatically: the kernel reports
// their slot and name in Stats.
static const int startApps[]={1,2,3,5,6,7,10,11,BROWSER_SLOT};
static const char *startKeys[]={"pulse","memo","atlas","settings","tools","viewer","terminal","package","browser"};
#define PIN_N 9
#define START_N (PIN_N+PKG_MAX)
#define SM_W 440
#define SM_H 536
static int slower(int c){return c>='A'&&c<='Z'?c+32:c;}
static int start_match(const char *q,int k){
    if(!q[0])return 1;
    const char *s=startKeys[k];
    for(;*s;s++){
        int i=0;while(q[i] && slower(s[i])==slower(q[i]))i++;
        if(!q[i])return 1;
    }
    return 0;
}
// A package matches the search on its installed name (ASCII run match).
static int pkg_match(const char *q,int k){
    if(!q[0])return 1;
    const char *s=pkgTitle[k];
    for(;*s;s++){
        int i=0;
        while(q[i] && slower(s[i])==slower(q[i]) && s[i])i++;
        if(!q[i])return 1;
    }
    return 0;
}
static int start_filter(int *out){
    int n=0;
    for(int k=0;k<PIN_N;k++)if(start_match(startQuery,k))out[n++]=startApps[k];
    for(int k=0;k<(int)st.pkgCount && k<PKG_MAX;k++)
        if(pkg_match(startQuery,k))out[n++]=(int)st.pkgSlot[k];
    return n;
}
static void start_metrics(int *x,int *y,int *w,int *h){
    *w=SM_W;*h=SM_H;
    *x=(sw-*w)/2;
    if(*x<12)*x=12;
    if(*x+*w>sw-12)*x=sw-12-*w;
    *y=dock_top_y()-*h-12;
}
static int start_cell_w(void){return (SM_W-40)/3;}
static int start_cell_xy(int k,int *cx,int *cy){
    int x,y,w,h;start_metrics(&x,&y,&w,&h);
    int cw=start_cell_w(),ch=100;
    *cx=x+20+(k%3)*cw;*cy=y+100+(k/3)*ch;
    return 0;
}
static int start_cell_at(int px,int py,int n){
    int cw=start_cell_w();
    for(int k=0;k<n;k++){
        int cx,cy;start_cell_xy(k,&cx,&cy);
        if(hit(px,py,cx,cy,cw,100))return k;
    }
    return -1;
}
static void start_pw_box(int *px,int *py){
    int x,y,w,h;start_metrics(&x,&y,&w,&h);
    *px=x+w-20-124;*py=y+h-62-126;
}
static void draw_start_menu(int w,int h){
    // Card background first; the frame buffer is shared with window chrome.
    box(0,0,w,h,0,0xf6f8fc);
    // Header: brand glyph and search field (shared input grammar).
    icon(22,18,0,36);
    int qn=0;while(startQuery[qn])qn++;
    ui_border_rect(68,16,w-88,40,9,WHITE,qn?BLUE:UI_FIELD);
    if(qn)box(70,54,w-92,2,1,BLUE);
    if(qn)label(84,25,startQuery,INK,0);
    else label(84,25,"搜索应用",DIM,0);
    if(qn && (st.uptime/50)%2)box(84+text_w(startQuery,14,8)+1,25,2,18,0,BLUE);
    // Pinned apps section.
    int ids[START_N],n=start_filter(ids);
    label(24,76,qn?"搜索结果":"已固定",INK,1);
    ui_border_rect(w-130,64,110,31,9,0xe5edff,0xbfd5f7);
    icon(w-121,69,22,20);label(w-94,69,"软件商店",BLUE,0);
    box(20,98,w-40,1,0,LINE);
    if(!n)label(180,220,"没有匹配的应用",DIM,1);
    int cw=start_cell_w();
    for(int k=0;k<n && k<START_N;k++){
        int lx=20+(k%3)*cw,ly=108+(k/3)*100;
        if(k==startHov)sk_card(lx+4,ly,cw-8,88,UI_CARD_RADIUS,0xedf4ff,0xc4d8f7);
        draw_app(lx+cw/2-24,ly+8,ids[k],48);
        int tw=text_w(title_of(ids[k]),14,8);
        label(lx+(cw-tw)/2,ly+62,title_of(ids[k]),k==startHov?BLUE:INK,0);
    }
    box(20,h-52,w-40,1,0,LINE);
    label(24,h-36,"Statky OS",DIM,0);
    // Single power button; its submenu opens upward on click. The glyph is the
    // Lucide power icon rasterized into build/icons.bin (id 15).
    ui_border_rect(w-64,h-60,44,34,10,startPw?0xe2e8f5:0xf1f5fc,startPw?0xb9c9e0:0xd7deea);
    lib_icon(w-54,h-53,IL_SHUTDOWN,24,INK);
    if(startPw){
        int px,py;start_pw_box(&px,&py);
        int x,y,pw,ph;start_metrics(&x,&y,&pw,&ph);
        int lx=px-x,ly=py-y;
        sk_card(lx-1,ly-1,126,124,14,WHITE,0xc9d5ea);
        const char *items[]={"锁屏","重启","关机"};
        for(int k=0;k<3;k++){
            int ry=ly+6+k*36;
            int on=hit(mx,my,px+4,py+6+k*36,116,34);
            if(on)box(lx+6,ry,112,32,9,k==2?0xfde8ec:0xe6efff);
            label(lx+20,ry+8,items[k],k==2?0xc32943:INK,0);
        }
    }
}
static void open_start(void){
    startOpen=1;startClose=0;startHov=-1;startPw=0;startQuery[0]=0;startAt=st.uptime;
    panel=0;powerMenu=0;
}
static void close_start(void){
    if(startOpen && !startClose){startClose=1;startAt=st.uptime;}
}
static int start_pw_item(int px,int py){
    int x,y;start_pw_box(&x,&y);
    for(int k=0;k<3;k++)if(hit(px,py,x+4,y+6+k*36,116,34))return k;
    return -1;
}
static int start_click(int px,int py){
    int x,y,w,h;start_metrics(&x,&y,&w,&h);
    if(startPw){
        int item=start_pw_item(px,py);
        if(item>=0){
            startPw=0;
            if(item==0){startOpen=0;startClose=0;locked=1;}
            else if(item==1){startOpen=0;startClose=0;powerMenu=1;}
            else{startOpen=0;startClose=0;call(POWEROP,0);}
            refresh=1;return 1;
        }
        startPw=0;
        if(hit(px,py,x+w-64,y+h-60,44,34)){startPw=1;refresh=1;return 1;}
        if(hit(px,py,x,y,w,h)){refresh=1;return 1;}
        close_start();refresh=1;return 1;
    }
    if(!hit(px,py,x,y,w,h)){close_start();refresh=1;return 1;}
    if(hit(px,py,x+w-64,y+h-60,44,34)){startPw=1;refresh=1;return 1;}
    int ids[START_N],n=start_filter(ids);
    if(hit(px,py,x+w-130,y+64,110,31)){
        startOpen=0;startClose=0;startPw=0;
        call(STORE_ACTION,0);refresh=1;return 1;
    }
    int k=start_cell_at(px,py,n);
    if(k>=0){
        startOpen=0;startClose=0;startPw=0;
        open_window(ids[k]);
        refresh=1;
    }
    return 1;
}
static void render_start_anim(void){
    unsigned dur=16;
    unsigned dt=st.uptime-startAt;if(dt>dur)dt=dur;
    if(startClose && dt>=dur){startOpen=0;startClose=0;startPw=0;return;}
    target(frame,SM_W,SM_H);
    draw_start_menu(SM_W,SM_H);
    target(canvas,sw,sh);
    int e=ease_out(dt,dur);
    int alpha,off;
    if(!startClose){alpha=e;off=(256-e)*12/256;}
    else{int back=ease_out(dur-dt,dur);alpha=back;off=(256-back)*12/256;}
    if(alpha<=0)return;
    int x,y,w,h;start_metrics(&x,&y,&w,&h);
    scaled_window(x,y+off,w,h,alpha,w,h);
    frameOwner=-1;
}
static void render_menu(void){
    int x,y,w,h;menu_metrics(&x,&y,&w,&h);
    unsigned dt=st.uptime-topmenuAt;if(dt>10)dt=10;
    int e=ease_out(dt,10),alpha=e,off=(256-e)*8/256;
    if(alpha<=0)return;
    target(frame,w,h);
    box(0,0,w,h,0,WHITE);
    for(int k=0;k<MENU_N;k++){
        int iy=4+k*MENU_ITEM_H;
        int on=hit(mx,my,x+4,y+6+k*MENU_ITEM_H,w-8,MENU_ITEM_H-2);
        if(on)box(4,iy,w-8,MENU_ITEM_H-2,8,k==1?0xfde8ec:0xe6efff);
        label(14,iy+8,menuItems[k],k==1?0xc32943:INK,0);
    }
    target(canvas,sw,sh);
    scaled_window(x,y-6+off,w,h,alpha,w,h);
    frameOwner=-1;
}
static void menu_click(int x,int y){
    int mx_,my_,w,h;menu_metrics(&mx_,&my_,&w,&h);
    if(!hit(x,y,mx_,my_,w,h)){topmenu=0;refresh=1;return;}
    for(int k=0;k<MENU_N;k++){
        int iy=my_+6+k*MENU_ITEM_H;
        if(!hit(x,y,mx_+4,iy,w-8,MENU_ITEM_H-2))continue;
        topmenu=0;
        if(k==0){powerMenu=0;open_cc();}
        else{powerMenu=1;panel=0;}
        refresh=1;return;
    }
}
static void render_switcher(void){
    if(!swActive)return;
    unsigned age=st.uptime-swAt;
    if(age>30){swActive=0;return;}
    int w=328,h=82;
    int ein=ease_out(age<12?age:12,12);
    int fade=age>20?256-(int)(age-20)*256/10:256;
    if(fade<0)fade=0;
    target(frame,w,h);
    box(0,0,w,h,0,0xf6f8fc);
    box(0,0,5,h,0,BLUE);
    icon(20,17,app_icon(swTarget),48);
    label(84,16,title_of(swTarget),INK,1);
    label(84,46,"Alt+Tab 切换窗口",DIM,0);
    target(canvas,sw,sh);
    int x=(sw-w)/2,y=dock_top_y()-h-76;
    int alpha=fade*ein/256;
    if(alpha>0)scaled_window(x,y,w,h,alpha,w,h);
    frameOwner=-1;
}
static void render_toast(void){
    if(!toast_on())return;
    unsigned age=st.uptime-toastAt;
    unsigned dur=12;
    int e=age<dur?ease_out(age,dur):256;
    int out=(int)(toastUntil-st.uptime);
    int alpha=256,slide=0;
    if(out<(int)dur){int q=ease_out((unsigned)out,dur);alpha=q;slide=(256-q)*70/256;}
    int w=320,h=64;
    target(frame,w,h);
    box(0,0,w,h,0,WHITE);
    box(0,0,5,h,0,BLUE);
    label(16,10,"通知",DIM,0);
    label(16,32,toastText,INK,1);
    target(canvas,sw,sh);
    int x=sw-w-18+(256-e)*w/256+slide, y=dock_top_y()-h-16;
    if(alpha>0)scaled_window(x,y,w,h,alpha,w,h);
    frameOwner=-1;
}
static void render(void){
    set_clip(canvas,0,0,0,0,0);
    if(damOn)clip_to(canvas,damX0,damY0,damX1,damY1,sw,sh);
    if(viewer){set_clip(canvas,0,0,0,0,0);render_viewer();return;}
    if(locked){set_clip(canvas,0,0,0,0,0);render_lock();return;}
    render_desktop();
    if(startOpen)render_start_anim();
    if(panel)render_cc();
    if(powerMenu)render_power();
    if(topmenu)render_menu();
    if(netmenu)render_netmenu();
    if(volmenu)render_volmenu();
    if(toast_on())render_toast();
    if(swActive)render_switcher();
    if(askFor)render_ask();
    else if(msgOpen)render_message();
    if(damOn)set_clip(canvas,0,0,0,0,0);
}
static void finish_focus(int except){
    focus=0;
    for(int k=ORDER_N-1;k>=0;k--){
        int id=order[k];
        if(id!=except && win[id].visible){focus=id;break;}
    }
}
static void open_window(int i){
    if(st.ask&(1u<<i))return;
    if(!st.proc[i].alive){
        if(call(CONTROL,ACTION(i,START)))return;
        call(QUERY,(u32)&st);
    }
    if(!win[i].visible){
        animKind[i]=ANIM_OPEN;anim[i]=st.uptime;win[i].visible=1;
    }
    int n=0;
    for(int k=0;k<ORDER_N;k++)if(order[k]!=i)order[n++]=order[k];
    order[ORDER_N-1]=i;
    focus=i;refresh=1;
}
// A first frame publishes a window. Minimized windows stay in the dock.
static void sync_apps(void){
    call(APPINFO,(u32)&apps);
    int count=9;
    for(int i=PKG_SLOT0;i<TASK_SLOTS;i++){
        Process *p=&st.proc[i];
        if(!p->alive || !p->updates)continue;
        if(i>=APP_FIRST){
            AppInfo *a=&apps.slot[i];
            if(a->instance!=p->instance)continue;
            if(shown[i]!=p->instance){
                shown[i]=p->instance;
                Window *w=win+i;
                w->w=a->window.w;w->h=a->window.h;
                w->max=0;
                w->x=clamp((sw-win_w(w))/2+20*((i-APP_FIRST)%6),0,sw-win_w(w));
                w->y=clamp((work_bottom()-win_h(w))/2+20*((i-APP_FIRST)%6),0,work_bottom()-win_h(w));
                w->visible=0;frameOwner=-1;
                // The WebDeck browser host starts with the desktop but does not
                // open a window on its own; the dock (or opening a .html file)
                // brings it up when the user asks for it.
                if(i!=BROWSER_SLOT)open_window(i);
            }
        }
        int have=0;
        for(int k=0;k<count;k++)if(dock[k]==i){have=1;break;}
        if(!have){
            if(dock[count]!=i)refresh=1;
            dock[count++]=i;
        }
    }
    if(count!=dockCount){dockCount=count;hover=-1;refresh=1;}
}
static void minimize_window(int i){
    Window *p=win+i;
    if(!p->visible || animKind[i]==ANIM_MIN || animKind[i]==ANIM_CLOSE)return;
    animKind[i]=ANIM_MIN;anim[i]=st.uptime;p->visible=0;
    if(drag==i)drag=0;
    finish_focus(i);refresh=1;
}
static void close_window(int i){
    Window *p=win+i;
    if(!p->visible && animKind[i]==ANIM_NONE)return;
    // Closing a package window stops its process; the store decides whether
    // to keep it installed. System apps keep running (minimised) as before.
    if(i>=PKG_SLOT0 && i!=BROWSER_SLOT && st.proc[i].alive)call(CONTROL,ACTION(i,STOP)|(st.proc[i].instance<<16));
    animKind[i]=ANIM_CLOSE;anim[i]=st.uptime;p->visible=0;
    if(drag==i)drag=0;
    finish_focus(i);refresh=1;
}
static void cycle_focus(int dir){
    int ids[PKG_SLOTS],n=0;
    for(int k=0;k<ORDER_N;k++){
        int id=order[k];
        if(win[id].visible && id!=4 && id!=8 && id!=9)ids[n++]=id;
    }
    if(!n){swTarget=3;open_window(3);}
    else{
        int pos=-1;for(int k=0;k<n;k++)if(ids[k]==focus)pos=k;
        int next=pos<0?(dir>0?0:n-1):(pos+dir+n)%n;
        swTarget=ids[next];open_window(swTarget);
    }
    swActive=1;swAt=st.uptime;refresh=1;
}
static void toggle_desktop(void){
    if(!desktopShown){
        desktopMask=0;
        int ids[PKG_SLOTS],n=0;
        for(int k=0;k<ORDER_N;k++){
            int id=order[k];
            if(win[id].visible && id!=4 && id!=8 && id!=9){desktopMask|=1u<<id;ids[n++]=id;}
        }
        for(int k=0;k<n;k++)minimize_window(ids[k]);
        desktopShown=1;
    }else{
        int ids[PKG_SLOTS],n=0;
        for(int k=0;k<ORDER_N;k++){int id=order[k];if((desktopMask&(1u<<id)) && st.proc[id].alive)ids[n++]=id;}
        for(int k=0;k<n;k++)if(!win[ids[k]].visible)open_window(ids[k]);
        desktopMask=0;desktopShown=0;
    }
    refresh=1;
}
static void click(void){
    if(hover>=0){
        int id=dock[hover];
        if(id==4){theme^=1;refresh=1;}
        else if(win[id].visible && focus==id && animKind[id]==ANIM_NONE)minimize_window(id);
        else open_window(id);
        return;
    }
    for(int n=ORDER_N-1;n>=0;n--){
        int i=order[n];
        Window *p=win+i;
        int x=mx-win_x(p),y=my-win_y(p);
        if(!p->visible || animKind[i]!=ANIM_NONE || !hit(x,y,0,0,win_w(p),win_h(p)))continue;
        int ch=chrome_h(p);
        x=x*p->w/win_w(p);y=y*(p->h+ch)/win_h(p);
        open_window(i);
        if(i==10 && y<38){
            // The Terminal's tab strip is its title bar: drag, minimise, close.
            if(x>=p->w-50)close_window(i);
            else if(x>=p->w-92)minimize_window(i);
            else{
                int dbl=lastTitleWin==i && st.uptime-lastTitleClick<55;
                lastTitleWin=i;lastTitleClick=st.uptime;
                if(dbl)toggle_max(i);
                else if(!p->max){drag=i;dx=mx-win_x(p);dy=my-win_y(p);}
            }
        }else if(browser_win(p) && y<36){
            // Edge-style immersive tab strip: the app draws the tabs and its
            // controls itself and reports where the empty strip begins
            // (styleDrag). Everything right of the last tab drags the window.
            unsigned dragFrom=st.styleDrag[i];
            if(x>=p->w-50)close_window(i);
            else if(x>=p->w-92)minimize_window(i);
            else if(x>=(int)dragFrom && dragFrom>0){
                int dbl=lastTitleWin==i && st.uptime-lastTitleClick<55;
                lastTitleWin=i;lastTitleClick=st.uptime;
                if(dbl)toggle_max(i);
                else if(!p->max){drag=i;dx=mx-win_x(p);dy=my-win_y(p);}
            }else post_event(i,(rclick?RIGHT:0)|CLICK|x|(y<<12));
        }else if(y<ch){
            if(x>=p->w-50)close_window(i);
            else if(x>=p->w-92)minimize_window(i);
            else{
                int dbl=lastTitleWin==i && st.uptime-lastTitleClick<55;
                lastTitleWin=i;lastTitleClick=st.uptime;
                if(dbl)toggle_max(i);
                else if(!p->max){drag=i;dx=mx-win_x(p);dy=my-win_y(p);}
            }
        }else if(i!=2 && !(st.dlgOwner && (unsigned)i==st.dlgOwner))post_event(i,(rclick?RIGHT:0)|CLICK|x|((y-ch)<<12));
        return;
    }
}
static int remap_axis(int pos,int before,int after){
    if(after<=0)return 0;
    if(before<=0)return after/2;
    return (clamp(pos,0,before)*after+before/2)/before;
}
static void layout_windows(int oldW,int oldH,int oldScale){
    windowScale=scale_for(sw,sh);
    for(int i=1;i<PKG_SLOTS;i++){
        if(i==4 || i==8 || i==9)continue;
        Window *p=win+i;
        int prevW=(p->w*oldScale+512)/1024;
        int prevH=((p->h+chrome_h(p))*oldScale+512)/1024;
        // p->x/p->y always hold the restored (non-maximised) position.
        p->x=remap_axis(p->x,oldW-prevW,sw-scaled(p->w));
        p->y=remap_axis(p->y,oldH-DOCK_BOTTOM-DOCK_H-10-prevH,sh-DOCK_BOTTOM-DOCK_H-10-scaled(p->h+chrome_h(p)));
    }
    drag=0;
}
static int next_focus(int f){
    int cyc[TASK_SLOTS]={3,2,1,5,6,10,11},n=7;
    for(int i=8;i<dockCount;i++)cyc[n++]=dock[i];
    for(int i=0;i<n;i++)if(cyc[i]==f)return cyc[(i+1)%n];
    return 3;
}
static int mode_index(void){
    unsigned w=st.screenW?st.screenW:WIDTH,h=st.screenH?st.screenH:HEIGHT;
    for(int i=0;i<4;i++)if(modes[i][0]==w && modes[i][1]==h)return i;
    return -1;
}
static void cycle_mode(void){
    int idx=mode_index();
    int next=idx<0?1:(idx+1)%4;
    unsigned w=modes[next][0],h=modes[next][1];
    if(call(SETMODE,w|(h<<16)))return;
    char nb[48];int n=sapp(nb,0,"分辨率已切换");
    n=appnum(nb,n,w);n=sapp(nb,n," × ");n=appnum(nb,n,h);
    push_notif(nb);
}
static void do_capture(void){
    panel=0;powerMenu=0;viewer=0;
    render_desktop();
    int slot=shotCount==0?0:(shotNewest==0?1:0);
    u32 *dst=(u32*)(slot?SHOT2:SHOT1);
    blit(dst,canvas,(unsigned)(sw*sh));
    shotW[slot]=sw;shotH[slot]=sh;
    shotNewest=slot;viewerSlot=slot;
    if(shotCount<2)shotCount++;
    push_notif("已保存截图到相册");
    viewer=1;
}
static void handle_panel_click(int x,int y){
    int pw=cc_pw(),ph=cc_ph();
    int px=cc_px(),py=cc_py();
    if(panelClose)return;
    if(!hit(x,y,px,py,pw,ph)){close_cc();refresh=1;return;}
    int tw=(pw-24*2-12)/2,th=64;
    for(int k=0;k<6;k++){
        int col=k%2,row=k/2;
        int tx=px+24+col*(tw+12),ty=py+52+row*(th+10);
        if(!hit(x,y,tx,ty,tw,th))continue;
        if(k==0){theme^=1;push_notif("已切换壁纸主题");}
        else if(k==1){cycle_mode();}
        else if(k==2){do_capture();return;}
        else if(k==3){if(shotCount>0){viewerSlot=shotNewest;viewer=1;panel=0;}}
        else if(k==4){locked=1;panel=0;}
        else if(k==5){powerMenu=1;panel=0;}
        refresh=1;return;
    }
}
static void handle_power_click(int x,int y){
    int w=430,h=286;
    int px=(sw-w)/2,py=(sh-h)/2;
    int bw=(w-64-12)/2,bh=48;
    for(int k=0;k<4;k++){
        int col=k%2,row=k/2;
        int bx=px+32+col*(bw+12),by=py+102+row*(bh+12);
        if(!hit(x,y,bx,by,bw,bh))continue;
        if(k==0){powerMenu=0;locked=1;}
        else if(k==1){powerMenu=0;call(POWEROP,1);}
        else if(k==2){powerMenu=0;call(POWEROP,0);}
        else powerMenu=0;
        refresh=1;return;
    }
    if(!hit(x,y,px,py,w,h)){powerMenu=0;refresh=1;}
}
static void viewer_action(int x,int y){
    int bw=376,bh=46,bx=(sw-bw)/2,by=sh-66;
    if(!hit(x,y,bx,by,bw,bh))return;
    int k=(x-bx-10)/90;
    if(k<0||k>3)return;
    if(k==0 && shotCount==2){viewerSlot^=1;}
    else if(k==1 && shotCount==2){viewerSlot^=1;}
    else if(k==2){
        if(shotCount==1){shotCount=0;shotNewest=-1;viewerSlot=-1;viewer=0;}
        else if(shotCount==2){
            int keep=viewerSlot^1;
            shotNewest=keep;shotCount=1;viewerSlot=keep;
        }
    }else if(k==3){viewer=0;}
    refresh=1;
}
static unsigned wm_hash(void){
    unsigned h=(unsigned)focus*2654435761u+(unsigned)theme*40503u;
    for(int i=1;i<PKG_SLOTS;i++){if(i==4||i==8||i==9)continue;h=h*31+(unsigned)win[i].x;h=h*31+(unsigned)win[i].y;h=h*31+(unsigned)win[i].visible;}
    return h;
}
static void save_wm(void){
    unsigned h=wm_hash();
    if(h==wmSeen)return;
    wmSeen=h;
    for(int i=0;i<PKG_SLOTS;i++){wm.x[i]=0;wm.y[i]=0;wm.visible[i]=0;}
    for(int i=1;i<PKG_SLOTS;i++){if(i==4||i==8||i==9)continue;wm.x[i]=(unsigned)win[i].x;wm.y[i]=(unsigned)win[i].y;wm.visible[i]=(unsigned)win[i].visible;}
    wm.focus=(unsigned)focus;wm.theme=(unsigned)theme;wm.init=1;
    call(WINMOVE,(u32)&wm);
}
void app(void){
    init_shadow();
    call(QUERY,(u32)&st);
    sw=st.screenW?st.screenW:WIDTH;sh=st.screenH?st.screenH:HEIGHT;
    target(canvas,sw,sh);
    win[1]=(Window){(WIDTH-TW)/2,79,TW,TH,0,0,0};
    win[2]=(Window){WIDTH-NW-95,(HEIGHT-NH)/2-9,NW,NH,0,0,0};
    win[3]=(Window){(WIDTH-FW)/2,78,FW,FH,1,0,0};
    win[5]=(Window){(WIDTH-SW)/2,85,SW,SH,0,0,0};
    win[6]=(Window){(WIDTH-CW)/2,(HEIGHT-CH)/2,CW,CH,0,0,0};
    win[7]=(Window){(WIDTH-VW)/2,(HEIGHT-VH)/2,VW,VH,0,0,0};
    win[10]=(Window){(WIDTH-TW)/2,(HEIGHT-TH)/2-14,TW,TH,0,0,0};
    win[PACK_SLOT]=(Window){(WIDTH-PACKW)/2,60,PACKW,PACKH,0,0,0};

    for(int k=0;k<PKG_MAX;k++)
        win[PKG_SLOT0+k]=(Window){70+k*46,70+k*40,PKGW,PKGH,0,0,0};
    for(int i=1,n=0;i<TASK_SLOTS;i++)if(i!=4 && i!=8 && i!=9)order[n++]=i;
    focus=3;hover=-1;
    if(st.wm.init){
        // Restored after the system restarted this render process.
        theme=st.wm.theme&1;
        for(int i=1;i<PKG_SLOTS;i++){if(i==4||i==8||i==9)continue;win[i].x=(int)st.wm.x[i];win[i].y=(int)st.wm.y[i];win[i].visible=(int)st.wm.visible[i];}
        if((st.wm.focus>=1 && st.wm.focus<=7) || st.wm.focus==10 || st.wm.focus==11 || (st.wm.focus>=PKG_SLOT0 && st.wm.focus<TASK_SLOTS))focus=(int)st.wm.focus;
        for(int i=0;i<ORDER_N;i++)if(order[i]==focus){for(int k=i;k<ORDER_N-1;k++)order[k]=order[k+1];order[ORDER_N-1]=focus;}
    }else{
        animKind[3]=ANIM_OPEN;anim[3]=st.uptime;
    }
    if(st.wm.init)layout_windows(sw,sh,scale_for(sw,sh));
    else layout_windows(WIDTH,HEIGHT,1024);
    wmSeen=0;save_wm();
            unsigned old=0,sec=~0u,desktopSeen=~0u,pkgSeen=~0u;
    refresh=1;
    for(;;){
        call(QUERY,(u32)&st);
        sync_apps();
        save_wm();
        if(locked && !lockWas){lockWas=1;lockAt=st.uptime;refresh=1;}
        else if(!locked)lockWas=0;
        if(desktopSeen!=st.proc[8].updates){
            // The first complete wallpaper may arrive after the initial frame.
            frameOwner=-1;
            desktopSeen=st.proc[8].updates;refresh=1;
        }
        if(pkgSeen!=st.pkgGen){
            // The store changed: refresh the installed package names used by
            // the start menu and the package window titles.
            pkgSeen=st.pkgGen;
            for(int k=0;k<PKG_MAX;k++){
                for(int c=0;c<30;c++)pkgTitle[k][c]=0;
                if((unsigned)k<st.pkgCount)for(int c=0;c<28;c++)pkgTitle[k][c]=st.pkgName[k][c];
            }
            refresh=1;
        }
        if(st.uptime-lastClk>=100 || !clkOk){
            if(!call(CLOCK,(u32)&clk))clkOk=1;
            lastClk=st.uptime;
            if(locked)refresh=1;
        }
        if(st.screenW && (st.screenW!=(unsigned)sw || st.screenH!=(unsigned)sh)){
            int oldW=sw,oldH=sh;
            sw=st.screenW;sh=st.screenH;
            target(canvas,sw,sh);
            layout_windows(oldW,oldH,windowScale);
            if(askFor || msgOpen)place_dialog();
            refresh=1;
        }
        for(int i=1;i<PKG_SLOTS;i++){
            if(i==4 || i==8 || i==9)continue;
            if(animKind[i]){
                if(st.uptime-anim[i]>=animDur[animKind[i]])animKind[i]=ANIM_NONE;
                refresh=1;
            }
            if(!st.proc[i].alive && !(st.ask&(1u<<i)) && (win[i].visible || animKind[i]==ANIM_OPEN)){
                close_window(i);
            }
        }
        unsigned ask=st.ask & ~1u & ~(1u<<4);
        if(askFor && !(ask&(1u<<askFor))){askFor=0;refresh=1;}
        if(!askFor && !msgOpen)for(int i=1;i<PKG_SLOTS;i++){
            if(i!=4 && i!=9 && (ask&(1u<<i))){
                askFor=i;place_dialog();break;
            }
        }
        if(!askFor && !msgOpen && call(MSGNEXT,(u32)&message)==1){
            msgOpen=1;place_dialog();
        }
        unsigned req=(askFor || msgOpen)?0:call(REQUEST,0);
        if(req && req!=4 && req!=9 && req<PKG_SLOTS && req!=8)open_window(req);
        for(int i=1;i<PKG_SLOTS;i++){
            if(i==4 || i==8 || i==9)continue;
            if(win[i].visible && win[i].seen!=st.proc[i].updates){
                // A client published a new surface: recomposite just its window
                // rectangle instead of repainting the whole desktop.
                int wx=win_x(win+i),wy=win_y(win+i);
                dam_add(wx-SHADOW_R-2,wy-SHADOW_R-2,
                        wx+win_w(win+i)+SHADOW_R+2,wy+win_h(win+i)+SHADOW_R+SHADOW_Y+2);
                refresh=1;
            }
            if(animKind[i])refresh=1;
            win[i].seen=st.proc[i].updates;
        }
        if(sec!=st.uptime/100){sec=st.uptime/100;refresh=1;}
        if(locked && st.uptime-lockAt<15)refresh=1;
        if(toast_on())refresh=1;
        if(swActive){if(st.uptime-swAt>30)swActive=0;else refresh=1;}
        unsigned m=call(POINTER,0),key;
        int px=mx,py=my;
        if(m!=old)cursor(0);
        mx=clamp(m&4095,0,sw-1);my=clamp((m>>12)&4095,0,sh-1);
        int clicked=(m&0x1000000) && !(old&0x1000000);
        int rclicked=(m&0x2000000) && !(old&0x2000000);
        // Consume input here before it reaches the underlying application.
        // A queued click or keystroke must not confirm an unseen dialog.
        if((askFor || msgOpen) && !locked){
            int choice=REC_NONE;
            if(askReady && clicked){
                choice=dialog_hit(mx-dialogX,my-dialogY,askFor?DIALOG_CHOICE:DIALOG_SINGLE);
                if(choice==REC_NONE && hit(mx,my,dialogX,dialogY,REC_W-46,44)){
                    dialogDrag=1;grabX=mx-dialogX;grabY=my-dialogY;
                }
            }
            if(!(m&0x1000000))dialogDrag=0;
            if(dialogDrag && old!=m){
                dialogX=clamp(mx-grabX,4,sw-REC_W-4);
                dialogY=clamp(my-grabY,4,sh-REC_H-4);
                refresh=1;
            }
            while((key=call(KEY,0))){
                if(!askReady || choice!=REC_NONE)continue;
                if(key==10 || key==13)choice=REC_OK;
                else if(key==27)choice=REC_CLOSE;
            }
            for(int n=0;n<16 && call(WHEELDELTA,0);n++){}
            if(choice!=REC_NONE){
                if(askFor)resolve_ask(choice);
                else{call(MSGACK,message.seq);msgOpen=askReady=0;refresh=1;}
                dialogDrag=0;old=m;continue;
            }
            if(refresh){dam_clear();render();cursor(1);show(0,0,sw,sh);refresh=0;askReady=1;}
            else if(old!=m){cursor(1);show_cursor(px,py);show_cursor(mx,my);}
            old=m;call(WAIT,0);continue;
        }
        // Mouse wheel: forward each notch to the focused scrollable app.
        if(focus==1 || focus==2 || focus==3 || focus==5 || focus==6 || focus==7 || focus==10 || focus==11 || focus>=PKG_SLOT0){
            int wd=0;
            while((wd=call(WHEELDELTA,0))!=0){
                int n=wd>0?wd:-wd;if(n>8)n=8;
                // The driver reports wheel-down as positive, so flip it here:
                // a positive delta means the wheel went up (toward the top).
                for(int k=0;k<n;k++)post_event(focus,WHEEL|(wd<0?WHEEL_UP:0));
            }
        }
        while((key=call(KEY,0))){
            if(locked){locked=0;refresh=1;continue;}
            if(key==0x104){locked=1;refresh=1;continue;}
            if(key==0x101 || key==0x102){cycle_focus(key==0x101?1:-1);continue;}
            if(key==0x105){if(focus)close_window(focus);refresh=1;continue;}
            if(key==0x103){toggle_desktop();continue;}
            if(viewer){
                if(key==27||key==10)viewer=0;
                refresh=1;continue;
            }
            if(topmenu){if(key==27)topmenu=0;refresh=1;continue;}
            if(powerMenu){if(key==27)powerMenu=0;refresh=1;continue;}
            if(netmenu){if(key==27)netmenu=0;refresh=1;continue;}
            if(volmenu){if(key==27)volmenu=0;refresh=1;continue;}
            if(panel){if(key==27)close_cc();refresh=1;continue;}
            if(startOpen){
                if(key==27){startPw=0;close_start();refresh=1;}
                else if(key==8){int n=0;while(startQuery[n])n++;if(n){startQuery[n-1]=0;startHov=-1;refresh=1;}}
                else if(key==10){
                    int ids[START_N],n=start_filter(ids);
                    if(n>0){startOpen=0;startClose=0;startPw=0;open_window(ids[0]);}
                    refresh=1;
                }else if(key>=32 && key<127){
                    int n=0;while(startQuery[n])n++;
                    if(n<18){startQuery[n]=(char)key;startQuery[n+1]=0;startHov=-1;refresh=1;}
                }
                continue;
            }
            if(key==9)open_window(next_focus(focus));
            else if(key==27 && focus)minimize_window(focus);
            else if(focus==1 || focus==2 || focus==3 || focus==5 || focus==6 || focus==7 || focus==10 || focus==11 || focus>=PKG_SLOT0){
                // 文件浏览对话框打开期间，调用方窗口被模态化：按键只给服务方。
                if(!(st.dlgOwner && (unsigned)focus==st.dlgOwner))post_event(focus,key);
            }
        }
        if(locked){
            if(clicked){locked=0;refresh=1;}
            if(refresh){dam_clear();render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show_cursor(px,py);show_cursor(mx,my);}
            old=m;call(WAIT,0);
            continue;
        }
        if(viewer){
            if(clicked)viewer_action(mx,my);
            if(refresh){dam_clear();render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show_cursor(px,py);show_cursor(mx,my);}
            old=m;call(WAIT,0);
            continue;
        }
        if(topmenu){
            if(clicked){menu_click(mx,my);}
            else if(rclicked){topmenu=0;refresh=1;}
            if(topmenu && st.uptime-topmenuAt<11)refresh=1;
            if(refresh){dam_clear();render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show_cursor(px,py);show_cursor(mx,my);}
            old=m;call(WAIT,0);
            continue;
        }
        if(powerMenu){
            if(clicked)handle_power_click(mx,my);
            if(refresh){dam_clear();render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show_cursor(px,py);show_cursor(mx,my);}
            old=m;call(WAIT,0);
            continue;
        }
        if(netmenu){
            if(clicked){
                int x,y,w,h;netmenu_metrics(&x,&y,&w,&h);
                int nx,nw;status_net_rect(&nx,&nw);
                if(hit(mx,my,desktop_hit_x(),status_y()+4,34,STATUS_H-8)){netmenu=0;toggle_desktop();refresh=1;}
                else if(!hit(mx,my,x,y,w,h) || hit(mx,my,nx,status_y()+4,nw,STATUS_H-8)){
                    netmenu=0;refresh=1;
                }
            }
            else if(rclicked){netmenu=0;refresh=1;}
            if(netmenu && st.uptime-netmenuAt<13)refresh=1;
            if(refresh){dam_clear();render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show_cursor(px,py);show_cursor(mx,my);}
            old=m;call(WAIT,0);
            continue;
        }
        if(volmenu){
            int x,y,w,h;volmenu_metrics(&x,&y,&w,&h);
            int tx,tw;volmenu_slider(&tx,&tw);
            int ty=y+88;
            int vx,vw;status_vol_rect(&vx,&vw);
            int overIcon=hit(mx,my,vx,status_y()+4,vw,STATUS_H-8);
            int overSliver=hit(mx,my,desktop_hit_x(),status_y()+4,34,STATUS_H-8);
            if(volHot!=overIcon){volHot=overIcon;refresh=1;}
            if(clicked){
                if(overSliver){volmenu=0;toggle_desktop();refresh=1;}
                else if(overIcon){volmenu=0;refresh=1;}
                else if(!hit(mx,my,x,y,w,h)){volmenu=0;refresh=1;}
                else if(hit(mx,my,x+8,y+70,44,40)){muted=!muted;refresh=1;}
                else if(hit(mx,my,tx,ty-14,tw,30)){voldrag=1;apply_volume_at(mx);}
            }
            else if(rclicked){volmenu=0;voldrag=0;refresh=1;}
            if(!(m&0x1000000))voldrag=0;
            if(voldrag && (m&0x1000000))apply_volume_at(mx);
            if(volmenu && st.uptime-volmenuAt<13)refresh=1;
            if(refresh){dam_clear();render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show_cursor(px,py);show_cursor(mx,my);}
            old=m;call(WAIT,0);
            continue;
        }
        if(panel){
            if(clicked){
                handle_panel_click(mx,my);
            }
            int hh=dock_hover(mx,my);
            if(hover!=hh){hover=hh;refresh=1;}
            for(int i=0;i<dockCount;i++){
                int diff=(i==hover?7:0)-lift[i];
                if(diff){lift[i]+=clamp(diff,-2,2);refresh=1;}
            }
            if(panel&&!panelClose && st.uptime-panelAt<16)refresh=1;
            if(panel&&panelClose && st.uptime-panelAt<18)refresh=1;
            if(refresh){dam_clear();render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show_cursor(px,py);show_cursor(mx,my);}
            old=m;call(WAIT,0);
            continue;
        }
        int h=dock_hover(mx,my);
        if(hover!=h){hover=h;refresh=1;}
        if(start_hover(mx,my)!=start_hover(px,py))refresh=1;
        {
            char tb[16],yr[8];clock_text(tb,0);year_text(yr);
            int rx=status_year_right();
            int tw=label_w(tb,1),yw=label_w(yr,0);
            int cw=tw>yw?tw:yw;
            int nx,nw,vx,vw;status_net_rect(&nx,&nw);status_vol_rect(&vx,&vw);
            int sy=status_y();
            if(statusHot!=hit(mx,my,rx-cw-4,sy+4,cw+12,STATUS_H-8)
               || netHot!=hit(mx,my,nx,sy+4,nw,STATUS_H-8)
               || volHot!=hit(mx,my,vx,sy+4,vw,STATUS_H-8)
               || sliverHot!=hit(mx,my,desktop_hit_x(),sy+4,34,STATUS_H-8))refresh=1;
        }
        for(int i=0;i<dockCount;i++){
            int diff=(i==hover?7:0)-lift[i];
            if(diff){lift[i]+=clamp(diff,-2,2);refresh=1;}
        }
        if(focus && old!=m){
            Window *p=win+focus;
            if(p->visible && (title_control(p,mx,my)||title_control(p,px,py)))refresh=1;
        }
        if(startOpen && (startAt>st.uptime-20 || startClose))refresh=1;
        if(startOpen && !startClose && startQuery[0] && (st.uptime/50)%2!=(startAt/50)%2)refresh=1;
        if(startOpen){int ids[START_N],n=start_filter(ids);int k=start_cell_at(mx,my,n);if(k!=startHov){startHov=k;refresh=1;}}
        if(rclicked && !clicked){
            // Taskbar right-click: on the taskbar or the dock, open the menu.
            int bx,by,bw;dock_metrics(&bx,&by,&bw);
            if(my>=by){
                menuX=mx;menuY=my;
                topmenu=1;topmenuAt=st.uptime;panel=0;powerMenu=0;refresh=1;rclick=0;
                old=m;continue;
            }
        }
        if(clicked || rclicked){
            rclick=rclicked && !clicked;
            if(startOpen){
                if(!rclick)start_click(mx,my);
                else close_start();
                rclick=0;
            }else if(start_hover(mx,my)){
                open_start();refresh=1;rclick=0;
            }else if(sliverHot){
                netmenu=volmenu=0;toggle_desktop();refresh=1;
            }else if(my>=status_y() && netHot){
                netmenu=!netmenu;volmenu=0;if(netmenu)netmenuAt=st.uptime;refresh=1;
            }else if(my>=status_y() && volHot){
                volmenu=!volmenu;netmenu=0;if(volmenu)volmenuAt=st.uptime;refresh=1;
            }else if(my>=status_y() && statusHot){
                open_cc();refresh=1;
            }else click();
            rclick=0;
        }
        if(!(m&0x1000000) && drag){
            frameOwner=-1;refresh=1;
        }
        if(drag && win[drag].max)drag=0;
        if(drag && old!=m && win[drag].visible){
            Window *p=win+drag;
            int hi=work_bottom()-win_h(p);if(hi<0)hi=0;
            int nx=clamp(mx-dx,0,sw-win_w(p)),ny=clamp(my-dy,0,hi);
            if(nx!=p->x || ny!=p->y){
                // Rebuild the union of the old and new window boxes (including
                // shadow falloff) plus both cursor footprints.
                dam_add(p->x-SHADOW_R-2,p->y-SHADOW_R-2,
                        p->x+win_w(p)+SHADOW_R+2,p->y+win_h(p)+SHADOW_R+SHADOW_Y+2);
                dam_add(nx-SHADOW_R-2,ny-SHADOW_R-2,
                        nx+win_w(p)+SHADOW_R+2,ny+win_h(p)+SHADOW_R+SHADOW_Y+2);
                dam_add(px-4,py-4,px+32,py+36);
                dam_add(mx-4,my-4,mx+32,my+36);
                p->x=nx;p->y=ny;refresh=1;
            }
        }
        if(!(m&0x1000000))drag=0;
        if(refresh){
            // Window open/minimise/close animations repaint only the swept
            // rectangle of the animated window instead of the whole desktop.
            // Use the last rendered bounds, since a slow frame can skip ticks.
            static int oldAnim,ax,ay,bx,by;
            int full=locked || viewer || askFor || msgOpen || powerMenu || swActive;
            if(full)dam_clear();
            int active=0;
            if(!full && !drag && !startOpen && !panel && !topmenu && !netmenu && !volmenu && hover<0 && !toast_on()){
                active=order[ORDER_N-1];
                if(!animKind[active])active=0;
                for(int k=0;k<ORDER_N-1 && active;k++)if(animKind[order[k]])active=0;
            }
            if(active){
                if(oldAnim==active){
                    dam_add(ax,ay,bx,by);
                    anim_rect(active,st.uptime-anim[active],&ax,&ay,&bx,&by);
                    if(damOn)dam_add(ax,ay,bx,by);
                }else{
                    // First frame of a new animation: rebuild the whole desktop
                    // once so any just-dismissed flyout underneath cannot remain.
                    dam_clear();
                    anim_rect(active,st.uptime-anim[active],&ax,&ay,&bx,&by);
                }
                oldAnim=active;
            }else oldAnim=0;
            // Flyouts slide/fade above the desktop: recompose only their
            // footprint (with shadow margin) from BACK + windows first.
            if(startOpen){
                int x,y,w,h;start_metrics(&x,&y,&w,&h);
                dam_add(x-32,y-24,x+w+32,y+h+40);
            }
            if(panel)dam_add(cc_px()-32,cc_py()-20,cc_px()+cc_pw()+32,cc_py()+cc_ph()+36);
            if(topmenu){int x,y,w,h;menu_metrics(&x,&y,&w,&h);dam_add(x-32,y-24,x+w+32,y+h+36);}
            if(netmenu){int x,y,w,h;netmenu_metrics(&x,&y,&w,&h);dam_add(x-32,y-24,x+w+32,y+h+36);}
            if(toast_on())dam_add(sw-380,dock_top_y()-64-40,sw,sh);
            if(damOn && old!=m){
                dam_add(px-4,py-4,px+32,py+36);
                dam_add(mx-4,my-4,mx+32,my+36);
            }
            render();cursor(1);
            show(0,0,sw,sh);
            dam_clear();refresh=0;
        }
        else if(old!=m){cursor(1);show_cursor(px,py);show_cursor(mx,my);}
        old=m;call(WAIT,0);
    }
}
