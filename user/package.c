// Package.exe — 包管理中心（slot 11）。列出已安装的包，通过系统文件选择器
// （Atlas.exe 的选择模式）挑选 .pkg，确认权限后安装，也可以卸载和改权限。
// 画进 PKGSURF（本任务 slab 尾部），合成器零拷贝读取。
#include "ui.h"
static u32 *const surface=(void*)PKGSURF;
static Stats st;
static int listTop,hover,msgTone;
static char msg[72];
static struct {char name[28],version[16],id[28];unsigned granted,perms,running;} list[PKG_MAX];
static int listN;

// 安装确认对话框的状态。
static int confirming,grant;
static char pendingPath[64];
static char pendName[28],pendVersion[16],pendId[28];
static unsigned pendPerms;
// 正在等待文件浏览对话框返回结果。
static int picking;

static int text_w(const char *s,int zh,int asc){
    int w=0;
    for(;*s;s++){u8 c=(u8)*s;if((c&0xc0)==0x80)continue;w+=c>=0x80?zh:asc;}
    return w;
}
static int cy0(int i){return i*24;}
// 按字形实际墨迹范围把文字放进盒子里垂直居中（font.bin 的基线不在格子中央）。
static void mid_label(int x,int y,int w,int h,const char *s,u32 c,int size){
    static const int inkTop[4]={3,4,6,8};
    static const int inkH[4]={13,16,19,26};
    int tw=text_w(s,size==3?15:size==2?13:9,9);
    int ty=y+(h-inkH[size]+1)/2-inkTop[size];
    label(x+(w-tw)/2,ty,s,c,size);
}
static void set_msg(const char *s,int tone){
    int n=0;while(s[n] && n<70){msg[n]=s[n];n++;}msg[n]=0;msgTone=tone;
}
static void clear_msg(void){msg[0]=0;}

static void refresh_list(void){
    listN=0;
    for(int k=0;k<PKG_MAX;k++){
        static PkgReq q;unsigned i;
        for(i=0;i<sizeof q;i++)((u8*)&q)[i]=0;
        q.mask=(unsigned)k;
        if(call(PKGLIST,(u32)&q) || q.result<0)continue;
        for(i=0;i<28;i++)list[listN].name[i]=q.name[i];
        for(i=0;i<16;i++)list[listN].version[i]=q.version[i];
        for(i=0;i<28;i++)list[listN].id[i]=q.id[i];
        list[listN].name[27]=0;list[listN].version[15]=0;list[listN].id[27]=0;
        list[listN].granted=q.granted;list[listN].perms=q.perms;
        list[listN].running=q.running;
        listN++;
    }
}
static void perms_text(char *out,int max,unsigned g){
    int n=0;out[0]=0;
    const char *names[]={"文件","图标","时间","网络","注册表"};
    const unsigned bits[]={PERM_FILES,PERM_ICONS,PERM_TIME,PERM_NET,PERM_REGISTRY};
    for(int i=0;i<5;i++){
        if(!(g&bits[i]))continue;
        if(n && n<max-3){out[n++]=',';out[n++]=' ';}
        const char *s=names[i];
        while(*s && n<max-1)out[n++]=*s++;
    }
    if(!n){const char *s="无权限";while(*s && n<max-1)out[n++]=*s++;}
    out[n]=0;
}

