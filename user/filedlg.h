#pragma once
// 文件浏览子窗口：由调用进程通过 create_window() 申请一个独立窗口，
// 在里面绘制与文件管理器 Atlas 同款的浏览界面，选完关闭自己并返回路径。
// 它不是一套新的文件管理器实现：目录枚举/路径构造都走同一批 FSTABLE 调用，
// 界面布局与 Atlas 保持一致（工具栏 + 导航栏 + 列表 + 文件名条）。
//
// 用法（调用方进程内）：
//     char path[64];
//     if(file_dialog(PICK_PKG,1,path,sizeof path)==0){ ... 已选中 ... }
enum { PICK_ANY=0, PICK_PKG=1 };
#define FDW PACKW
#define FDH PACKH

static int fd_len(const char *s){int n=0;while(*s++)n++;return n;}
static int fd_low(int c){return c>='A'&&c<='Z'?c+32:c;}
static int fd_cmp(const char *s,const char *t){
    while(*s && fd_low(*s)==fd_low(*t)){s++;t++;}
    return fd_low(*s)-fd_low(*t);
}
static int fd_ends(const char *s,const char *t){
    int n=fd_len(s),m=fd_len(t);
    if(n<m)return 0;
    for(int i=0;i<m;i++)if(s[n-m+i]!=t[i])return 0;
    return 1;
}
static int fd_tw(const char *s,int zh,int asc){
    int w=0;
    for(;*s;s++){u8 c=(u8)*s;if((c&0xc0)==0x80)continue;w+=c>=0x80?zh:asc;}
    return w;
}
// 按字形实际墨迹范围把文字垂直居中放进盒子。
static void fd_mid(int x,int y,int w,int h,const char *s,u32 c,int size){
    static const int inkTop[4]={3,4,6,8};
    static const int inkH[4]={13,16,19,26};
    int ty=y+(h-inkH[size]+1)/2-inkTop[size];
    label(x+(w-label_w(s,size))/2,ty,s,c,size);
}

static FsEntry fd_all[160],fd_view[160];
static int fd_allN,fd_n,fd_sel,fd_top,fd_vol,fd_mode,fd_focus;
static char fd_path[64],fd_filter[20];
static FsReq fd_req;

