#include "ui.h"
typedef struct { int x,y,w,h,visible; unsigned seen; } Window;
typedef struct { char text[64]; } Notif;
static Window win[7];
static Stats st;
static unsigned recovered,notice;
static int focus,theme,drag,dx,dy,hover,refresh;
static int sw=WIDTH,sh=HEIGHT;
static u32 *const canvas=(void*)CANVAS;
static u32 *const wall=(void*)BACK;
static u32 saved[24*28];
static int mx,my;
static const int order0[]={1,2,3,5,6};
static int order[5]={1,2,3,5,6};
static const char *titles[]={"桌面","活动监视器","便笺","文件管理器","切换壁纸","设置","工具"};
static int dock[]={3,1,2,5,6,4};
static int lift[6];
enum { ANIM_NONE=0, ANIM_OPEN, ANIM_MIN, ANIM_CLOSE };
static const unsigned animDur[]={0,22,20,16};
static unsigned animKind[7],anim[7];
static u32 frame[TW*(TH+46)];
static Notif notifs[4];
static int notifCount;
static int panel,powerMenu,locked,viewer,viewerSlot;
static int shotNewest=-1,shotCount,shotW[2],shotH[2];
static Clock clk;
static unsigned lastClk;
static int clkOk;
static Config cfg;
static int launcher,swOpen;
static unsigned swTime,lastInput;
static char pinBuf[4];
static int pinLen,pinErr;
static int maxed[8],snapSide[8],clipPanel,clipNum;
static char clipText[5][80];
static int lastTitleWin;
static unsigned lastTitleClick;
static const int launcherApps[]={3,1,2,5,6};
static const unsigned modes[4][2]={{1024,768},{1152,720},{1280,720},{1280,800}};
static const char *wdname[]={"日","一","二","三","四","五","六"};
static int app_icon(int i){return i==6?9:i==5?8:i;}
static void read_cfg(void){cfg.cmd=0;call(CONFIG,(u32)&cfg);}
static void save_cfg(void){cfg.cmd=1;call(CONFIG,(u32)&cfg);}
static void blit(u32 *to,const u32 *from,unsigned n){
    asm volatile("rep movsl":"+D"(to),"+S"(from),"+c"(n)::"memory");
}
static void show(int x,int y,int w,int h){
    Rect r={x,y,clamp(w,0,sw-x),clamp(h,0,sh-y)};
    call(PRESENT,(u32)&r);
}
static int text_w(const char *s,int zh,int asc){
    int w=0;
    for(;*s;s++){u8 c=(u8)*s;if((c&0xc0)==0x80)continue;w+=c>=0x80?zh:asc;}
    return w;
}
static int slen(const char *s){int n=0;while(s[n])n++;return n;}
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
    n=appnum(out,n,y);n=sapp(out,n," 年 ");
    n=appnum(out,n,m);n=sapp(out,n," 月 ");
    n=appnum(out,n,d);n=sapp(out,n," 日  星期");
    sapp(out,n,wdname[weekday_of(y,m,d)]);
}
static void dock_metrics(int *bx,int *by,int *bw){
    *bw=5*73+48+36;
    *bx=(sw-*bw)/2;
    *by=sh-84;
}
static void dock_center(int id,int *cx,int *cy){
    int bx,by,bw;dock_metrics(&bx,&by,&bw);
    for(int i=0;i<6;i++)if(dock[i]==id){*cx=bx+18+i*73+24;*cy=by+10+24;return;}
    *cx=sw/2;*cy=sh-48;
}
static void topbar_buttons(int *ccx,int *pxx){
    *ccx=sw-198-78;
    *pxx=*ccx-8-48;
}
static void wallpaper(void){
    for(int x=0;x<sw;x++){
        int vx=x*WIDTH/sw,u=vx-870,v=vx-220;
        int a=108+u*u/1950,b=290*256-(vx-440)*(vx-440)*256/2000;
        int c=460*256-v*v*256/2360,d=470*256+(vx-1050)*(vx-1050)*256/3100;
        u32 top=mix(theme?0x267877:0x90b4fa,theme?0xcdf2c4:0xffdbca,x*256/sw);
        for(int y=0;y<sh;y++){
            int vy=y*HEIGHT/sh;
            u32 col=mix(top,theme?0xaee9cf:0xe9ddff,y*256/sh);
            int z=vy-a;
            if(z>0)col=mix(col,theme?0x72cac1:0xafabf8,clamp(z*3,0,240));
            z=vy*256-b;
            if(z>0)col=mix(col,mix(theme?0xc2f4d8:0xd5c8ff,theme?0x36a6a8:0x657de3,clamp(z/128+vx/12,0,256)),clamp(z,0,256));
            z=vy*256-c;
            if(z>0)col=mix(col,mix(theme?0x80ded2:0x879afa,theme?0x11627d:0x303ead,clamp(z/256+vx/7,0,256)),clamp(z,0,256));
            z=vy*256-d;
            if(z>0)col=mix(col,mix(theme?0x32b3ad:0x587cec,theme?0x12435e:0x252890,clamp(z/256+vx/8,0,256)),clamp(z,0,256));
            wall[y*sw+x]=col;
        }
    }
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
    int r=16*dh/hwin;if(r<3)r=3;if(r>16)r=16;
    for(int j=0;j<dh;j++){
        int yy=y+j;
        if(yy<38 || yy>=sh)continue;
        int dyMin=j<dh/2?j:dh-1-j;
        int sy=j*hwin/dh;
        const u32 *row=frame+sy*swin;
        for(int i=0;i<dw;i++){
            int xx=x+i;
            if((unsigned)xx>=(unsigned)sw)continue;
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
static void fit_rect(int nw,int nh,int ax,int ay,int aw,int ah,int *rx,int *ry,int *rw,int *rh){
    int dw=aw,dh=aw*nh/nw;
    if(dh>ah){dh=ah;dw=ah*nw/nh;}
    *rw=dw;*rh=dh;*rx=ax+(aw-dw)/2;*ry=ay+(ah-dh)/2;
}
static void display_rect(int i,int *rx,int *ry,int *rw,int *rh){
    Window *p=win+i;
    int nw=p->w,nh=p->h+46;
    if(maxed[i]){fit_rect(nw,nh,8,46,sw-16,sh-46-80,rx,ry,rw,rh);return;}
    if(snapSide[i]){
        int aw=(sw-24)/2,ax=snapSide[i]==1?8:sw-8-aw;
        fit_rect(nw,nh,ax,46,aw,sh-46-80,rx,ry,rw,rh);return;
    }
    *rx=p->x;*ry=p->y;*rw=nw;*rh=nh;
}
static int title_btn(int i,int x,int y){
    Window *p=win+i;
    if(!p->visible || animKind[i])return 0;
    int rx,ry,rw,rh;display_rect(i,&rx,&ry,&rw,&rh);
    if(!hit(x,y,rx,ry,rw,rh))return 0;
    int lx=(x-rx)*p->w/rw,ly=(y-ry)*(p->h+46)/rh;
    if(ly<46 && lx>=p->w-92)return lx>=p->w-50?2:1;
    return 0;
}
static void draw_window(int i){
    Window *p=win+i;
    unsigned kind=animKind[i];
    if(!p->visible && !kind)return;
    int w=p->w,h=p->h+46;
    int light=(i==focus) || kind!=ANIM_NONE;
    int hov=!kind && light?title_btn(i,mx,my):0;
    target(frame,w,h);
    box(0,0,w,46,0,light?0xf8fafe:0xeef1f7);
    icon(16,11,app_icon(i),24);
    label(49,11,titles[i],INK,1);
    if(hov){
        int close=hov==2;
        box(w-(close?46:88),7,34,32,9,close?0xffe4e8:0xe4e9f1);
    }
    box(w-77,23,12,1,0,INK);
    for(int j=-5;j<=5;j++){
        dot(w-29+j,23+j,INK);dot(w-29+j,23-j,INK);
    }
    box(0,45,w,1,0,LINE);
    const u32 *src=i==5?(const void*)SETBUF:i==6?(const void*)TOOLSBUF:(const void*)(TM+(i-1)*SIZE);
    blit(frame+46*w,src,p->w*p->h);
    target(canvas,sw,sh);
    if(!kind){
        int rx,ry,rw,rh;display_rect(i,&rx,&ry,&rw,&rh);
        if(rw!=w || rh!=h){scaled_window(rx,ry,rw,rh,256,w,h);return;}
        int x=p->x,y=p->y,r=16;
        for(int b=-14;b<h+26;b++){
            int yy=y+b;
            if(yy<38 || yy>=sh)continue;
            int dy=b<h/2?b:h-1-b;
            int sy=clamp(b-7,r,h-1-r)-(b-7);
            for(int a=-20;a<w+20;a++){
                if(dy>=r && a==0){a=w-1;continue;}
                if(dy>=0 && a==r){a=w-r-1;continue;}
                int sx=clamp(a,r,w-r-1)-a;
                int weight=clamp(1120-sx*sx-sy*sy,0,1120);
                if(weight)blend(x+a,yy,0x0f173b,weight*weight/18000);
            }
            if(dy<0)continue;
            u32 *dst=canvas+yy*sw+x;
            const u32 *row=frame+b*w;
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
    scaled_window(ccx-dw/2,ccy-dh/2+dyOff,dw,dh,alpha,w,h);
}
static int dock_hover(int x,int y){
    int bx,by,bw;dock_metrics(&bx,&by,&bw);
    int ix=bx+18;
    if(y<by-8 || y>=by+70)return -1;
    if(x<ix-12 || x>=ix+5*73+48+12)return -1;
    int i=(x-(ix-12))/73;
    return i<0?0:i>5?5:i;
}
static void render_desktop(void){
    target(canvas,sw,sh);
    blit(canvas,wall,sw*sh);
    box(0,0,sw,38,0,0xf4f7ff);
    icon(20,7,0,24);label(54,7,"Statky",INK,1);
    label(135,7,titles[focus],DIM,1);
    int t=st.uptime/100;
    char clock[]="00:00:00";
    for(int i=7;i>=0;i-=3){clock[i]='0'+t%10;clock[i-1]='0'+t/10%6;t/=60;}
    label(sw-190,8,"运行时间",DIM,0);label(sw-116,7,clock,INK,1);
    int ccx,pxx;topbar_buttons(&ccx,&pxx);
    box(ccx,7,78,26,9,panel?0xdfe9ff:0xf1f5fc);
    label(ccx+11,13,"控制中心",panel?BLUE:DIM,0);
    box(pxx,7,48,26,9,powerMenu?0xffe6e9:0xf1f5fc);
    label(pxx+11,13,"电源",powerMenu?0xb62640:DIM,0);
    for(int i=0;i<5;i++)draw_window(order[i]);
    int bx,by,bw;dock_metrics(&bx,&by,&bw);
    box(bx,by,bw,74,24,0xedefFB);
    for(int i=0;i<6;i++){
        int x=bx+18+i*73,id=dock[i];
        icon(x,by+10-lift[i],id==6?9:id==5?8:id,48);
        if(id!=4 && win[id].visible)box(x+17,by+63,14,4,2,focus==id?BLUE:0x9eabc1);
    }
    if(hover>=0 && lift[hover]>=6){
        int x=bx+18+hover*73,id=dock[hover];
        int w=id==2?54:id==4?84:id==5?66:id==6?54:98;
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
static void render_cc(void){
    int pw=390,ph=412;
    int px=sw-pw-24,py=50;
    if(py+ph>sh-8)ph=sh-8-py;
    box(px-4,py-4,pw+8,ph+8,22,0xd7e1f2);
    box(px,py,pw,ph,20,WHITE);
    char tm[12];clock_text(tm,0);
    label(px+24,py+18,"控制中心",INK,1);
    label(px+pw-24-5*8,py+20,tm,BLUE,0);
    const char *tl[]={"切换壁纸","分辨率","截屏","截图查看","锁屏","电源"};
    const char *ts[]={"主题与背景","","保存当前画面","","锁定桌面","关机 / 重启"};
    int tw=(pw-24*2-12)/2,th=64;
    for(int k=0;k<6;k++){
        int col=k%2,row=k/2;
        int x=px+24+col*(tw+12),y=py+52+row*(th+10);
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
            char cb[24];int n=sapp(cb,0,"共 ");n=appnum(cb,n,shotCount);sapp(cb,n," 张");
            label(x+24,y+34,cb,DIM,0);
        }else label(x+24,y+34,ts[k],DIM,0);
    }
    int ny=py+52+3*(th+10)+2;
    box(px+24,ny,pw-48,1,0,LINE);
    label(px+24,ny+12,"通知",DIM,0);
    if(notifCount)label(px+pw-70,ny+12,"清除全部",BLUE,0);
    if(!notifCount)label(px+24,ny+38,"暂无通知",DIM,0);
    else for(int i=0;i<3 && i<notifCount;i++){
        int yy=ny+38+i*30;
        if(yy+16>py+ph-8)break;
        box(px+24,yy+6,6,6,3,BLUE);
        label(px+40,yy,notifs[i].text,INK,0);
    }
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
    blit(canvas,wall,sw*sh);
    for(int i=0;i<sw*sh;i++)canvas[i]=mix(canvas[i],0x0b1022,132);
    int cw=540,cg=304;
    int x=(sw-cw)/2,y=(sh-cg)/2;
    box(x-5,y-5,cw+10,cg+10,26,0x2a3550);
    box(x,y,cw,cg,22,0xffffff);
    icon(x+cw/2-24,y+18,0,48);
    int tx=x+cw/2;
    char tm[12];clock_text(tm,1);
    int tw=text_w(tm,18,18);
    label(tx-tw/2,y+82,tm,INK,3);
    char dt[64];date_text(dt);
    tw=text_w(dt,16,8);
    label(tx-tw/2,y+144,dt,DIM,1);
    if(notifCount){
        char nb[80];int n=sapp(nb,0,"通知: ");sapp(nb,n,notifs[0].text);
        if(slen(nb)>32)nb[30]=0;
        int nw=text_w(nb,14,8);
        label(tx-nw/2,y+176,nb,0x7a879c,0);
    }
    if(cfg.pin){
        for(int k=0;k<4;k++)box(tx-2*26+k*54,y+206,44,10,5,pinLen>k?BLUE:0xe4e9f1);
        const char *hint=pinErr?"PIN 错误，请重试":"输入 4 位 PIN 后按回车解锁";
        tw=text_w(hint,14,8);
        label(tx-tw/2,y+234,hint,pinErr?0xc32943:DIM,0);
    }else{
        const char *hint="点击或按任意键解锁";
        tw=text_w(hint,16,8);
        box(tx-tw/2-18,y+216,tw+36,36,18,0xeef3ff);
        label(tx-tw/2,y+225,hint,BLUE,0);
    }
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
static void open_window(int i);
static void launcher_rect(int *x,int *y){*x=(sw-460)/2;*y=sh-408;}
static void render_launcher(void){
    int x,y;launcher_rect(&x,&y);
    int w=460,h=300;
    box(x-4,y-4,w+8,h+8,24,0xd7e1f2);
    box(x,y,w,h,20,WHITE);
    label(x+26,y+18,"应用",INK,2);
    label(x+w-101,y+25,"Super 键开关",DIM,0);
    for(int k=0;k<5;k++){
        int id=launcherApps[k],col=k%3,row=k/3;
        int cx=x+26+col*138,cy=y+58+row*112,cw=126,ch=104;
        if(hit(mx,my,cx,cy,cw,ch))box(cx,cy,cw,ch,14,0xeef3ff);
        icon(cx+cw/2-24,cy+12,app_icon(id),48);
        int tw=text_w(titles[id],16,8);
        label(cx+cw/2-tw/2,cy+70,titles[id],INK,1);
    }
}
static void render_switcher(void){
    int apps[5],n=0;
    static const int cand[]={3,1,2,5,6};
    for(int k=0;k<5;k++)if(win[cand[k]].visible)apps[n++]=cand[k];
    if(!n)return;
    int cw=100,w=n*cw+40,h=150;
    int x=(sw-w)/2,y=(sh-h)/2-30;
    box(x-4,y-4,w+8,h+8,22,0xd7e1f2);
    box(x,y,w,h,20,WHITE);
    for(int k=0;k<n;k++){
        int id=apps[k],cx=x+20+k*cw;
        if(id==focus){box(cx+8,y+18,84,88,14,0xeef3ff);box(cx+8,y+18,84,3,1,BLUE);}
        icon(cx+26,y+26,app_icon(id),48);
        int tw=text_w(titles[id],16,8);
        label(cx+50-tw/2,y+82,titles[id],id==focus?BLUE:INK,0);
    }
    label(x+20,y+118,"Alt+Tab 切换窗口",DIM,0);
}
static void switch_next_window(void){
    int apps[5],n=0;
    static const int cand[]={3,1,2,5,6};
    for(int k=0;k<5;k++)if(win[cand[k]].visible)apps[n++]=cand[k];
    if(!n)return;
    int idx=-1;
    for(int i=0;i<n;i++)if(apps[i]==focus)idx=i;
    open_window(apps[(idx+1)%n]);
    swOpen=1;swTime=st.uptime;refresh=1;
}
static void open_clip_panel(void){
    Clip c={0};call(CLIP,(u32)&c);
    clipNum=c.count>5?5:c.count;
    for(int i=0;i<clipNum;i++){
        Clip h={2,0,(unsigned)i,0,{0}};
        call(CLIP,(u32)&h);
        int n=0;while(n<78 && h.text[n]){clipText[i][n]=h.text[n];n++;}
        clipText[i][n]=0;
    }
    clipPanel=1;launcher=0;panel=0;powerMenu=0;
}
static void render_clip_panel(void){
    int w=440,h=84+clipNum*50;
    if(h<160)h=160;
    int x=(sw-w)/2,y=(sh-h)/2;
    box(x-4,y-4,w+8,h+8,24,0xd7e1f2);
    box(x,y,w,h,20,WHITE);
    label(x+24,y+18,"剪贴板历史",INK,2);
    label(x+w-142,y+25,"点击条目粘贴",DIM,0);
    if(!clipNum)label(x+24,y+72,"剪贴板为空",DIM,1);
    for(int i=0;i<clipNum;i++){
        int yy=y+62+i*50;
        if(hit(mx,my,x+20,yy,w-40,42))box(x+20,yy,w-40,42,10,0xeef3ff);
        else box(x+20,yy,w-40,42,10,0xf5f7fb);
        label(x+34,yy+11,clipText[i][0]?clipText[i]:"(空)",INK,0);
    }
    label(x+24,y+h-28,"按 Esc 关闭 · Super+V 打开",DIM,0);
}
static void render(void){
    if(viewer){render_viewer();return;}
    if(locked){render_lock();return;}
    render_desktop();
    if(swOpen)render_switcher();
    if(clipPanel)render_clip_panel();
    if(launcher)render_launcher();
    if(panel)render_cc();
    if(powerMenu)render_power();
}
static void finish_focus(int except){
    focus=0;
    for(int k=4;k>=0;k--){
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
    for(int k=0;k<5;k++)if(order[k]!=i)order[n++]=order[k];
    order[4]=i;
    focus=i;refresh=1;
}
static void minimize_window(int i){
    Window *p=win+i;
    if(!p->visible || animKind[i]==ANIM_MIN || animKind[i]==ANIM_CLOSE)return;
    animKind[i]=ANIM_MIN;anim[i]=st.uptime;p->visible=0;maxed[i]=snapSide[i]=0;
    if(drag==i)drag=0;
    finish_focus(i);refresh=1;
}
static void close_window(int i){
    Window *p=win+i;
    if(!p->visible && animKind[i]==ANIM_NONE)return;
    animKind[i]=ANIM_CLOSE;anim[i]=st.uptime;p->visible=0;maxed[i]=snapSide[i]=0;
    if(drag==i)drag=0;
    finish_focus(i);refresh=1;
}
static void click(void){
    if(hover>=0){
        int id=dock[hover];
        if(id==4){theme^=1;cfg.theme=(unsigned)theme;save_cfg();wallpaper();refresh=1;}
        else if(win[id].visible && focus==id && animKind[id]==ANIM_NONE)minimize_window(id);
        else open_window(id);
        return;
    }
    for(int n=4;n>=0;n--){
        int i=order[n];
        Window *p=win+i;
        if(!p->visible || animKind[i]!=ANIM_NONE)continue;
        int rx,ry,rw,rh;display_rect(i,&rx,&ry,&rw,&rh);
        if(!hit(mx,my,rx,ry,rw,rh))continue;
        int lx=(mx-rx)*p->w/rw,ly=(my-ry)*(p->h+46)/rh;
        open_window(i);
        if(ly<46){
            if(lx>=p->w-50)close_window(i);
            else if(lx>=p->w-92)minimize_window(i);
            else{
                if(lastTitleWin==i && st.uptime-lastTitleClick<45){
                    maxed[i]=!maxed[i];snapSide[i]=0;lastTitleWin=-1;refresh=1;
                }else{
                    lastTitleWin=i;lastTitleClick=st.uptime;
                    if(!maxed[i] && !snapSide[i]){drag=i;dx=lx;dy=ly;}
                }
            }
        }else if(i!=2)call(POST,CLICK|(i<<28)|lx|((ly-46)<<12));
        return;
    }
}
static void clamp_windows(void){
    for(int i=1;i<=6;i++){
        if(i==4)continue;
        Window *p=win+i;
        if(p->x>sw-p->w)p->x=sw-p->w;
        if(p->x<0)p->x=0;
        int hi=sh-90-p->h-46;
        if(hi<39)hi=39;
        if(p->y>hi)p->y=hi;
        if(p->y<39)p->y=39;
    }
}
static int next_focus(int f){
    static const int cyc[]={3,2,1,5,6};
    for(int i=0;i<5;i++)if(cyc[i]==f)return cyc[(i+1)%5];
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
    char nb[48];int n=sapp(nb,0,"分辨率已切换为 ");
    n=appnum(nb,n,w);n=sapp(nb,n," × ");n=appnum(nb,n,h);
    push_notif(nb);
}
static void do_capture(void){
    panel=0;powerMenu=0;viewer=0;launcher=0;swOpen=0;clipPanel=0;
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
    int pw=390,ph=412;
    int px=sw-pw-24,py=50;
    if(py+ph>sh-8)ph=sh-8-py;
    if(!hit(x,y,px,py,pw,ph)){panel=0;refresh=1;return;}
    int tw=(pw-24*2-12)/2,th=64;
    for(int k=0;k<6;k++){
        int col=k%2,row=k/2;
        int tx=px+24+col*(tw+12),ty=py+52+row*(th+10);
        if(!hit(x,y,tx,ty,tw,th))continue;
        if(k==0){theme^=1;cfg.theme=(unsigned)theme;save_cfg();wallpaper();push_notif("已切换壁纸主题");}
        else if(k==1){cycle_mode();}
        else if(k==2){do_capture();return;}
        else if(k==3){if(shotCount>0){viewerSlot=shotNewest;viewer=1;panel=0;}}
        else if(k==4){locked=1;pinLen=0;pinErr=0;panel=0;}
        else if(k==5){powerMenu=1;panel=0;}
        refresh=1;return;
    }
    int ny=py+52+3*(th+10)+2;
    if(notifCount && hit(x,y,px+pw-82,ny+6,68,26)){notifCount=0;refresh=1;return;}
    for(int i=0;i<notifCount && i<3;i++){
        int yy=ny+38+i*30;
        if(hit(x,y,px+24,yy-3,pw-48,24)){
            for(int j=i;j<notifCount-1;j++)notifs[j]=notifs[j+1];
            notifCount--;refresh=1;return;
        }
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
        if(k==0){powerMenu=0;locked=1;pinLen=0;pinErr=0;}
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
void app(void){
    call(QUERY,(u32)&st);
    sw=st.screenW?st.screenW:WIDTH;sh=st.screenH?st.screenH:HEIGHT;
    target(canvas,sw,sh);
    win[1]=(Window){(sw-TW)/2,79,TW,TH,0,0};
    win[2]=(Window){sw-NW-95,(sh-NH)/2-9,NW,NH,0,0};
    win[3]=(Window){(sw-FW)/2,78,FW,FH,1,0};
    win[5]=(Window){(sw-SW)/2,85,SW,SH,0,0};
    win[6]=(Window){(sw-CW)/2,(sh-CH)/2,CW,CH,0,0};
    for(int i=0;i<5;i++)order[i]=order0[i];
    focus=3;hover=-1;read_cfg();theme=cfg.theme?1:0;wallpaper();
    lastInput=st.uptime;
    animKind[3]=ANIM_OPEN;anim[3]=st.uptime;
    unsigned old=0,sec=~0u;
    refresh=1;
    for(;;){
        call(QUERY,(u32)&st);
        read_cfg();
        if(theme!=(int)cfg.theme){theme=(int)cfg.theme;wallpaper();refresh=1;}
        if(!locked && cfg.autoLock>0 && st.uptime-lastInput>=(u32)cfg.autoLock*100){
            locked=1;pinLen=0;pinErr=0;panel=0;powerMenu=0;launcher=0;swOpen=0;viewer=0;refresh=1;
        }
        if(swOpen && st.uptime-swTime>90){swOpen=0;refresh=1;}
        if(swOpen)refresh=1;
        if(st.uptime-lastClk>=100 || !clkOk){
            if(!call(CLOCK,(u32)&clk))clkOk=1;
            lastClk=st.uptime;
            if(locked)refresh=1;
        }
        if(st.screenW && (st.screenW!=(unsigned)sw || st.screenH!=(unsigned)sh)){
            sw=st.screenW;sh=st.screenH;
            target(canvas,sw,sh);
            clamp_windows();
            wallpaper();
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
        for(int i=1;i<=6;i++){
            if(i==4)continue;
            if(animKind[i]){
                if(st.uptime-anim[i]>=animDur[animKind[i]])animKind[i]=ANIM_NONE;
                refresh=1;
            }
            if(!st.proc[i].alive && (win[i].visible || animKind[i]==ANIM_OPEN)){
                close_window(i);
            }
        }
        unsigned req=call(REQUEST,0);
        if(req && req<=6 && req!=4){launcher=0;open_window(req);}
        for(int i=1;i<=6;i++){
            if(i==4)continue;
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
        if(m!=old || clicked)lastInput=st.uptime;
        while((key=call(KEY,0))){
            lastInput=st.uptime;
            if(locked){
                if(cfg.pin){
                    if(key>='0'&&key<='9'){if(pinLen<4){pinBuf[pinLen++]=(char)key;pinErr=0;}refresh=1;}
                    else if(key==8){if(pinLen)pinLen--;refresh=1;}
                    else if(key==10){
                        if(pinLen==4){
                            unsigned v=0;for(int i=0;i<4;i++)v=v*10+(unsigned)(pinBuf[i]-'0');
                            if(v==cfg.pin){locked=0;pinLen=0;pinErr=0;}else{pinErr=1;pinLen=0;}
                        }
                        refresh=1;
                    }
                }else{locked=0;refresh=1;}
                continue;
            }
            if(viewer){
                if(key==27||key==10)viewer=0;
                refresh=1;continue;
            }
            if(powerMenu){if(key==27)powerMenu=0;refresh=1;continue;}
            if(key==2){launcher=!launcher;panel=0;powerMenu=0;clipPanel=0;refresh=1;continue;}
            if(clipPanel){if(key==27||key==10)clipPanel=0;refresh=1;continue;}
            if(panel){if(key==27)panel=0;refresh=1;continue;}
            if(launcher){
                if(key==27){launcher=0;refresh=1;}
                else if(key=='v'||key=='V')open_clip_panel();
                continue;
            }
            if(key==3){switch_next_window();continue;}
            if(key==1){do_capture();refresh=1;continue;}
            if(key==9)open_window(next_focus(focus));
            else if(key==27 && focus)minimize_window(focus);
            else if(focus==2 || focus==3 || focus==5 || focus==6)call(POST,(focus<<28)|key);
        }
        if(locked){
            if(clicked && !cfg.pin){locked=0;refresh=1;}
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
        if(powerMenu){
            if(clicked)handle_power_click(mx,my);
            if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
            old=m;call(WAIT,0);
            continue;
        }
        if(clipPanel){
            if(clicked){
                int w=440,h=84+clipNum*50;if(h<160)h=160;
                int x=(sw-w)/2,y=(sh-h)/2;
                if(hit(mx,my,x,y,w,h)){
                    for(int i=0;i<clipNum;i++){
                        int yy=y+62+i*50;
                        if(hit(mx,my,x+20,yy,w-40,42)){
                            Clip cb={3,0,(unsigned)i,0,{0}};
                            call(CLIP,(u32)&cb);
                            break;
                        }
                    }
                }
                clipPanel=0;refresh=1;
            }else if(old!=m){
                int w=440,h=84+clipNum*50;if(h<160)h=160;
                int x=(sw-w)/2,y=(sh-h)/2;
                if(hit(mx,my,x,y,w,h)||hit(px,py,x,y,w,h))refresh=1;
            }
            if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
            old=m;call(WAIT,0);
            continue;
        }
        if(launcher){
            if(clicked){
                int lx,ly;launcher_rect(&lx,&ly);
                if(hit(mx,my,lx,ly,460,300)){
                    int col=(mx-lx-26)/138,row=(my-ly-58)/112;
                    if(col<0)col=0;
                    if(row<0)row=0;
                    int k=row*3+col;
                    if(k<5)open_window(launcherApps[k]);
                }
                launcher=0;refresh=1;
            }else if(old!=m){
                int lx,ly;launcher_rect(&lx,&ly);
                if(hit(mx,my,lx,ly,460,300)||hit(px,py,lx,ly,460,300))refresh=1;
            }
            if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
            old=m;call(WAIT,0);
            continue;
        }
        if(panel){
            if(clicked){
                int ccx,pxx;topbar_buttons(&ccx,&pxx);
                if(my<38 && mx>=ccx && mx<ccx+78){panel=0;refresh=1;}
                else handle_panel_click(mx,my);
            }
            int hh=dock_hover(mx,my);
            if(hover!=hh){hover=hh;refresh=1;}
            for(int i=0;i<6;i++){
                int diff=(i==hover?7:0)-lift[i];
                if(diff){lift[i]+=clamp(diff,-2,2);refresh=1;}
            }
            if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
            else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
            old=m;call(WAIT,0);
            continue;
        }
        int h=dock_hover(mx,my);
        if(hover!=h){hover=h;refresh=1;}
        for(int i=0;i<6;i++){
            int diff=(i==hover?7:0)-lift[i];
            if(diff){lift[i]+=clamp(diff,-2,2);refresh=1;}
        }
        if(focus && old!=m){
            if(title_btn(focus,mx,my)||title_btn(focus,px,py))refresh=1;
        }
        if(clicked){
            int ccx,pxx;topbar_buttons(&ccx,&pxx);
            if(my<38 && mx<130){launcher=1;panel=0;powerMenu=0;clipPanel=0;refresh=1;}
            else if(my<38 && mx>=pxx && mx<pxx+48){powerMenu=1;panel=0;launcher=0;clipPanel=0;refresh=1;}
            else if(my<38 && mx>=ccx && mx<ccx+78){panel=!panel;launcher=0;clipPanel=0;refresh=1;}
            else click();
        }
        if(!(m&0x1000000))drag=0;
        if(drag && old!=m && win[drag].visible){
            Window *p=win+drag;
            if(mx<=4){snapSide[drag]=1;drag=0;refresh=1;}
            else if(mx>=sw-5){snapSide[drag]=2;drag=0;refresh=1;}
            else{
                int hi=sh-90-p->h-46;if(hi<39)hi=39;
                p->x=clamp(mx-dx,0,sw-p->w);p->y=clamp(my-dy,39,hi);refresh=1;
            }
        }
        if(refresh){render();cursor(1);show(0,0,sw,sh);refresh=0;}
        else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
        old=m;call(WAIT,0);
    }
}