static void paint_row(int k,int y){
    int on=hover==k;
    box(24,y,PACKW-48,60,12,on?0xe8f0fe:0xf5f8fd);
    lib_icon(40,y+18,IL_PUZZLE,24,BLUE);
    label(76,y+9,list[k].name,INK,1);
    char sub[64];int n=0;
    if(list[k].version[0]){const char *v=list[k].version;while(*v&&n<20)sub[n++]=*v++;if(n<60)sub[n++]=' ';}
    char pt[48];perms_text(pt,sizeof pt,list[k].granted);
    for(int i=0;pt[i]&&n<60;i++)sub[n++]=pt[i];
    sub[n]=0;
    label(76,y+31,sub,DIM,0);
    if(list[k].running)label(PACKW-232,y+9,"运行中",0x0f7b32,0);
    // 卸载按钮
    box(PACKW-112,y+16,72,30,9,on?0xf0d6dc:0xf7e8ec);
    mid_label(PACKW-112,y+16,72,30,"卸载",0xa32a3c,0);
}
static void paint_confirm(void){
    int w=420,h=248,x=(PACKW-w)/2,y=(PACKH-h)/2;
    box(x-1,y-1,w+2,h+2,14,0xc9d5ea);
    box(x,y,w,h,13,WHITE);
    label(x+22,y+18,"安装包",INK,2);
    label(x+22,y+52,pendName[0]?pendName:pendId,DIM,0);
    if(pendVersion[0])label(x+22,y+72,pendVersion,DIM,0);
    box(x+20,y+94,w-40,1,0,LINE);
    label(x+22,y+104,"该程序申请以下权限：",INK,0);
    const char *names[]={"读写自己的文件","读取系统图标","读取系统时间","网络访问","注册文件关联"};
    const unsigned bits[]={PERM_FILES,PERM_ICONS,PERM_TIME,PERM_NET,PERM_REGISTRY};
    int cy=y+128,shown=0;
    for(int i=0;i<5;i++){
        if(!(pendPerms&bits[i]))continue;
        int on=(grant&bits[i])!=0;
        box(x+24,cy+cy0(shown),18,18,5,on?BLUE:0xa8b6cb);
        if(on){box(x+28,cy+cy0(shown)+3,10,10,3,WHITE);}
        label(x+52,cy+cy0(shown)+1,names[i],INK,0);
        shown++;
    }
    if(!shown)label(x+52,cy+1,"无",DIM,0);
    box(x+1,y+h-58,w-2,1,0,0xe5e8ee);
    box(x+w-232,y+h-46,96,34,9,0xeef2fa);
    mid_label(x+w-232,y+h-46,96,34,"取消",INK,0);
    box(x+w-124,y+h-46,96,34,9,BLUE);
    mid_label(x+w-124,y+h-46,96,34,"安装",WHITE,0);
}
static void paint(void){
    box(0,0,PACKW,PACKH,0,WHITE);
    label(24,16,"包管理中心",INK,2);
    label(24,50,"已安装的程序（.pkg）",DIM,0);
    int y=82;
    for(int k=0;k<listN;k++){
        if(k<listTop)continue;
        if(k-listTop>3)break;
        paint_row(k,y);y+=68;
    }
    if(!listN){
        lib_icon(PACKW/2-24,140,IL_PUZZLE,48,0xc9d5ea);
        label(PACKW/2-136,200,"还没有安装包。点“安装 .pkg”从个人盘选择。",DIM,0);
    }
    box(0,PACKH-72,PACKW,1,0,LINE);
    box(24,PACKH-58,150,42,11,BLUE);
    mid_label(24,PACKH-58,150,42,"安装 .pkg",WHITE,1);
    if(picking)label(190,PACKH-46,"正在选择文件…",DIM,0);
    else     if(picking)label(190,PACKH-46,"正在选择文件…",DIM,0);
    else if(msg[0])label(190,PACKH-46,msg,msgTone?0xbb274b:0x0f7b32,0);
    else label(190,PACKH-46,".pkg 文件放在个人盘（D:）",DIM,0);
    if(confirming)paint_confirm();
}
// 确认框里每一行的 y 偏移（最多 5 行，紧凑排布）。
static void begin_confirm(const PkgReq *q,const char *path){
    confirming=1;grant=q->perms;pendPerms=q->perms;
    int n=0;while(path[n] && n<63){pendingPath[n]=path[n];n++;}pendingPath[n]=0;
    for(int i=0;i<28;i++){pendName[i]=q->name[i];pendId[i]=q->id[i];}
    for(int i=0;i<16;i++)pendVersion[i]=q->version[i];
    pendName[27]=0;pendId[27]=0;pendVersion[15]=0;
}
static void do_install(void){
    static PkgReq q;unsigned i;
    for(i=0;i<sizeof q;i++)((u8*)&q)[i]=0;
    int n=0;while(pendingPath[n] && n<63){q.pkgPath[n]=pendingPath[n];n++;}q.pkgPath[n]=0;
    q.perms=grant;
    call(PKGINSTALL,(u32)&q);
    confirming=0;
    if(q.result==0){
        set_msg("安装完成",0);
        refresh_list();
    }else{
        const char *e="安装失败";
        if(q.result==-3)e="安装失败：同名的包已存在";
        else if(q.result==-1)e="安装失败：文件不是有效的安装包";
        else if(q.result==-2)e="安装失败：清单损坏";
        else if(q.result==-4)e="安装失败：磁盘空间不足";
        else if(q.result==-6)e="安装失败：包内文件过大";
        else if(q.result==-10)e="安装失败：安装位已满";
        set_msg(e,1);
    }
}
static void uninstall(int k){
    static PkgReq q;unsigned i;
    for(i=0;i<sizeof q;i++)((u8*)&q)[i]=0;
    q.mask=(unsigned)k;
    call(PKGUNINSTALL,(u32)&q);
    if(q.result==0){set_msg("已卸载",0);refresh_list();}
    else if(q.result==-8)set_msg("该程序正在运行，请先关闭",1);
    else set_msg("卸载失败",1);
}
// 请求文件浏览对话框：由文件管理器（Atlas）作为服务弹出子窗口，本进程只
// 负责发起请求并轮询结果，不自己实现一套浏览界面。
static int picking;
static void begin_pick(void){
    if(filedlg_open(FILEDLG_PKG,1)!=0){set_msg("无法打开文件浏览",1);return;}
    picking=1;clear_msg();
}
static void poll_pick(void){
    if(!picking)return;
    char path[64];
    int r=filedlg_wait(path,sizeof path);
    if(r==0)return;
    picking=0;
    if(r!=1){set_msg("已取消选择",0);return;}
    static PkgReq q;unsigned i;
    for(i=0;i<sizeof q;i++)((u8*)&q)[i]=0;
    int n=0;while(path[n] && n<63){q.pkgPath[n]=path[n];n++;}q.pkgPath[n]=0;
    call(PKGINSPECT,(u32)&q);
    if(q.result==0)begin_confirm(&q,path);
    else set_msg("所选文件不是有效的 .pkg 安装包",1);
}
static void click(int x,int y){
    if(confirming){
        int w=420,h=248,cx=(PACKW-w)/2,cy=(PACKH-h)/2;
        const unsigned bits[]={PERM_FILES,PERM_ICONS,PERM_TIME,PERM_NET,PERM_REGISTRY};
        int shown=0;
        for(int i=0;i<5;i++){
            if(!(pendPerms&bits[i]))continue;
            if(hit(x,y,cx+20,cy+128+cy0(shown)-2,w-40,24)){grant^=bits[i];return;}
            shown++;
        }
        if(hit(x,y,cx+w-232,cy+h-46,96,34)){confirming=0;return;}
        if(hit(x,y,cx+w-124,cy+h-46,96,34)){do_install();return;}
        return;
    }
    if(hit(x,y,24,PACKH-58,150,42)){begin_pick();return;}
    int yy=82;
    for(int k=0;k<listN;k++){
        if(k<listTop)continue;
        if(k-listTop>3)break;
        if(hit(x,y,PACKW-112,yy+16,72,30)){uninstall(k);return;}
        yy+=68;
    }
}
void app(void){
    target(surface,PACKW,PACKH);
    static WinStyle style={STYLE_FUSED,0xf3f5fa};
    call(STYLE,(u32)&style);
    refresh_list();
    for(;;){
        call(QUERY,(u32)&st);
        poll_pick();
        unsigned e;
        while((e=call(EVENT,0))){
            if(!(e&CLICK))continue;
            click(e&4095,(e>>12)&4095);
        }
        paint();
        call(COMMIT,(u32)surface);
        call(WAIT,0);
    }
}
