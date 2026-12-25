// Dwm.exe — the system render process (compositor). It is the only task with
// direct display access: it composites every application window, draws the
// system border (or honours STYLE_BORDERLESS), the dock, flyouts and pointer.
// The desktop shell only paints the wallpaper and taskbar into BACK.
#include "ui.h"
typedef struct { int x,y,w,h,visible; unsigned seen; } Window;
typedef struct { char text[64]; } Notif;
static Window win[11];
static int rclick;
static Stats st;
static unsigned recovered,notice;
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
static const int order0[]={1,2,3,5,6,7,10};
static int order[7]={1,2,3,5,6,7,10};
static const char *titles[]={"桌面","活动监视器","便笺","文件管理器","切换壁纸","设置","工具","文件查看器","桌面","测试","终端"};
static int dock[]={3,1,2,5,6,10,4};
static int lift[7];
enum { ANIM_NONE=0, ANIM_OPEN, ANIM_MIN, ANIM_CLOSE };
static const unsigned animDur[]={0,22,20,16};
static unsigned animKind[11],anim[11];
static u32 frame[TW*(TH+46)];
// Which window currently owns the shared frame buffer and its content hash.
static int frameOwner=-1;
static unsigned frameSig[11];
static Notif notifs[4];
static int notifCount;
static int panel,powerMenu,locked,viewer,viewerSlot,askFor,startOpen,startHov=-1,startClose,startPw;
// System error dialog for a module image the kernel could not load.
static int errOpen,errPid,errCode;
static unsigned errSeq;
static char errPath[72];
// Dialog position while it is open (top-left, screen pixels) and title-bar drag state.
static int errX,errY,errDrag,errGx,errGy;
static unsigned startAt;
static char startQuery[20];
static int shotNewest=-1,shotCount,shotW[2],shotH[2];
static Clock clk;
static unsigned lastClk;
static int clkOk;
static const unsigned modes[4][2]={{1024,768},{1152,720},{1280,720},{1280,800}};
static const char *wdname[]={"日","一","二","三","四","五","六"};
static int app_icon(int i){return i==7?5:i==6?9:i==5?8:i;}
static void open_window(int);
// Canvas blits honour the dirty-rectangle clip; other targets copy as-is.
static void blit(u32 *to,const u32 *from,unsigned n){
    if(!clipOn || to<clipBase || to>=clipBase+(unsigned)(clipW*clipH)){
        asm volatile("rep movsl":"+D"(to),"+S"(from),"+c"(n)::"memory");return;
    }
    while(n){
        int off=(int)(to-clipBase),x=off%clipW,y=off/clipW;
        unsigned row=(unsigned)(clipW-x);if(row>n)row=n;
        if(y>=clipY0 && y<clipY1){
            int a=x<clipX0?clipX0-x:0,b=(int)(x+row)>clipX1?clipX1-x:(int)row;
            if(b>a){
                u32 *p=to+a;const u32 *q=from+a;unsigned c=(unsigned)(b-a);
                asm volatile("rep movsl":"+D"(p),"+S"(q),"+c"(c)::"memory");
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
static void dock_metrics(int *bx,int *by,int *bw){
    *bw=8*50;
    *bx=(sw-*bw)/2;
    *by=sh-52;
}
// Dock slots: Start button followed by seven applications.
static int dock_slot_x(int slot){
    int bx,by,bw;dock_metrics(&bx,&by,&bw);
    return bx+1+slot*50;
}
static int dock_icon_x(int i){return dock_slot_x(i+1);}
static int dock_start_x(void){return dock_slot_x(0);}
static void dock_center(int id,int *cx,int *cy){
    int bx,by,bw;dock_metrics(&bx,&by,&bw);
    for(int i=0;i<7;i++)if(dock[i]==id){*cx=dock_icon_x(i)+24;*cy=by+26;return;}
    *cx=sw/2;*cy=sh-48;
}
// Windows 11 style bottom-right tray: network line icon, then the clock. The
// control centre and power menu moved to the taskbar right-click menu.
static int statusHot,netHot;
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
// Top-right tray: network glyph + clock. Control centre / power are now on the
// taskbar right-click menu.
// Tray layout: clock right-aligned at sw-20 (width 36), network glyph sits
// directly to its left with a 4px gap.
static void status_net_rect(int *x,int *w){
    *w=44;
    *x=sw-20-36-4-*w;
}
static int status_net_rect_x(void){int x,w;status_net_rect(&x,&w);return x;}
// Network flyout opened by clicking the network icon in the tray.
static int netmenu;
static void netmenu_metrics(int *x,int *y,int *w,int *h){
    *w=268;*h=172;
    int nx,nw;status_net_rect(&nx,&nw);
    *x=clamp(nx+24-*w/2,6,sw-*w-6);
    *y=sh-62-*h;
}
static void render_netmenu(void){
    int x,y,w,h;netmenu_metrics(&x,&y,&w,&h);
    box(x-3,y-3,w+6,h+6,16,0xc9d5ea);
    box(x,y,w,h,12,WHITE);
    label(x+18,y+16,"网络",INK,1);
    box(x+18,y+46,w-36,1,0,LINE);
    const char *nm=st.netName[0]?st.netName:"未检测到网卡";
    label(x+18,y+58,nm,INK,0);
    if(!st.netPresent){
        label(x+18,y+86,"无网络设备",DIM,0);
        return;
    }
    if(st.netLink){
        box(x+18,y+88,7,7,3,GREEN);
        char sp[40];int n=sapp(sp,0,"已连接 ");
        n=appnum(sp,n,st.netSpeed?st.netSpeed:0);sapp(sp,n," Mbps");
        label(x+32,y+84,sp,INK,0);
        label(x+18,y+114,"IPv4  10.0.2.15",DIM,0);
        label(x+18,y+140,st.netTimeOk?"互联网时间已同步":"未同步互联网时间",st.netTimeOk?GREEN:DIM,0);
    }else{
        box(x+18,y+88,7,7,3,0xc32943);
        label(x+32,y+84,"未连接",0xc32943,0);
        label(x+18,y+114,"请检查网线或交换机",DIM,0);
    }
}
static void render_status(void){
    // The shell paints the taskbar; the compositor only draws tray hover.
    char tb[16];clock_text(tb,0);
    int tw=text_w(tb,14,8)-4;
    int tx=sw-20-tw;
    int nx,nw;status_net_rect(&nx,&nw);
    int h=statusHot=hit(mx,my,tx-4,sh-39,tw+12,26);
    if(h)box(tx,sh-10,tw,2,1,BLUE);
    int nh=netHot=hit(mx,my,nx,sh-39,nw,26);
    if(nh)box(nx+10,sh-10,24,2,1,BLUE);
}
static void cursor(int draw){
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
static void scaled_window(int x,int y,int dw,int dh,int alpha,int swin,int hwin){
    if(dw<4 || dh<4 || alpha<=0)return;
    int r=9*dh/hwin;if(r<3)r=3;if(r>16)r=16;
    int vx0=x,vy0=y,vx1=x+dw,vy1=y+dh;
    if(clipOn && canvas==clipBase){
        if(vx0<clipX0)vx0=clipX0;if(vy0<clipY0)vy0=clipY0;
        if(vx1>clipX1)vx1=clipX1;if(vy1>clipY1)vy1=clipY1;
    }
    if(vx0<0)vx0=0;if(vy0<0)vy0=0;if(vx1>sw)vx1=sw;if(vy1>sh)vy1=sh;
    if(vx0>=vx1 || vy0>=vy1)return;
    int i0=vx0-x,i1=vx1-x;
    for(int j=vy0-y;j<vy1-y;j++){
        int yy=y+j;
        int dyMin=j<dh/2?j:dh-1-j;
        int sy=j*hwin/dh;
        const u32 *row=frame+sy*swin;
        // Opaque straight interior row: full-speed copy, no per-pixel blend.
        if(dyMin>=r && alpha>=256){
            u32 *dst=canvas+yy*sw+x;
            if(dw==swin){
                const u32 *src=row+i0;u32 *q=dst+i0;unsigned c=(unsigned)(i1-i0);
                asm volatile("rep movsl":"+D"(q),"+S"(src),"+c"(c)::"memory");
            }else for(int i=i0;i<i1;i++)dst[i]=row[i*swin/dw];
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
            int sx=i*swin/dw;
            u32 c=row[sx];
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
static int win_w(Window *p){return scaled(p->w);}
// The Terminal (slot 10) has no system title bar: its tab strip lives in its
// own surface and is painted by the app itself.
static int chrome_h(Window *p){return (p-win)==10?0:46;}
static int win_h(Window *p){return scaled(p->h+chrome_h(p));}
static int title_control(Window *p,int x,int y){
    int w=win_w(p),h=win_h(p);
    x-=p->x;y-=p->y;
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
    int x0=p->x,x1=x0+win_w(p)-1,y0=p->y,y1=y0+win_h(p)-1;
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
static void draw_window(int i,Window *cover){
    Window *p=win+i;
    unsigned kind=animKind[i];
    if(!p->visible && !kind)return;
    // Dirty-rectangle clip: a window that does not intersect the damaged
    // rectangle is skipped entirely (no surface copy, no mica, no shadow).
    if(clipOn && canvas==clipBase && !kind){
        int x0=p->x-52,y0=p->y-52,x1=p->x+win_w(p)+52,y1=p->y+win_h(p)+52;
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
        const u32 *src=i==5?(const void*)SETBUF:i==6?(const void*)TOOLSBUF:i==7?(const void*)VIEWBUF:i==10?(const void*)TERMBUF:(const void*)(TM+(i-1)*SIZE);
        if(i==10){
            // Terminal draws its own tab strip and its own controls: the whole
            // surface is the window, no system title bar on top.
            blit(frame,src,p->w*p->h);
        }else{
        blit(frame+46*w,src,p->w*p->h);
        if(fused && i!=5)box(0,0,w,46,0,fused);
        else mica_frame(p,i,light,fused);
        u32 ink=INK;
        icon(16,11,app_icon(i),24);
        label(49,11,titles[i],ink,1);
        if(!kind && light && control){
            int close=control==2;
            box(w-(close?46:88),7,34,32,9,close?0xffe4e8:0xe4e9f1);
        }
        box(w-77,23,12,1,0,ink);
        for(int j=-5;j<=5;j++){
            dot(w-29+j,23+j,ink);dot(w-29+j,23-j,ink);
        }
        if((fused && i!=5) || i==7)box(0,45,w,1,0,LINE);
        }
    }
    // A cached frame lives on `pixels == frame`; restore the canvas target.
    target(canvas,sw,sh);
    int srcW=w,srcH=h;
    w=win_w(p);h=win_h(p);
    if(!kind){
        int x=p->x,y=p->y,r=scaled(9);
        if(w!=srcW || h!=srcH)
            for(int a=0;a<w;a++)sampleX[a]=sample_at(a,srcW,w);
        // Drop shadow: only the band around the window is blended. The
        // interior is skipped (it is overwritten by the opaque frame copy),
        // which cuts shadow work from the whole box to its perimeter.
        for(int b=-14;b<h+26;b++){
            int yy=y+b;
            if(yy<0 || yy>=sh)continue;
            int dy=b<h/2?b:h-1-b;
            int sy=clamp(b-7,r,h-1-r)-(b-7);
            int spans[2][2],ns=0;
            if(dy<0){spans[ns][0]=-20;spans[ns][1]=w+20;ns=1;}
            else if(dy<r){
                spans[0][0]=-20;spans[0][1]=r;
                spans[1][0]=w-r;spans[1][1]=w+20;ns=2;
            }else{
                spans[0][0]=-20;spans[0][1]=0;
                spans[1][0]=w;spans[1][1]=w+20;ns=2;
            }
            for(int s=0;s<ns;s++){
                int a0=spans[s][0],a1=spans[s][1];
                for(int a=a0;a<a1;a++){
                    int sx=clamp(a,r,w-r-1)-a;
                    int weight=clamp(1120-sx*sx-sy*sy,0,1120);
                    if(weight)blend(x+a,yy,0x0f173b,weight*weight/18000);
                }
            }
            if(dy<0)continue;
            // A stationary foreground window is opaque inside its corner radius.
            if(cover && x>=cover->x && x+w<=cover->x+win_w(cover) &&
               yy>=cover->y+scaled(9) && yy<cover->y+win_h(cover)-scaled(9))continue;
            u32 *dst=canvas+yy*sw+x;
            const u32 *row=window_row(b,w,h,srcW,srcH);
            int edge=dy<r?r:0;
            for(int a=0;a<edge;a++){
                int k=coverage(a,dy,r);
                dst[a]=mix(dst[a],row[a],k);
                dst[w-1-a]=mix(dst[w-1-a],row[w-1-a],k);
            }
            blit(dst+edge,row+edge,w-2*edge);
        }
        return;
    }
    unsigned dur=animDur[kind];
    unsigned tt=st.uptime-anim[i];if(tt>dur)tt=dur;
    int cx,cy;dock_center(i,&cx,&cy);
    int wc=p->x+w/2,hc=p->y+h/2;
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
    int cx,cy;dock_center(i,&cx,&cy);
    int wc=p->x+w/2,hc=p->y+h/2;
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
    int m=6;
    *x0=ccx-dw/2-m;*y0=ccy-dh/2+dyOff-m;*x1=ccx-dw/2+dw+m;*y1=ccy-dh/2+dyOff+dh+m;
}
static int dock_hover(int x,int y){
    int bx,by,bw;dock_metrics(&bx,&by,&bw);
    if(!hit(x,y,bx+50,by,350,52))return -1;
    return (x-bx)/50-1;
}
static int start_hover(int x,int y){
    int sx=dock_start_x();
    int bx,by,bw;dock_metrics(&bx,&by,&bw);
    return hit(x,y,sx,by+4,48,44);
}
static void render_desktop(void){
    target(canvas,sw,sh);
    blit(canvas,back,sw*sh);
    render_status();
    Window *cover=0;
    for(int k=6;k>=0;k--){
        int id=order[k];
        if(win[id].visible && !animKind[id]){cover=win+id;break;}
    }
    for(int i=0;i<7;i++)draw_window(order[i],win+order[i]==cover?0:cover);
    int bx,by,bw;dock_metrics(&bx,&by,&bw);
    for(int i=0;i<7;i++){
        int x=dock_icon_x(i),id=dock[i];
        int running=id!=4 && win[id].visible;
        if(hover==i || (running && focus==id))box(x+2,by+5,44,42,6,mix(canvas[(by+6)*sw+x+4],WHITE,hover==i?200:156));
        icon(x+6,by+8,id==6?9:id==5?8:id,36);
        if(running){
            int w=focus==id?16:6;
            box(x+24-w/2,by+44,w,3,1,focus==id?BLUE:0x838c96);
        }
    }
    int sx=dock_start_x();
    if(startOpen || start_hover(mx,my))box(sx+2,by+5,44,42,5,WHITE);
    icon(sx+6,by+8,0,36);
    if(hover>=0 && lift[hover]>=6){
        int x=dock_icon_x(hover),id=dock[hover];
        int w=id==2?54:id==4?84:id==5?66:id==6?54:id==10?42:98;
        int tx=x+24-w/2;
        if(tx<6)tx=6;
        if(tx+w>sw-6)tx=sw-6-w;
        box(tx,by-44,w,33,11,0x17233b);
        label(tx+13,by-39,titles[id],WHITE,0);
    }
    if(notice && st.uptime<notice){
        box(sw-320,55,298,48,12,0xe9f6ff);
        label(sw-302,68,"Beacon 已重新启动",INK,0);
        label(sw-158,68,titles[st.lastRecovery],BLUE,0);
    }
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
        box(x,y,tw,th,13,0xf4f7fd);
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
    for(int i=0;i<sw*sh;i++)canvas[i]=mix(canvas[i],0x0b1022,132);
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
    for(int i=0;i<sw*sh;i++)canvas[i]=mix(canvas[i],0x0f173b,120);
    int w=468,h=232;
    int x=(sw-w)/2,y=(sh-h)/2;
    box(x-2,y-2,w+4,h+4,26,0xdfe6f2);
    box(x,y,w,h,24,WHITE);
    // Warning icon: circle with a centred exclamation mark.
    int cx=x+30,cy=y+30;
    box(cx,cy,40,40,20,0xfde8ec);
    box(cx+18,cy+10,4,11,2,0xc32943);
    box(cx+18,cy+25,4,4,2,0xc32943);
    char t[64];int n=sapp(t,0,titles[askFor]);sapp(t,n," 未响应");
    label(x+84,y+37,t,INK,2);
    label(x+30,y+98,"该应用没有响应。你可以立即重新启动它，",DIM,0);
    label(x+30,y+122,"或者关闭程序。",DIM,0);
    int bw=132,bh=44,by=y+h-68;
    int bx2=x+w-30-bw,bx1=bx2-bw-12;
    box(bx1,by,bw,bh,12,0xeef2fa);
    int tw=text_w("关闭程序",16,8);
    label(bx1+(bw-tw)/2,by+12,"关闭程序",INK,1);
    box(bx2,by,bw,bh,12,BLUE);
    tw=text_w("重新启动",16,8);
    label(bx2+(bw-tw)/2,by+12,"重新启动",WHITE,1);
}
#define ERR_W 600
#define ERR_H 236
static void err_place(void){
    errX=(sw-ERR_W)/2;errY=(sh-ERR_H)/2;
}
static void render_errdlg(void){
    int x=errX,y=errY;
    // Windows-style modal dialog: soft border, title bar, body, button bar.
    box(x-1,y-1,ERR_W+2,ERR_H+2,9,0xb9c3d2);
    box(x,y,ERR_W,ERR_H,8,WHITE);
    box(x,y,ERR_W,46,8,0xf3f6fb);
    box(x,y+30,ERR_W,16,0,0xf3f6fb);
    box(x,y+46,ERR_W,1,0,0xe2e6ec);
    {
        // Path as the title, clipped so it never runs under the close box.
        char t[64];int n=0;
        int lim=58;
        while(errPath[n] && n<lim){t[n]=errPath[n];n++;}
        if(errPath[n]){
            if(n>3)n-=3;
            t[n++]='.';t[n++]='.';t[n++]='.';
        }
        t[n]=0;
        label(x+18,y+14,t,INK,0);
    }
    // Close button: a cross drawn like the window chrome close glyph.
    if(hit(mx,my,x+ERR_W-42,y+6,36,34))box(x+ERR_W-42,y+6,36,34,6,0xe3e9f1);
    for(int j=-5;j<=5;j++){
        dot(x+ERR_W-29+j,y+23+j,INK);dot(x+ERR_W-29+j,y+23-j,INK);
    }
    // Error badge: red circle with a white cross.
    int bx=x+36,by=y+78;
    box(bx,by,44,44,22,0xd93025);
    for(int k=-2;k<=2;k++){
        line(bx+13+k,by+13,bx+31+k,by+31,WHITE);
        line(bx+31+k,by+13,bx+13+k,by+31,WHITE);
    }
    // Message text, wrapped to the dialog width.
    char m[200];int mn=0;
    for(int i=0;errPath[i] && mn<120;i++)m[mn++]=errPath[i];
    // 1 = the file is gone, 2 = the image is not a valid Win32 module.
    mn=sapp(m,mn,errCode==1?" 找不到该项目。它可能已被移动、重命名或删除。":" 不是有效的 Win32 应用程序。");
    m[mn]=0;
    int tx=bx+62,ty=by+12,maxw=ERR_W-(tx-x)-26;
    int i=0;
    while(m[i] && ty<y+ERR_H-78){
        int k=0;
        while(m[i+k]){
            u8 c=(u8)m[i+k];
            int step=c>=0xf0?4:c>=0xe0?3:c>=0xc0?2:1;
            if(k+(c>=0x80?14:8)>maxw)break;
            k+=step;
        }
        if(k<=0)k=1;
        char ln[160];int p=0;
        for(int j=0;j<k && p<157;j++)ln[p++]=m[i+j];
        ln[p]=0;
        label(tx,ty,ln,INK,0);
        i+=k;ty+=28;
    }
    // Button bar with a single focused OK button.
    box(x+1,y+ERR_H-64,ERR_W-2,1,0,0xe5e8ee);
    int bw=92,bh=36,ox=x+ERR_W-24-bw,oy=y+ERR_H-54;
    box(ox,oy,bw,bh,6,0x0067c0);
    box(ox+1,oy+1,bw-2,bh-2,5,WHITE);
    int tw=text_w("确定",16,8);
    label(ox+(bw-tw)/2,oy+9,"确定",INK,1);
}
static void err_close(void){
    if(!errOpen)return;
    call(LOADERACK,errSeq);
    errOpen=0;refresh=1;
}
static void err_click(int x,int y){
    if(hit(x,y,errX+ERR_W-24-92,errY+ERR_H-54,92,36)){err_close();return;}
    if(hit(x,y,errX+ERR_W-42,errY+6,36,34)){err_close();return;}
    // Press on the title bar starts a drag; move/release handled in the modal loop.
    if(hit(x,y,errX,errY,ERR_W-44,46)){
        errDrag=1;errGx=x-errX;errGy=y-errY;
    }
}
static void ask_click(int x,int y){
    int w=468,h=232,bw=132,bh=44;
    int cx=(sw-w)/2,cy=(sh-h)/2,by=cy+h-68;
    int bx2=cx+w-30-bw,bx1=bx2-bw-12;
    int choice=-1;
    if(hit(x,y,bx1,by,bw,bh))choice=0;
    else if(hit(x,y,bx2,by,bw,bh))choice=1;
    if(choice<0)return;
    int pid=askFor;askFor=0;
    call(DECIDE,(choice<<8)|pid);
    call(QUERY,(u32)&st);
    refresh=1;
}
// Start menu: search, pinned apps and a power button with a submenu.
static const int startApps[]={1,2,3,5,6,7,10};
static const char *startKeys[]={"pulse","memo","atlas","settings","tools","viewer","terminal"};
#define START_N 7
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
static int start_filter(int *out){
    int n=0;
    for(int k=0;k<START_N;k++)if(start_match(startQuery,k))out[n++]=startApps[k];
    return n;
}
static void start_metrics(int *x,int *y,int *w,int *h){
    *w=SM_W;*h=SM_H;
    *x=(sw-*w)/2;
    if(*x<12)*x=12;
    if(*x+*w>sw-12)*x=sw-12-*w;
    *y=sh-52-*h-10;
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
    // Header: brand glyph and search field.
    icon(22,18,0,36);
    box(68,16,w-88,40,6,WHITE);
    box(70,54,w-92,2,1,BLUE);
    int qn=0;while(startQuery[qn])qn++;
    if(qn)label(84,25,startQuery,INK,0);
    else label(84,25,"搜索应用",DIM,0);
    if(qn && (st.uptime/50)%2)box(84+text_w(startQuery,14,8)+1,25,2,18,0,BLUE);
    // Pinned apps section.
    int ids[START_N],n=start_filter(ids);
    label(24,76,qn?"搜索结果":"已固定",INK,1);
    box(20,98,w-40,1,0,LINE);
    if(!n)label(180,220,"没有匹配的应用",DIM,1);
    int cw=start_cell_w();
    for(int k=0;k<n && k<START_N;k++){
        int lx=20+(k%3)*cw,ly=108+(k/3)*100;
        if(k==startHov)box(lx+4,ly,cw-8,88,14,0xe6efff);
        icon(lx+cw/2-24,ly+8,app_icon(ids[k]),48);
        int tw=text_w(titles[ids[k]],14,8);
        label(lx+(cw-tw)/2,ly+62,titles[ids[k]],k==startHov?BLUE:INK,0);
    }
    box(20,h-52,w-40,1,0,LINE);
    label(24,h-36,"Statky OS",DIM,0);
    // Single power button; its submenu opens upward on click. The glyph is the
    // Lucide power icon rasterized into build/icons.bin (id 15).
    box(w-64,h-60,44,34,10,startPw?0xe2e8f5:0xf1f5fc);
    lib_icon(w-54,h-53,IL_SHUTDOWN,24,INK);
    if(startPw){
        int px,py;start_pw_box(&px,&py);
        int x,y,pw,ph;start_metrics(&x,&y,&pw,&ph);
        int lx=px-x,ly=py-y;
        box(lx-1,ly-1,126,124,14,0xc9d5ea);
        box(lx,ly,124,122,12,WHITE);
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
}
static void render_menu(void){
    int x,y,w,h;menu_metrics(&x,&y,&w,&h);
    box(x-3,y-3,w+6,h+6,16,0xc9d5ea);
    box(x,y,w,h,12,WHITE);
    for(int k=0;k<MENU_N;k++){
        int iy=y+6+k*MENU_ITEM_H;
        int on=hit(mx,my,x+4,iy,w-8,MENU_ITEM_H-2);
        if(on)box(x+4,iy,w-8,MENU_ITEM_H-2,8,k==1?0xfde8ec:0xe6efff);
        label(x+18,iy+10,menuItems[k],k==1?0xc32943:INK,0);
    }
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
static void render(void){
    if(damOn)clip_to(canvas,damX0,damY0,damX1,damY1,sw,sh);
    if(viewer){render_viewer();if(damOn)set_clip(canvas,0,0,0,0,0);return;}
    if(locked){render_lock();if(damOn)set_clip(canvas,0,0,0,0,0);return;}
    render_desktop();
    if(startOpen)render_start_anim();
    if(panel)render_cc();
    if(powerMenu)render_power();
    if(topmenu)render_menu();
    if(netmenu)render_netmenu();
    if(askFor)render_ask();
    if(errOpen)render_errdlg();
    if(damOn)set_clip(canvas,0,0,0,0,0);
}
static void finish_focus(int except){
    focus=0;
    for(int k=6;k>=0;k--){
        int id=order[k];
        if(id!=except && win[id].visible){focus=id;break;}
    }
}
static void open_window(int i){
    if(!st.proc[i].alive){
        if(call(CONTROL,ACTION(i,START)))return;
        call(QUERY,(u32)&st);
    }
    if(!win[i].visible){
        animKind[i]=ANIM_OPEN;anim[i]=st.uptime;win[i].visible=1;
    }
    int n=0;
    for(int k=0;k<7;k++)if(order[k]!=i)order[n++]=order[k];
    order[6]=i;
    focus=i;refresh=1;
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
    animKind[i]=ANIM_CLOSE;anim[i]=st.uptime;p->visible=0;
    if(drag==i)drag=0;
    finish_focus(i);refresh=1;
}
static void click(void){
    if(hover>=0){
        int id=dock[hover];
        if(id==4){theme^=1;refresh=1;}
        else if(win[id].visible && focus==id && animKind[id]==ANIM_NONE)minimize_window(id);
        else open_window(id);
        return;
    }
    for(int n=6;n>=0;n--){
        int i=order[n];
        Window *p=win+i;
        int x=mx-p->x,y=my-p->y;
        if(!p->visible || animKind[i]!=ANIM_NONE || !hit(x,y,0,0,win_w(p),win_h(p)))continue;
        int ch=chrome_h(p);
        x=x*p->w/win_w(p);y=y*(p->h+ch)/win_h(p);
        open_window(i);
        if(i==10 && y<38){
            // The Terminal's tab strip is its title bar: drag, minimise, close.
            if(x>=p->w-50)close_window(i);
            else if(x>=p->w-92)minimize_window(i);
            else{drag=i;dx=mx-p->x;dy=my-p->y;}
        }else if(y<ch){
            if(x>=p->w-50)close_window(i);
            else if(x>=p->w-92)minimize_window(i);
            else{drag=i;dx=mx-p->x;dy=my-p->y;}
        }else if(i!=2)call(POST,(rclick?RIGHT:0)|CLICK|(i<<28)|x|((y-ch)<<12));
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
    for(int i=1;i<=10;i++){
        if(i==4 || i==8 || i==9)continue;
        Window *p=win+i;
        int prevW=(p->w*oldScale+512)/1024;
        int prevH=((p->h+chrome_h(p))*oldScale+512)/1024;
        p->x=remap_axis(p->x,oldW-prevW,sw-win_w(p));
        p->y=remap_axis(p->y,oldH-54-prevH,sh-54-win_h(p));
    }
    drag=0;
}
static int next_focus(int f){
    static const int cyc[]={3,2,1,5,6,10};
    for(int i=0;i<6;i++)if(cyc[i]==f)return cyc[(i+1)%6];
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
    for(int i=1;i<11;i++){if(i==4||i==8||i==9)continue;h=h*31+(unsigned)win[i].x;h=h*31+(unsigned)win[i].y;h=h*31+(unsigned)win[i].visible;}
    return h;
}
static void save_wm(void){
    unsigned h=wm_hash();
    if(h==wmSeen)return;
    wmSeen=h;
    for(int i=0;i<11;i++){wm.x[i]=0;wm.y[i]=0;wm.visible[i]=0;}
    for(int i=1;i<11;i++){if(i==4||i==8||i==9)continue;wm.x[i]=(unsigned)win[i].x;wm.y[i]=(unsigned)win[i].y;wm.visible[i]=(unsigned)win[i].visible;}
    wm.focus=(unsigned)focus;wm.theme=(unsigned)theme;wm.init=1;
    call(WINMOVE,(u32)&wm);
}
void app(void){
    call(QUERY,(u32)&st);
    sw=st.screenW?st.screenW:WIDTH;sh=st.screenH?st.screenH:HEIGHT;
    target(canvas,sw,sh);
    win[1]=(Window){(WIDTH-TW)/2,79,TW,TH,0,0};
    win[2]=(Window){WIDTH-NW-95,(HEIGHT-NH)/2-9,NW,NH,0,0};
    win[3]=(Window){(WIDTH-FW)/2,78,FW,FH,1,0};
    win[5]=(Window){(WIDTH-SW)/2,85,SW,SH,0,0};
    win[6]=(Window){(WIDTH-CW)/2,(HEIGHT-CH)/2,CW,CH,0,0};
    win[7]=(Window){(WIDTH-VW)/2,(HEIGHT-VH)/2,VW,VH,0,0};
    win[10]=(Window){(WIDTH-TW)/2,(HEIGHT-TH)/2-14,TW,TH,0,0};
    for(int i=0;i<7;i++)order[i]=order0[i];
    focus=3;hover=-1;
    if(st.wm.init){
        // Restored after the system restarted this render process.
        theme=st.wm.theme&1;
        for(int i=1;i<11;i++){if(i==4||i==8||i==9)continue;win[i].x=(int)st.wm.x[i];win[i].y=(int)st.wm.y[i];win[i].visible=(int)st.wm.visible[i];}
        if((st.wm.focus>=1 && st.wm.focus<=7) || st.wm.focus==10)focus=(int)st.wm.focus;
        for(int i=0;i<7;i++)if(order[i]==focus){for(int k=i;k<6;k++)order[k]=order[k+1];order[6]=focus;}
    }else{
        animKind[3]=ANIM_OPEN;anim[3]=st.uptime;
    }
    if(st.wm.init)layout_windows(sw,sh,scale_for(sw,sh));
    else layout_windows(WIDTH,HEIGHT,1024);
    wmSeen=0;save_wm();
    unsigned old=0,sec=~0u,desktopSeen=~0u;
    refresh=1;
    for(;;){
        call(QUERY,(u32)&st);
        save_wm();
        if(desktopSeen!=st.proc[8].updates){desktopSeen=st.proc[8].updates;refresh=1;}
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
            refresh=1;
        }
        if(st.recoveries!=recovered){
            recovered=st.recoveries;notice=st.uptime+400;
            char nb[64];int n=sapp(nb,0,"Beacon 已重新启动 ");
            sapp(nb,n,titles[st.lastRecovery]);
            push_notif(nb);
            refresh=1;
        }
        if(notice && st.uptime>=notice){notice=0;refresh=1;}
        for(int i=1;i<=10;i++){
            if(i==4 || i==8 || i==9)continue;
            if(animKind[i]){
                if(st.uptime-anim[i]>=animDur[animKind[i]])animKind[i]=ANIM_NONE;
                refresh=1;
            }
            if(!st.proc[i].alive && (win[i].visible || animKind[i]==ANIM_OPEN)){
                close_window(i);
            }
        }
        if(st.loadErrSeq && st.loadErrSeq!=errSeq && st.loadErrPid){
            errSeq=st.loadErrSeq;errPid=(int)st.loadErrPid;errOpen=1;errDrag=0;err_place();
            errCode=(int)st.loadErrCode;
            int n=0;while(st.loadErrPath[n] && n<70){errPath[n]=st.loadErrPath[n];n++;}errPath[n]=0;
            refresh=1;
        }
        unsigned ask=st.ask & ~1u & ~(1u<<4);
        if(askFor && !(ask&(1u<<askFor))){askFor=0;refresh=1;}
        if(!askFor)for(int i=1;i<=10;i++){
            if(i!=4 && i!=8 && i!=9 && (ask&(1u<<i))){askFor=i;refresh=1;break;}
        }
        unsigned req=call(REQUEST,0);
        if(req && (req<=7 || req==10) && req!=4)open_window(req);
        for(int i=1;i<=10;i++){
            if(i==4 || i==8 || i==9)continue;
            if(win[i].visible && win[i].seen!=st.proc[i].updates)refresh=1;
            if(animKind[i])refresh=1;
            win[i].seen=st.proc[i].updates;
        }
        if(sec!=st.uptime/100){sec=st.uptime/100;refresh=1;}
        unsigned m=call(POINTER,0),key;
        int px=mx,py=my;
        if(m!=old && !refresh)cursor(0);
        mx=clamp(m&4095,0,sw-1);my=clamp((m>>12)&4095,0,sh-1);
        int clicked=(m&0x1000000) && !(old&0x1000000);
        int rclicked=(m&0x2000000) && !(old&0x2000000);
        // Mouse wheel: forward each notch to the focused scrollable app.
        if(focus==2 || focus==3 || focus==5 || focus==6 || focus==7 || focus==10){
            int wd=0;
            while((wd=call(WHEELDELTA,0))!=0){
                int n=wd>0?wd:-wd;if(n>8)n=8;
                // The driver reports wheel-down as positive, so flip it here:
                // a positive delta means the wheel went up (toward the top).
                for(int k=0;k<n;k++)call(POST,(focus<<28)|WHEEL|(wd<0?WHEEL_UP:0));
            }
        }
        while((key=call(KEY,0))){
            if(locked){locked=0;refresh=1;continue;}
            if(viewer){
                if(key==27||key==10)viewer=0;
                refresh=1;continue;
            }
            if(topmenu){if(key==27)topmenu=0;refresh=1;continue;}
            if(powerMenu){if(key==27)powerMenu=0;refresh=1;continue;}
            if(netmenu){if(key==27)netmenu=0;refresh=1;continue;}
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
            else if(focus==2 || focus==3 || focus==5 || focus==6 || focus==7 || focus==10)call(POST,(focus<<28)|key);
        }
        if(locked){
            if(clicked){locked=0;refresh=1;}
            if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
            old=m;call(WAIT,0);
            continue;
        }
        if(errOpen){
            if(clicked)err_click(mx,my);
            if(!(m&0x1000000))errDrag=0;
            if(errDrag && old!=m){
                int nx=mx-errGx,ny=my-errGy;
                if(nx<8)nx=8;if(ny<8)ny=8;
                if(nx>sw-ERR_W-8)nx=sw-ERR_W-8;
                if(ny>sh-ERR_H-8)ny=sh-ERR_H-8;
                if(nx!=errX || ny!=errY){errX=nx;errY=ny;refresh=1;}
            }
            while((key=call(KEY,0))){if(key==27 || key==10 || key==13)err_close();}
            if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
            old=m;call(WAIT,0);
            continue;
        }
        if(askFor){
            if(clicked)ask_click(mx,my);
            if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
            old=m;call(WAIT,0);
            continue;
        }
        if(viewer){
            if(clicked)viewer_action(mx,my);
            if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
            old=m;call(WAIT,0);
            continue;
        }
        if(topmenu){
            if(clicked){menu_click(mx,my);}
            else if(rclicked){topmenu=0;refresh=1;}
            if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
            old=m;call(WAIT,0);
            continue;
        }
        if(powerMenu){
            if(clicked)handle_power_click(mx,my);
            if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
            old=m;call(WAIT,0);
            continue;
        }
        if(netmenu){
            if(clicked){
                int x,y,w,h;netmenu_metrics(&x,&y,&w,&h);
                if(!hit(mx,my,x,y,w,h) || hit(mx,my,status_net_rect_x(),sh-39,44,26)){
                    netmenu=0;refresh=1;
                }
            }
            else if(rclicked){netmenu=0;refresh=1;}
            if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
            old=m;call(WAIT,0);
            continue;
        }
        if(panel){
            if(clicked){
                handle_panel_click(mx,my);
            }
            int hh=dock_hover(mx,my);
            if(hover!=hh){hover=hh;refresh=1;}
            for(int i=0;i<7;i++){
                int diff=(i==hover?7:0)-lift[i];
                if(diff){lift[i]+=clamp(diff,-2,2);refresh=1;}
            }
            if(panel&&!panelClose && st.uptime-panelAt<16)refresh=1;
            if(panel&&panelClose && st.uptime-panelAt<18)refresh=1;
            if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
            old=m;call(WAIT,0);
            continue;
        }
        int h=dock_hover(mx,my);
        if(hover!=h){hover=h;refresh=1;}
        if(start_hover(mx,my)!=start_hover(px,py))refresh=1;
        {
            char tb[16];clock_text(tb,0);int tw=text_w(tb,14,8)-4;
            int tx=sw-20-tw,nx,nw;status_net_rect(&nx,&nw);
            if(statusHot!=hit(mx,my,tx-4,sh-39,tw+12,26) || netHot!=hit(mx,my,nx,sh-39,nw,26))refresh=1;
        }
        for(int i=0;i<7;i++){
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
                topmenu=1;panel=0;powerMenu=0;refresh=1;rclick=0;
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
            }else if(my>=sh-52 && netHot){netmenu=!netmenu;refresh=1;}
            else click();
            rclick=0;
        }
        if(!(m&0x1000000))drag=0;
        if(drag && old!=m && win[drag].visible){
            Window *p=win+drag;
            int hi=sh-54-win_h(p);if(hi<0)hi=0;
            int nx=clamp(mx-dx,0,sw-win_w(p)),ny=clamp(my-dy,0,hi);
            if(nx!=p->x || ny!=p->y){
                if(!refresh){
                    // Damage only the old and new window boxes (with shadow
                    // margin) plus the old and new cursor.
                    // Shadow extent is 20px sideways and 26px below, so a
                    // 24px margin covers it without inflating the dirty rect.
                    int ww=win_w(p)+48,hh=win_h(p)+52;
                    dam_add(p->x-24,p->y-24,p->x+ww,p->y+hh);
                    dam_add(nx-24,ny-24,nx+ww,ny+hh);
                    dam_add(px-4,py-4,px+32,py+36);
                    dam_add(mx-4,my-4,mx+32,my+36);
                    refresh=1;
                }else dam_clear();
                p->x=nx;p->y=ny;
            }
        }
        if(refresh){
            // Window open/minimise/close animations repaint only the swept
            // rectangle of the animated window instead of the whole desktop.
            int plain=!drag && !startOpen && !panel && !powerMenu && !topmenu && !netmenu && !askFor && !viewer && !locked && hover<0;
            for(int k=0;k<7 && plain;k++)if(lift[k])plain=0;
            if(plain){
                int any=0;
                for(int i=1;i<=10;i++)if(animKind[i]){
                    unsigned dur=animDur[animKind[i]],tt=st.uptime-anim[i];if(tt>dur)tt=dur;
                    int a,b,c,e;
                    anim_rect(i,tt,&a,&b,&c,&e);dam_add(a,b,c,e);
                    if(tt>0){anim_rect(i,tt-1,&a,&b,&c,&e);dam_add(a,b,c,e);}
                    any=1;
                }
                if(any)dam_add(px-4,py-4,px+32,py+36);
            }
            render();cursor(1);
            show(0,0,sw,sh);
            dam_clear();refresh=0;
        }
        else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
        old=m;call(WAIT,0);
    }
}
