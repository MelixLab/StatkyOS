// Package.stx — 包管理中心（slot 11）。列出已安装的包，通过系统文件选择器
// （Atlas.stx 的选择模式）挑选 .pkg，确认权限后安装，也可以卸载和改权限。
// 画进 PKGSURF（本任务 slab 尾部），合成器零拷贝读取。
#include "ui.h"
#include "filedlg.h"
static u32 *const surface=(void*)PKGSURF;
static Stats st;
static int AW=PACKW,AH=PACKH;
static int listTop,hover,msgTone;
static char msg[72];
static struct {char name[28],version[16],id[28];unsigned granted,perms,running;} list[PKG_MAX];
static int listN;

// 安装确认对话框的状态。
static int confirming,grant;
static char pendingPath[64];
static char pendName[28],pendVersion[16],pendId[28];
static unsigned pendPerms;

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
    int ty=y+(h-inkH[size]+1)/2-inkTop[size];
    label(x+(w-label_w(s,size))/2,ty,s,c,size);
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
    box(24,y,AW-48,60,12,on?0xe8f0fe:0xf5f8fd);
    lib_icon(40,y+18,IL_PUZZLE,24,BLUE);
    label(76,y+9,list[k].name,INK,1);
    char sub[64];int n=0;
    if(list[k].version[0]){const char *v=list[k].version;while(*v&&n<20)sub[n++]=*v++;if(n<60)sub[n++]=' ';}
    char pt[48];perms_text(pt,sizeof pt,list[k].granted);
    for(int i=0;pt[i]&&n<60;i++)sub[n++]=pt[i];
    sub[n]=0;
    label(76,y+31,sub,DIM,0);
    if(list[k].running)label(AW-232,y+9,"运行中",0x0f7b32,0);
    // 卸载按钮
    box(AW-112,y+16,72,30,9,on?0xf0d6dc:0xf7e8ec);
    mid_label(AW-112,y+16,72,30,"卸载",0xa32a3c,0);
}
static const int CF_W=440,CF_H=308;
static int cf_x(void){return (AW-CF_W)/2;}
static int cf_y(void){return (AH-CF_H)/2;}
static int cf_perm0(void){return cf_y()+158;}
static int cf_btny(void){return cf_y()+CF_H-50;}
static void paint_confirm(void){
    int x=cf_x(),y=cf_y(),w=CF_W,h=CF_H;
    // 柔和阴影（白色背景上预混合的浅灰层）
    for(int i=5;i>=1;i--)box(x-i,y-i+3,w+2*i,h+2*i,12+i,mix(WHITE,0x1a2b4a,4+(5-i)*6));
    // 卡片 + 标题栏
    box(x,y,w,h,12,WHITE);
    box(x,y,w,42,12,0xf3f5fa);
    box(x,y+30,w,12,0,0xf3f5fa);
    box(x,y+41,w,1,0,LINE);
    label(x+18,y+13,"安装包",INK,1);
    if(pendName[0])label(x+w-22-label_w(pendName,0),y+15,pendName,DIM,0);
    // 包信息
    label(x+24,y+60,pendName[0]?pendName:pendId,INK,2);
    if(pendVersion[0])label(x+24,y+90,pendVersion,DIM,0);
    box(x+24,y+118,w-48,1,0,LINE);
    label(x+24,y+130,"该程序申请以下权限：",INK,0);
    const char *names[]={"读写自己的文件","读取系统图标","读取系统时间","网络访问","注册文件关联"};
    const unsigned bits[]={PERM_FILES,PERM_ICONS,PERM_TIME,PERM_NET,PERM_REGISTRY};
    int cy=cf_perm0(),shown=0;
    for(int i=0;i<5;i++){
        if(!(pendPerms&bits[i]))continue;
        int on=(grant&bits[i])!=0,py=cy+shown*26;
        if(on){
            box(x+24,py,18,18,5,BLUE);
            // 2px 细对勾
            for(int d=0;d<2;d++){
                line(x+28,py+9+d,x+32,py+13+d,WHITE);
                line(x+32,py+12+d,x+38,py+5+d,WHITE);
            }
        }else{
            box(x+24,py,18,18,5,0xc3cedd);
            box(x+25,py+1,16,16,4,WHITE);
        }
        label(x+52,py+1,names[i],INK,0);
        shown++;
    }
    if(!shown)label(x+52,cy+1,"无",DIM,0);
    // 底部按钮区
    int by=cf_btny();
    box(x+1,y+h-64,w-2,1,0,0xe5e8ee);
    box(x+w-232,by,96,34,6,0xeef2fa);
    mid_label(x+w-232,by,96,34,"取消",INK,0);
    box(x+w-124,by,96,34,6,BLUE);
    mid_label(x+w-124,by,96,34,"安装",WHITE,0);
}
static void paint(void){
    box(0,0,AW,AH,0,WHITE);
    label(24,16,"包管理中心",INK,2);
    label(24,50,"已安装的程序（.pkg）",DIM,0);
    int y=82;
    for(int k=0;k<listN;k++){
        if(k<listTop)continue;
        if(k-listTop>3)break;
        paint_row(k,y);y+=68;
    }
    if(!listN){
        lib_icon(AW/2-24,140,IL_PUZZLE,48,0xc9d5ea);
        label(AW/2-136,200,"还没有安装包。点“安装 .pkg”从个人盘选择。",DIM,0);
    }
    box(0,AH-72,AW,1,0,LINE);
    box(24,AH-58,150,42,11,BLUE);
    mid_label(24,AH-58,150,42,"安装 .pkg",WHITE,1);
    if(msg[0])label(190,AH-46,msg,msgTone?0xbb274b:0x0f7b32,0);
    else label(190,AH-46,".pkg 文件放在个人卷 /home",DIM,0);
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
// 请求一个独立的文件浏览子窗口（自己进程内 create_window 开出），
// 选完它自己关闭并把路径交回，不占用调用方主窗口。
static void begin_pick(void){
    paint();
    call(COMMIT,(u32)surface);
    char path[64];
    if(file_dialog(surface,PICK_PKG,1,path,sizeof path)!=0){
        set_msg("已取消选择",0);
        call(QUERY,(u32)&st);
        return;
    }
    static PkgReq q;unsigned i;
    for(i=0;i<sizeof q;i++)((u8*)&q)[i]=0;
    int n=0;while(path[n] && n<63){q.pkgPath[n]=path[n];n++;}q.pkgPath[n]=0;
    call(PKGINSPECT,(u32)&q);
    if(q.result==0)begin_confirm(&q,path);
    else set_msg("所选文件不是有效的 .pkg 安装包",1);
}
static void click(int x,int y){
    if(confirming){
        int cx=cf_x();
        const unsigned bits[]={PERM_FILES,PERM_ICONS,PERM_TIME,PERM_NET,PERM_REGISTRY};
        int shown=0;
        for(int i=0;i<5;i++){
            if(!(pendPerms&bits[i]))continue;
            if(hit(x,y,cx+20,cf_perm0()+shown*26-2,CF_W-40,24)){grant^=bits[i];return;}
            shown++;
        }
        int by=cf_btny();
        if(hit(x,y,cx+CF_W-232,by,96,34)){confirming=0;return;}
        if(hit(x,y,cx+CF_W-124,by,96,34)){do_install();return;}
        return;
    }
    if(hit(x,y,24,AH-58,150,42)){begin_pick();return;}
    int yy=82;
    for(int k=0;k<listN;k++){
        if(k<listTop)continue;
        if(k-listTop>3)break;
        if(hit(x,y,AW-112,yy+16,72,30)){uninstall(k);return;}
        yy+=68;
    }
}
static CursorZone pcz[CURSOR_ZONE_MAX];
static void pz_add(int *n,int x,int y,int w,int h,unsigned role){
    if(*n>=CURSOR_ZONE_MAX)return;
    CursorZone *z=&pcz[(*n)++];
    z->x=x;z->y=y;z->w=w;z->h=h;z->role=role;
}
static void package_cursor_sync(void){
    int n=0;
    if(confirming){
        int cx=cf_x();
        const unsigned bits[]={PERM_FILES,PERM_ICONS,PERM_TIME,PERM_NET,PERM_REGISTRY};
        int shown=0;
        for(int i=0;i<5;i++){
            if(!(pendPerms&bits[i]))continue;
            pz_add(&n,cx+20,cf_perm0()+shown*26-2,CF_W-40,24,CF_LINK);
            shown++;
        }
        int by=cf_btny();
        pz_add(&n,cx+CF_W-232,by,96,34,CF_LINK);
        pz_add(&n,cx+CF_W-124,by,96,34,CF_LINK);
    }else{
        pz_add(&n,24,AH-58,150,42,CF_LINK);
        int yy=82;
        for(int k=0;k<listN;k++){
            if(k<listTop)continue;
            if(k-listTop>3)break;
            pz_add(&n,AW-112,yy+16,72,30,CF_LINK);
            yy+=68;
        }
    }
    cursor_map(pcz,(unsigned)n,0);
}
void app(void){
    target(surface,AW,AH);
    static WinStyle style={STYLE_FUSED,0xf3f5fa,0};
    call(STYLE,(u32)&style);
    refresh_list();
    for(;;){
        if(client_sync(&AW,&AH))target(surface,AW,AH);
        call(QUERY,(u32)&st);
        unsigned e;
        while((e=call(EVENT,0))){
            if(e&RESIZED){if(client_sync(&AW,&AH))target(surface,AW,AH);continue;}
            if(!(e&CLICK))continue;
            click(e&4095,(e>>12)&4095);
        }
        paint();
        call(COMMIT,(u32)surface);
        package_cursor_sync();
        call(WAIT,0);
    }
}
