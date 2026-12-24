#include "ui.h"
typedef struct { int x,y,w,h,visible; unsigned seen; } Window;
static Window win[4];
static Stats st;
static unsigned recovered,notice;
static int focus,theme,drag,dx,dy,hover,refresh;
static u32 *const canvas=(void*)CANVAS;
static u32 *const wall=(void*)BACK;
static u32 saved[24*28];
static int mx,my;
static void blit(u32 *to,const u32 *from,unsigned n){
    asm volatile("rep movsl":"+D"(to),"+S"(from),"+c"(n)::"memory");
}
static void show(int x,int y,int w,int h){
    Rect r={x,y,clamp(w,0,WIDTH-x),clamp(h,0,HEIGHT-y)};
    call(PRESENT,(u32)&r);
}
static void wallpaper(void){
    // Smooth layered arcs in fixed-point coordinates. Cached until a theme change.
    for(int x=0;x<WIDTH;x++){
        int u=x-870,v=x-220;
        int a=108+u*u/1950,b=290*256-(x-440)*(x-440)*256/2000;
        int c=460*256-v*v*256/2360,d=470*256+(x-1050)*(x-1050)*256/3100;
        u32 top=mix(theme?0x267877:0x90b4fa,theme?0xcdf2c4:0xffdbca,x*256/WIDTH);
        for(int y=0;y<HEIGHT;y++){
            u32 col=mix(top,theme?0xaee9cf:0xe9ddff,y*256/HEIGHT);
            int z=y-a;
            if(z>0)col=mix(col,theme?0x72cac1:0xafabf8,clamp(z*3,0,240));
            z=y*256-b;
            if(z>0)col=mix(col,mix(theme?0xc2f4d8:0xd5c8ff,theme?0x36a6a8:0x657de3,clamp(z/128+x/12,0,256)),clamp(z,0,256));
            z=y*256-c;
            if(z>0)col=mix(col,mix(theme?0x80ded2:0x879afa,theme?0x11627d:0x303ead,clamp(z/256+x/7,0,256)),clamp(z,0,256));
            z=y*256-d;
            if(z>0)col=mix(col,mix(theme?0x32b3ad:0x587cec,theme?0x12435e:0x252890,clamp(z/256+x/8,0,256)),clamp(z,0,256));
            wall[y*WIDTH+x]=col;
        }
    }
}
static void cursor(int draw){
    for(int j=0;j<28 && my+j<HEIGHT;j++)for(int i=0;i<24 && mx+i<WIDTH;i++){
        u32 *p=canvas+(my+j)*WIDTH+mx+i;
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
static int order[]={1,2,3};
static const char *titles[]={"桌面","活动监视器","便笺","文件管理器","切换壁纸"};
static int dock[]={3,1,2,4};
static int lift[4];
static unsigned anim[4],closing[4];
static u32 frame[TW*(TH+46)];
static int ease(int t){
    t=clamp(t,0,24);int v=24-t;
    return 256-v*v*v*256/(24*24*24);
}
static void draw_window(int i){
    Window *p=win+i;
    if(!p->visible && !closing[i])return;
    unsigned t=st.uptime-anim[i];
    if(t>=24 && closing[i]){closing[i]=0;return;}
    int alpha=closing[i]?ease(24-t):ease(t);
    if(!alpha)return;
    int x=p->x,y=p->y+(256-alpha)*33/256,w=p->w,h=p->h+46;
    int light=i==focus;
    target(frame,w,h);
    box(0,0,w,46,0,light?0xf8fafe:0xeef1f7);
    icon(16,11,i,24);
    label(49,11,titles[i],INK,1);
    if(light && hit(mx,my,x+w-92,y+5,86,36)){
        int close=mx>x+w-50;
        box(w-(close?46:88),7,34,32,9,close?0xffe4e8:0xe4e9f1);
    }
    box(w-77,23,12,1,0,INK);
    for(int j=-5;j<=5;j++){
        dot(w-29+j,23+j,INK);dot(w-29+j,23-j,INK);
    }
    box(0,45,w,1,0,LINE);
    const u32 *src=(void*)(TM+(i-1)*SIZE);
    blit(frame+46*w,src,p->w*p->h);
    target(canvas,WIDTH,HEIGHT);
    // A single coverage mask clips title, body and overlapping window edges.
    int r=16;
    for(int b=-14;b<h+26;b++){
        int yy=y+b;
        if(yy<38 || yy>=HEIGHT)continue;
        int dy=b<h/2?b:h-1-b;
        int sy=clamp(b-7,r,h-1-r)-(b-7);
        for(int a=-20;a<w+20;a++){
            if(dy>=r && a==0){a=w-1;continue;}
            if(dy>=0 && a==r){a=w-r-1;continue;}
            int sx=clamp(a,r,w-r-1)-a;
            int weight=clamp(1120-sx*sx-sy*sy,0,1120);
            if(weight)blend(x+a,yy,0x0f173b,(weight*weight/18000)*alpha/256);
        }
        if(dy<0)continue;
        u32 *dst=canvas+yy*WIDTH+x;
        const u32 *row=frame+b*w;
        int edge=dy<r?r:0;
        for(int a=0;a<edge;a++){
            int k=coverage(a,dy,r)*alpha/256;
            dst[a]=mix(dst[a],row[a],k);
            dst[w-1-a]=mix(dst[w-1-a],row[w-1-a],k);
        }
        if(alpha==256)blit(dst+edge,row+edge,w-2*edge);
        else for(int a=edge;a<w-edge;a++)dst[a]=mix(dst[a],row[a],alpha);
    }
}
static void render(void){
    blit(canvas,wall,WIDTH*HEIGHT);
    box(0,0,WIDTH,38,0,0xf4f7ff);
    icon(20,7,0,24);label(54,7,"Statky",INK,1);
    label(135,7,titles[focus],DIM,1);
    int t=st.uptime/100;
    char clock[]="00:00:00";
    for(int i=7;i>=0;i-=3){clock[i]='0'+t%10;clock[i-1]='0'+t/10%6;t/=60;}
    label(962,8,"运行时间",DIM,0);label(1036,7,clock,INK,1);
    for(int i=0;i<3;i++)draw_window(order[i]);
    box(421,636,310,74,24,0xedefFB);
    box(648,650,1,44,0,0xcdd3e5);
    for(int i=0;i<4;i++){
        int x=439+i*73+(i==3?6:0);
        int id=dock[i];
        icon(x,646-lift[i],id,48);
        if(id!=4 && win[id].visible)box(x+17,699,14,4,2,focus==id?BLUE:0x9eabc1);
    }
    if(hover>=0 && lift[hover]>=6){
        int x=439+hover*73+(hover==3?6:0),id=dock[hover];
        int w=id==2?54:id==4?84:98;
        box(x+24-w/2,592,w,33,11,0x17233b);
        label(x+24-w/2+13,597,titles[id],WHITE,0);
    }
    if(notice && st.uptime<notice){
        box(832,55,298,48,12,0xe9f6ff);
        label(850,68,"Beacon 已重新启动",INK,0);
        label(994,68,titles[st.lastRecovery],BLUE,0);
    }
    cursor(1);show(0,0,WIDTH,HEIGHT);
}
static void open_window(int i){
    if(!st.proc[i].alive){
        if(call(CONTROL,ACTION(i,START)))return;
        call(QUERY,(u32)&st);
    }
    if(!win[i].visible || focus!=i){anim[i]=st.uptime;closing[i]=0;}
    int n=0;
    for(int k=0;k<3;k++)if(order[k]!=i)order[n++]=order[k];
    order[2]=i;
    focus=i;win[i].visible=1;refresh=1;
}
static void close_window(int i){
    anim[i]=st.uptime;closing[i]=1;win[i].visible=0;focus=0;
    for(int k=0;k<3;k++)if(win[order[k]].visible)focus=order[k];
    refresh=1;
}
static void click(void){
    if(hover>=0){
        if(hover==3){theme^=1;wallpaper();refresh=1;}
        else open_window(dock[hover]);
        return;
    }
    for(int n=2;n>=0;n--){
        int i=order[n];
        Window *p=win+i;
        int x=mx-p->x,y=my-p->y;
        if(!p->visible || !hit(x,y,0,0,p->w,p->h+46))continue;
        open_window(i);
        if(y<46){
            if(x>=p->w-92)close_window(i);
            else{drag=i;dx=x;dy=y;}
        }else if(i!=2)call(POST,CLICK|(i<<28)|x|((y-46)<<12));
        return;
    }
}
void app(void){
    target(canvas,WIDTH,HEIGHT);
    win[1]=(Window){154,79,TW,TH,0,0};
    win[2]=(Window){533,170,NW,NH,0,0};
    win[3]=(Window){155,78,FW,FH,1,0};
    focus=3;hover=-1;wallpaper();
    unsigned old=0,sec=~0u,last=0;
    refresh=1;
    for(;;){
        call(QUERY,(u32)&st);
        if(st.recoveries!=recovered){recovered=st.recoveries;notice=st.uptime+400;refresh=1;}
        if(notice && st.uptime>=notice){notice=0;refresh=1;}
        for(int i=1;i<=3;i++)if(!st.proc[i].alive && win[i].visible){
            if(drag==i)drag=0;
            close_window(i);
        }
        unsigned req=call(REQUEST,0);
        if(req && req<=3)open_window(req);
        for(int i=1;i<=3;i++){
            if(win[i].visible && win[i].seen!=st.proc[i].updates)refresh=1;
            if(closing[i] || (win[i].visible && last-anim[i]<24))refresh=1;
            win[i].seen=st.proc[i].updates;
        }
        if(sec!=st.uptime/100){sec=st.uptime/100;refresh=1;}
        unsigned m=call(POINTER,0),key;
        int px=mx,py=my;
        if(m!=old && !refresh)cursor(0);
        mx=clamp(m&4095,0,WIDTH-1);my=clamp((m>>12)&4095,0,HEIGHT-1);
        int h=hit(mx,my,428,635,296,75)?(mx-428)/74:-1;
        if(hover!=h){hover=h;refresh=1;}
        for(int i=0;i<4;i++){
            int diff=(i==hover?7:0)-lift[i];
            if(diff){lift[i]+=clamp(diff,-2,2);refresh=1;}
        }
        if(focus && old!=m){
            Window *p=win+focus;
            if(hit(mx,my,p->x+p->w-92,p->y,92,46)||hit(px,py,p->x+p->w-92,p->y,92,46))refresh=1;
        }
        if((m&0x1000000) && !(old&0x1000000))click();
        if(!(m&0x1000000))drag=0;
        if(drag && old!=m){
            Window *p=win+drag;
            p->x=clamp(mx-dx,0,WIDTH-p->w);p->y=clamp(my-dy,39,630-p->h-46);refresh=1;
        }
        while((key=call(KEY,0))){
            if(key==9)open_window(focus==3?2:focus==2?1:3);
            else if(key==27 && focus)close_window(focus);
            else if(focus==2 || focus==3)call(POST,(focus<<28)|key);
        }
        if(refresh){render();refresh=0;}
        else if(old!=m){cursor(1);show(px,py,24,28);show(mx,my,24,28);}
        old=m;last=st.uptime;call(WAIT,0);
    }
}