static void fd_sort(void){
    for(int i=1;i<fd_n;i++){
        FsEntry k=fd_view[i];int j=i;
        while(j>0){
            FsEntry *p=&fd_view[j-1];
            int kd=k.type==FS_DIR,pd=p->type==FS_DIR;
            int before=kd!=pd?pd<kd:fd_cmp(k.name,p->name)<0;
            if(!before)break;
            fd_view[j]=*p;j--;
        }
        fd_view[j]=k;
    }
}
static int fd_match(const char *s){
    if(!fd_filter[0])return 1;
    for(;*s;s++){
        int i=0;while(fd_filter[i] && fd_low(s[i])==fd_low(fd_filter[i]))i++;
        if(!fd_filter[i])return 1;
    }
    return 0;
}
static void fd_filter_view(void){
    fd_n=0;
    for(int i=0;i<fd_allN && fd_n<160;i++){
        FsEntry *e=&fd_all[i];
        if(e->type!=FS_DIR && fd_mode==PICK_PKG && !fd_ends(e->name,".pkg"))continue;
        if(!fd_match(e->name))continue;
        fd_view[fd_n++]=*e;
    }
    fd_sort();
    if(fd_top>fd_n-6)fd_top=fd_n-6;
    if(fd_top<0)fd_top=0;
}
static void fd_load(int vol,int inode){
    fd_vol=vol;fd_allN=0;fd_n=0;fd_sel=-1;fd_top=0;fd_filter[0]=0;fd_path[0]=0;
    unsigned i;for(i=0;i<sizeof fd_req;i++)((u8*)&fd_req)[i]=0;
    fd_req.vol=(u32)vol;fd_req.parent=(u32)inode;
    if(call(FSTABLE,(u32)&fd_req) || fd_req.result<0)return;
    int n=0;
    for(unsigned k=0;k<fd_req.count && n<160;k++)fd_all[n++]=fd_req.entries[k];
    fd_allN=n;
    int m=0;while(fd_req.path[m] && m<63){fd_path[m]=fd_req.path[m];m++;}fd_path[m]=0;
    fd_filter_view();
}
static int fd_up(int *out){
    int n=fd_len(fd_path);
    if(n<=1)return -1;
    while(n>1 && fd_path[n-1]!='/')n--;
    char dir[64];int k=0;
    for(int i=0;i<n;i++)dir[k++]=fd_path[i];
    if(k>1)k--;
    dir[k]=0;
    unsigned i;for(i=0;i<sizeof fd_req;i++)((u8*)&fd_req)[i]=0;
    fd_req.vol=(u32)fd_vol;fd_req.parent=0;
    int node=0;
    const char *p=dir;
    while(*p=='/')p++;
    while(*p){
        char comp[28];int m=0;
        while(*p && *p!='/' && m<27)comp[m++]=*p++;
        comp[m]=0;
        while(*p=='/')p++;
        fd_req.parent=(u32)node;fd_req.count=0;
        if(call(FSTABLE,(u32)&fd_req) || fd_req.result<0)return -1;
        int found=-1;
        for(unsigned k2=0;k2<fd_req.count;k2++)
            if(fd_req.entries[k2].type==FS_DIR && !fd_cmp(fd_req.entries[k2].name,comp)){found=(int)fd_req.entries[k2].inode;break;}
        if(found<0)return -1;
        node=found;
    }
    *out=node;return 0;
}
static int fd_result(char *out,int outLen){
    if(fd_sel<0 || fd_sel>=fd_n)return -1;
    if(fd_view[fd_sel].type==FS_DIR)return -1;
    int n=0;
    if(fd_vol)for(int j=0;j<5;j++)out[n++]="/home"[j];
    for(int i=0;fd_path[i] && n<outLen-30;i++)out[n++]=fd_path[i];
    if(!n || out[n-1]!='/')out[n++]='/';
    const char *nm=fd_view[fd_sel].name;
    for(int i=0;nm[i] && n<outLen-1;i++)out[n++]=nm[i];
    out[n]=0;
    return 0;
}

static void fd_paint(int W,int H){
    box(0,0,W,H,0,WHITE);
    // 工具栏
    box(0,0,W,52,0,0xeef3fa);
    static const int navIds[]={IL_ARROW_LEFT,IL_ARROW_RIGHT,IL_ARROW_UP,IL_REFRESH};
    for(int i=0;i<4;i++)lib_icon(21+i*40,14,navIds[i],24,i<3?INK:0xa9b5c8);
    box(180,8,W-180-232,36,5,WHITE);
    label(196,15,fd_path[0]?fd_path:"/",INK,0);
    box(W-224,8,216,36,5,WHITE);
    lib_icon(W-214,14,IL_SEARCH,24,DIM);
    label(W-186,15,fd_filter[0]?fd_filter:"搜索当前目录",DIM,0);
    box(0,52,W,1,0,LINE);
    // 盘切换行：标题 + 提示在左，两个驱动器分段按钮靠右
    box(0,53,W,32,0,0xfafbfe);
    const char *title=fd_mode==PICK_PKG?"选择 .pkg 安装包":"选择文件";
    label(20,62,title,INK,1);
    label(36+label_w(title,1),64,"单击选中，双击文件夹进入",DIM,0);
    for(int i=0;i<2;i++){
        int bx=W-20-2*112-8+i*(112+8),on=fd_vol==i;
        box(bx,57,112,24,6,on?BLUE:0xe8eef7);
        fd_mid(bx,57,112,24,i?"个人 /home":"系统 /",on?WHITE:INK,0);
    }
    box(0,85,W,1,0,LINE);
    // 列表
    int ly=86;
    label(24,ly+8,"名称",DIM,0);
    label(W-300,ly+8,"类型",DIM,0);
    label(W-120,ly+8,"大小",DIM,0);
    box(0,ly+30,W,1,0,LINE);
    int rows=(H-86-72-32)/34;
    if(rows<1)rows=1;
    int y=ly+34;
    for(int k=0;k<rows && k+fd_top<fd_n;k++){
        int i=k+fd_top;
        FsEntry *e=&fd_view[i];
        if(i==fd_sel)box(10,y-2,W-20,32,5,ACTIVE);
        if(e->type==FS_DIR)icon(24,y+3,3,22);
        else lib_icon(24,y+3,IL_FILE,22,INK);
        label(58,y+6,e->name,INK,0);
        label(W-300,y+6,e->type==FS_DIR?"文件夹":"文件",DIM,0);
        if(e->type!=FS_DIR){
            char sz[24];int n=0;
            unsigned kb=(e->size+1023)/1024;if(!kb)kb=1;
            char t[12];int m=11;t[m]=0;
            do{t[--m]='0'+kb%10;kb/=10;}while(kb);
            while(t[m])sz[n++]=t[m++];
            sz[n++]=' ';sz[n++]='K';sz[n++]='i';sz[n++]='B';sz[n]=0;
            label(W-120,y+6,sz,DIM,0);
        }
        y+=34;
    }
    if(!fd_n)label(W/2-90,ly+120,fd_mode==PICK_PKG?"此文件夹没有 .pkg 文件":"文件夹为空",DIM,0);
    if(fd_n>rows){
        int trackH=rows*34;
        box(W-8,ly+34,5,trackH,2,0xedf0f5);
        int th=trackH*rows/fd_n;if(th<24)th=24;
        int ty=ly+34+(trackH-th)*fd_top/(fd_n-rows>0?fd_n-rows:1);
        box(W-8,ty,5,th,2,0xaeb9c9);
    }
    // 底部：文件名 + 取消/打开
    int by=H-58;
    box(0,by,W,1,0,LINE);
    label(20,by+18,"文件名:",INK,0);
    box(92,by+10,W-92-244,32,5,WHITE);
    if(fd_sel>=0 && fd_sel<fd_n)label(104,by+17,fd_view[fd_sel].name,INK,0);
    else label(104,by+17,fd_mode==PICK_PKG?"请选择一个 .pkg 文件":"请选择一个文件",DIM,0);
    box(W-236,by+10,96,32,6,0xeef2fa);
    fd_mid(W-236,by+10,96,32,"取消",INK,0);
    int can=fd_sel>=0 && fd_sel<fd_n && fd_view[fd_sel].type!=FS_DIR;
    box(W-132,by+10,96,32,6,can?BLUE:0xb8c4d4);
    fd_mid(W-132,by+10,96,32,"打开",WHITE,0);
}
static CursorZone fdz[CURSOR_ZONE_MAX];
static unsigned fdzn;
static void fd_zadd(int x,int y,int w,int h,unsigned role){
    if(fdzn>=CURSOR_ZONE_MAX)return;
    CursorZone *z=&fdz[fdzn++];
    z->x=x;z->y=y;z->w=w;z->h=h;z->role=role;
}
static void fd_cursor_sync(void){
    fdzn=0;
    int W=FDW,H=FDH;
    fd_zadd(21,14,32,32,CF_LINK);
    fd_zadd(61,14,32,32,CF_UNAVAIL);
    fd_zadd(101,14,32,32,CF_LINK);
    fd_zadd(141,14,32,32,CF_LINK);
    fd_zadd(180,8,W-180-232,36,CF_LOC);
    fd_zadd(W-224,8,216,36,CF_TEXT);
    const char *title=fd_mode==PICK_PKG?"选择 .pkg 安装包":"选择文件";
    fd_zadd(36+label_w(title,1),58,230,26,CF_HELP);
    for(int i=0;i<2;i++)fd_zadd(W-20-2*112-8+i*(112+8),57,112,24,CF_LINK);
    int rows=(H-86-72-32)/34;if(rows<1)rows=1;
    for(int k=0;k<rows && k+fd_top<fd_n;k++)fd_zadd(10,118+k*34,W-20,32,CF_LINK);
    if(!fd_n)fd_zadd(W/2-160,206,320,24,CF_HELP);
    int by=H-58;
    int can=fd_sel>=0 && fd_sel<fd_n && fd_view[fd_sel].type!=FS_DIR;
    fd_zadd(W-236,by+10,96,32,CF_LINK);
    fd_zadd(W-132,by+10,96,32,can?CF_LINK:CF_UNAVAIL);
    fd_zadd(92,by+10,W-92-244,32,CF_TEXT);
    cursor_map(fdz,fdzn,0);
}
// 申请子窗口：浏览界面绘制在调用方自己的窗口上（覆盖层 + 遮罩），
// 选完恢复原界面。不占额外槽位，也不需另启动进程。
static int file_dialog(u32 *surf,int mode,int startVol,char *out,int outLen){
    fd_mode=mode?PICK_PKG:PICK_ANY;fd_sel=-1;
    target(surf,FDW,FDH);
    fd_load(startVol?1:0,0);
    fd_cursor_sync();
    for(;;){
        unsigned e;
        while((e=call(EVENT,0))){
            if(e&WHEEL){
                int rows=(FDH-86-72-32)/34;if(rows<1)rows=1;
                if(e&WHEEL_UP)fd_top--;else fd_top++;
                if(fd_top>fd_n-rows)fd_top=fd_n-rows;
                if(fd_top<0)fd_top=0;
                continue;
            }
            if(e&CLICK){
                if(e&RIGHT)continue;
                int x=e&4095,y=(e>>12)&4095;
                int by=FDH-58;
                if(hit(x,y,FDW-236,by+10,96,32))return -1;
                if(hit(x,y,FDW-132,by+10,96,32)){
                    if(fd_result(out,outLen)==0)return 0;
                    continue;
                }
                if(hit(x,y,FDW-20-2*112-8,57,112,24)){if(fd_vol!=0)fd_load(0,0);continue;}
                if(hit(x,y,FDW-20-112,57,112,24)){if(fd_vol!=1)fd_load(1,0);continue;}
                if(hit(x,y,21,14,32,32)||hit(x,y,101,14,32,32)){
                    int inode;
                    if(fd_up(&inode)==0)fd_load(fd_vol,inode);
                    continue;
                }
                if(hit(x,y,141,14,32,32)){fd_load(fd_vol,0);continue;}
                int rows=(FDH-86-72-32)/34;
                if(y>=120 && y<120+rows*34){
                    int n=(y-120)/34+fd_top;
                    if(n>=0 && n<fd_n){
                        if(fd_view[n].type==FS_DIR){
                            if(fd_sel==n)fd_load(fd_vol,(int)fd_view[n].inode);
                            else fd_sel=n;
                        }else fd_sel=n;
                    }
                }
                continue;
            }
            if(e==27)return -1;
            if((e==10||e==13) && fd_result(out,outLen)==0)return 0;
            if(e==8 && fd_filter[0]){int n=fd_len(fd_filter);fd_filter[n-1]=0;fd_filter_view();}
            else if(e>=32 && e<127){
                int n=fd_len(fd_filter);
                if(n<18){fd_filter[n]=(char)e;fd_filter[n+1]=0;fd_filter_view();}
            }
        }
        fd_paint(FDW,FDH);
        call(COMMIT,(u32)surf);
        fd_cursor_sync();
        call(WAIT,0);
    }
}
