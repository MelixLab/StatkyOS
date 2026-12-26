#include "ui.h"
// Settings 0.5. Sidebar + title bar are one chrome surface; content pages live
// on a rounded panel, each with its own heading row and back arrow.
static Stats st;
static u32 surface[SW*SH];
static int nav,page;
static AccountList ulist;
static int udlg;                 // 1 = add account, 2 = delete confirm
static char uname[16],upass[20],uconfirm[16],umsg[120];
static int ufield,arole,umsgErr;
static int slen(const char *s){int n=0;while(s[n])n++;return n;}
static int same(const char *a,const char *b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static const char *role_text(unsigned r){return r==ROLE_SYSTEM?"特殊权限":r==ROLE_ADMIN?"管理员":r==ROLE_USER?"普通用户":"来宾";}
static u32 role_color(unsigned r){return r==ROLE_SYSTEM?0x9a6700:r==ROLE_ADMIN?BLUE:r==ROLE_USER?0x42506a:0x6b7688;}
static u32 role_bg(unsigned r){return r==ROLE_SYSTEM?0xfdf1d6:r==ROLE_ADMIN?0xe7efff:0xedf1f7;}
static const unsigned uroles[4]={ROLE_USER,ROLE_ADMIN,ROLE_SYSTEM,ROLE_GUEST};
static const char *urole_labels[4]={"普通用户","管理员","特殊权限","来宾"};
static const unsigned modes[4][2]={{1024,768},{1152,720},{1280,720},{1280,800}};
static const char *ratios[4]={"4:3","16:10","16:9","16:10"};
#define CHROME 0xf3f5fa
#define BG     0xfbfcfe
#define CARD   0xffffff
#define EDGE   0xdde4ef
#define TRACK  0xdfe5ee
#define OX     206
#define OW     492
#define OY     26

static int put(char *d,int n,const char *s){
    while(*s && n<78)d[n++]=*s++;
    d[n]=0;return n;
}
static int putnum(char *d,int n,unsigned v,const char *unit){
    char b[12];int k=11;b[k]=0;
    do{b[--k]='0'+v%10;v/=10;}while(v);
    return put(d,put(d,n,b+k),unit);
}
static int hex4(char *d,int n,unsigned v){
    const char *h="0123456789ABCDEF";
    for(int i=12;i>=0;i-=4)d[n++]=h[(v>>i)&15];
    d[n]=0;return n;
}
static int mtext(const char *s,int size){
    const int sizes[]={14,16,22,30};
    int count=*(const int*)font,w=sizes[size]+4,h=w+4,x=0;
    const u8 *start=font+4+count*2;
    for(int i=0;i<size;i++)start+=count*(1+(sizes[i]+4)*(sizes[i]+8)/2);
    while(*s){
        const u8 *p=start+glyph(&s)*(1+w*h/2);
        x+=*p++;
    }
    return x;
}
static int res_text(char *d,unsigned w,unsigned h){
    int n=putnum(d,0,w," × ");
    return putnum(d,n,h,"");
}
static void gpu_name(char *d){
    put(d,0,st.gpuName[0]?st.gpuName:"未识别显卡");
}
static void chevron(int x,int y,u32 c){
    line(x,y,x+8,y+8,c);line(x+8,y+8,x,y+16,c);
}
static void back_arrow(int x,int y,u32 c){
    line(x+8,y,x,y+8,c);line(x,y+8,x+8,y+16,c);
}
static void card(int x,int y,int w,int h){
    box(x,y,w,h,12,EDGE);
    box(x+1,y+1,w-2,h-2,11,CARD);
}
static void bar(int x,int y,int w,int h,unsigned used,unsigned total,u32 c){
    box(x,y,w,h,h/2,TRACK);
    if(!total)return;
    int n=total?(int)(used*(unsigned)w/total):0;
    if(n<0)n=0;if(n>w)n=w;
    if(n>0)box(x,y,n,h,h/2,c);
}
// MiB with one decimal place, e.g. "4.5 MiB".
static void fmt_mib(char *out,unsigned kib){
    unsigned t=(kib*10+512)/1024;
    int n=putnum(out,0,t/10,".");
    putnum(out,n,t%10," MiB");
}
static void fmt_sz(char *out,unsigned kib){
    if(kib>=1024)fmt_mib(out,kib);
    else putnum(out,0,kib," KiB");
}
// Content helpers: every coordinate below is relative to the content panel.
static int lab(int x,int y,const char *s,u32 c,int sz){return label(x,y+OY,s,c,sz);}
static void panel(int x,int y,int w,int h){card(x,y+OY,w,h);}
static void meter(int x,int y,int w,int h,unsigned used,unsigned total,u32 c){bar(x,y+OY,w,h,used,total,c);}
static void row(const char *k,const char *v,int i){
    int y=132+i*38;
    lab(OX+20,y,k,DIM,0);
    int tw=mtext(v,0);
    lab(OX+OW-20-tw,y,v,INK,0);
    box(OX+20,y+32+OY,OW-40,1,0,0xeef1f6);
}
static void heading(const char *title,int sub){
    if(sub)back_arrow(208,33,INK);
    label(sub?234:206,26,title,INK,2);
}
static void navcard(int y,int id,const char *title,const char *sub){
    panel(OX,y,OW,62);
    if(id>=0)lib_icon(OX+20,y+19+OY,id,24,INK);
    lab(OX+62,y+12,title,INK,1);
    lab(OX+62,y+34,sub,DIM,0);
    chevron(OX+OW-30,y+23+OY,0x8a99b3);
}
static void sidebar(void){
    const int ys[]={24,72,120,168,216};
    const int ids[]={IL_SETTINGS,IL_MONITOR,IL_HDD,IL_INFO,IL_LOCK};
    const char *items[]={"系统","显示","存储","关于","账户"};
    for(int i=0;i<5;i++){
        int on=(i==0 && nav==0) || (i>0 && nav==i);
        if(on){box(10,ys[i],162,38,10,CARD);box(10,ys[i]+9,3,20,1,BLUE);}
        lib_icon(24,ys[i]+7,ids[i],24,INK);
        label(58,ys[i]+9,items[i],on?INK:0x42506a,1);
    }
    label(22,436,"Statky 设置  0.6",DIM,0);
}
static void system_page(void){
    char gpu[40];
    gpu_name(gpu);
    heading("系统",0);
    navcard(46,IL_MONITOR,"屏幕","显示器、分辨率");
    navcard(118,IL_GAUGE,"图形处理器",gpu);
    navcard(190,IL_DESKTOP,"系统信息","处理器、内存、显卡与存储");
    navcard(262,IL_HDD,"存储","磁盘、分区与系统卷");
    navcard(334,IL_INFO,"关于","版本、驱动与运行状态");
}
static void tile(int x,int y,int id,const char *title,const char *value,const char *sub){
    panel(x,y,240,112);
    lib_icon(x+20,y+14+OY,id,24,INK);
    lab(x+52,y+17,title,DIM,0);
    if(mtext(value,1)<=204){
        lab(x+20,y+52,value,INK,1);
        lab(x+20,y+84,sub,DIM,0);
    }else{
        // Device strings come from the ASCII identification fields.
        char first[80];int i=0,space=0;
        while(value[i] && i<78){
            first[i]=value[i];first[i+1]=0;
            if(mtext(first,0)>204)break;
            if(first[i]==' ')space=i;
            i++;
        }
        if(value[i] && space)i=space;
        first[i]=0;
        lab(x+20,y+49,first,INK,0);
        while(value[i]==' ')i++;
        if(!value[i])lab(x+20,y+79,sub,DIM,0);
        else{
            put(first,0,value+i);
            int n=0;while(first[n])n++;
            while(n && mtext(first,0)>204)first[--n]=0;
            lab(x+20,y+74,first,INK,0);
        }
    }
}
static void about_page(void){
    char gpu[40],res[24],mem[16];
    char v0t[16],v0u[16],v1t[16],v1u[16],s0[40],s1[40],sysline[48];
    gpu_name(gpu);
    res_text(res,st.screenW?st.screenW:WIDTH,st.screenH?st.screenH:HEIGHT);
    putnum(mem,0,(st.memTotalKB?st.memTotalKB:64*1024)/1024," MiB");
    fmt_mib(v0t,st.disk0Total);
    fmt_mib(v0u,st.disk0Total>st.disk0Free?st.disk0Total-st.disk0Free:0);
    fmt_mib(v1t,st.disk1Total);
    fmt_mib(v1u,st.disk1Total>st.disk1Free?st.disk1Total-st.disk1Free:0);
    heading("关于",1);
    tile(OX,44,IL_GAUGE,"处理器",st.cpuModel,"x86-64");
    tile(OX+252,44,IL_DATABASE,"内存",mem,"物理内存");
    tile(OX,168,IL_PROJECTOR,"显卡",st.has3d?st.gpuModel:st.gpuName,st.has3d?"VirGL":"软件合成");
    tile(OX+252,168,IL_HDD,"存储","系统盘 + 个人盘","exFAT 卷  /  MBR 分区");
    panel(OX,292,OW,140);
    lab(OX+20,308,"显示",DIM,0);
    int tw=mtext(res,0);lab(OX+OW-20-tw,308,res,INK,0);
    box(OX+20,340+OY,OW-40,1,0,0xeef1f6);
    put(sysline,0,"Statky 0.4   /   x86   /   BIOS");
    lab(OX+20,350,"系统",DIM,0);
    tw=mtext(sysline,0);lab(OX+OW-20-tw,350,sysline,INK,0);
    box(OX+20,382+OY,OW-40,1,0,0xeef1f6);
    lab(OX+20,392,"存储使用",DIM,0);
    int n=put(s0,0,"系统盘 ");n=put(s0,n,v0u);n=put(s0,n," / ");n=put(s0,n,v0t);
    int m=put(s1,0,"个人盘 ");m=put(s1,m,v1u);m=put(s1,m," / ");m=put(s1,m,v1t);
    int ex=lab(OX+20+96,392,s0,INK,0);
    lab(ex+24,392,s1,INK,0);
}
static void display_page(void){
    char res[24];
    res_text(res,st.screenW?st.screenW:WIDTH,st.screenH?st.screenH:HEIGHT);
    heading("显示",1);
    panel(OX,40,222,344);
    lib_icon(OX+20,56+OY,IL_GAUGE,24,INK);lab(OX+54,60,"图形处理器",DIM,0);
    lab(OX+20,98,st.gpuName[0]?st.gpuName:"未识别",INK,1);
    const char *k[]={"当前分辨率","驱动","加速","调整分辨率"};
    const char *v[]={res,"Canvas.skd",st.gpuAccel?"SVGA 命令队列":"线性帧缓冲",st.gpuResize?"可用":"不可用"};
    for(int i=0;i<4;i++){
        int y=136+i*58;
        lab(OX+20,y,k[i],DIM,0);
        lab(OX+20,y+22,v[i],INK,1);
    }
    lab(OX+246,48,"分辨率",INK,1);
    lab(OX+246,76,"选择后立即应用，桌面自动重排",DIM,0);
    for(int j=0;j<4;j++){
        int y=106+j*74;
        int cur=st.screenW==modes[j][0] && st.screenH==modes[j][1];
        panel(OX+246,y,246,62);
        if(cur){box(OX+247,y+1+OY,244,60,11,0xe7efff);box(OX+247,y+12+OY,3,36,1,BLUE);}
        char r[24];res_text(r,modes[j][0],modes[j][1]);
        lab(OX+266,y+10,r,cur?BLUE:INK,1);
        lab(OX+266,y+34,ratios[j],DIM,0);
        if(cur)lab(OX+438,y+22,"当前",BLUE,0);
    }
    if(!st.gpuResize)lab(OX+246,412,"当前显示驱动不支持在线切换分辨率。",0xb62640,0);
}
static void gpu_page(void){
    char info[24],res[24],vram[24];
    heading("图形处理器",1);
    panel(OX,40,OW,300);
    lib_icon(OX+20,58+OY,IL_PROJECTOR,36,INK);
    lab(OX+68,62,"图形处理器",DIM,0);
    lab(OX+68,90,st.gpuName[0]?st.gpuName:"未识别",INK,2);
    box(OX+20,124+OY,OW-40,1,0,0xeef1f6);
    if(st.gpuName[0]){
        int n=hex4(info,0,st.gpuVendor);info[n++]=':';info[n]=0;hex4(info,n,st.gpuDevice);
    }else put(info,0,"--");
    res_text(res,st.screenW?st.screenW:WIDTH,st.screenH?st.screenH:HEIGHT);
    if(st.gpuVramKB>=1024)putnum(vram,0,st.gpuVramKB/1024," MiB");
    else putnum(vram,0,st.gpuVramKB," KiB");
    const char *k[]={"厂商 / 设备","显存","加速","驱动","当前分辨率"};
    const char *v[]={info,vram,st.gpuAccel?"SVGA 命令队列":"线性帧缓冲","Canvas.skd",res};
    row(k[0],v[0],0);
    int i;
    for(i=1;i<5;i++){
        int y=132+i*38;
        lab(OX+20,y,k[i],DIM,0);
        int tw=mtext(v[i],0);lab(OX+OW-20-tw,y,v[i],INK,0);
        box(OX+20,y+30+OY,OW-40,1,0,0xeef1f6);
    }
    lab(OX+20,376,st.has3d?"桌面使用软件合成，3D 应用可使用 VirGL 加速。":"桌面使用软件合成。",DIM,0);
}
static void drive_card(int y,int vol,u32 c){
    unsigned total=vol?st.disk1Total:st.disk0Total;
    unsigned free=vol?st.disk1Free:st.disk0Free;
    unsigned used=total>free?total-free:0;
    char t[16],u[16],f[16],line[72];
    fmt_mib(t,total);fmt_mib(u,used);fmt_mib(f,free);
    panel(OX,y,OW,106);
    lib_icon(OX+20,y+24+OY,IL_HDD,36,INK);
    lab(OX+68,y+14,vol?"个人 /home":"系统 /",INK,2);
    meter(OX+68,y+54,404,8,used,total,c);
    int n=put(line,0,"已使用 ");n=put(line,n,u);n=put(line,n,"   共 ");n=put(line,n,t);
    lab(OX+68,y+74,line,DIM,0);
    char fl[24];int k=put(fl,0,f);k=put(fl,k," 可用");
    int tw=mtext(fl,0);
    lab(OX+OW-20-tw,y+74,fl,DIM,0);
}
static void storage_page(void){
    char b[16];
    heading("存储",1);
    static DiskList disks;
    call(DISK_LIST,(u32)&disks);
    if(disks.count!=2 || !disks.entries[0].mounted || !disks.entries[1].mounted || disks.entries[1].slot!=1){
        for(unsigned i=0;i<disks.count && i<6;i++){
            DiskEntry *d=&disks.entries[i];int y=42+60*i;
            char size[24],model[23];disk_capacity(size,d->mib);
            memcpy(model,d->model,22);model[22]=0;
            panel(OX,y,OW,54);
            lab(OX+16,y+16,d->mounted?volume_title(d->slot):d->slot>=128?"仅识别":"未挂载",INK,0);
            lab(OX+154,y+16,model,DIM,0);
            lab(OX+OW-18-mtext(size,0),y+16,size,BLUE,0);
        }
        if(disks.count>6)lab(OX+16,410,"在文件管理器中查看全部磁盘",DIM,0);
        return;
    }
    drive_card(40,0,BLUE);
    drive_card(156,1,GREEN);
    unsigned total=st.disk0Total;
    unsigned used=total>st.disk0Free?total-st.disk0Free:0;
    panel(OX,272,OW,158);
    lab(OX+20,288,"系统盘占用",INK,1);
    meter(OX+20,318,OW-40,8,used,total,BLUE);
    const char *names[]={"系统文件","应用程序","设备驱动","空闲"};
    unsigned vals[4]={(st.systemBytes+1023)/1024,(st.appsBytes+1023)/1024,(st.driversBytes+1023)/1024,st.disk0Free};
    const u32 cols[4]={0x5577dd,0x2f6fe8,0x48a889,TRACK};
    for(int i=0;i<4;i++){
        int y=344+i*21;
        box(OX+22,y+5+OY,8,8,2,cols[i]);
        lab(OX+40,y,names[i],DIM,0);
        fmt_sz(b,vals[i]);
        int w=mtext(b,0);
        lab(OX+OW-20-w,y,b,INK,0);
    }
}
static void multitask_page(void){
    heading("多任务处理",1);
    const char *k[]={"窗口切换","隐藏窗口","底部停靠","自动恢复","进程隔离"};
    const char *v[]={
        "Tab 键在已隐藏的应用间切换",
        "Esc 隐藏当前窗口，进程继续运行",
        "点击图标切换或重新启动应用",
        "Beacon 守护进程监视无响应与异常",
        "每个应用使用独立地址空间"};
    panel(OX,40,OW,344);
    for(int i=0;i<5;i++){
        int y=62+i*62;
        lab(OX+20,y,k[i],INK,1);
        lab(OX+20,y+22,v[i],DIM,0);
        if(i<4)box(OX+20,y+48+OY,OW-40,1,0,0xeef1f6);
    }
}
// ---- Accounts (Windows-style user tiers) ----------------------------------
#define UDW 408
#define UDH 328
static int user_deletable(AccountInfo *a){
    if(a->flags&ACCT_BUILTIN)return 0;
    if(same(a->name,st.sessionName))return 0;
    if(a->role>=ROLE_ADMIN && st.acctAdmins<=1)return 0;
    return 1;
}
static void accounts_page(void){
    call(USERS,(u32)&ulist);
    int acctN=0,adminN=0;
    for(int i=0;i<MAXACCT;i++){
        if(!ulist.item[i].name[0])continue;
        acctN++;
        if(ulist.item[i].role>=ROLE_ADMIN)adminN++;
    }
    heading("账户",1);
    panel(OX,32,OW,42);
    char line[100];
    int n=put(line,0,"当前会话  ");n=put(line,n,st.sessionName);
    n=put(line,n,"  ·  ");n=put(line,n,role_text(st.sessionRole));
    n=put(line,n,"      账户 ");n=putnum(line,n,(unsigned)acctN,"");
    n=put(line,n,"  ·  管理员 ");n=putnum(line,n,(unsigned)adminN,"");
    lab(OX+16,44,line,INK,0);
    int k=0;
    for(int i=0;i<MAXACCT;i++){
        AccountInfo *a=&ulist.item[i];
        if(!a->name[0])continue;
        int ry=78+k*38+OY;
        card(OX,ry,OW,34);
        u32 rc=role_color(a->role);
        box(OX+12,ry+7,20,20,10,rc);
        char ini[2]={a->name[0],0};
        int iw=mtext(ini,0);
        label(OX+12+(20-iw)/2,ry+8,ini,WHITE,0);
        int nx=label(OX+42,ry+5,a->name,INK,1);
        if(same(a->name,st.sessionName))label(nx+10,ry+7,"当前会话",BLUE,0);
        const char *rt=role_text(a->role);
        int tw=mtext(rt,0);
        box(OX+278,ry+7,tw+16,20,10,role_bg(a->role));
        label(OX+286,ry+8,rt,rc,0);
        if(a->flags&ACCT_BUILTIN)label(OX+366,ry+7,"内置",DIM,0);
        if(user_deletable(a))label(OX+OW-52,ry+7,"删除",0xc32943,0);
        k++;
    }
    int by=378+OY;
    int can=st.sessionRole>=ROLE_ADMIN;
    box(OX,by,OW,30,10,can?BLUE:0xdfe6f2);
    const char *al="+  添加账户";int aw=mtext(al,0);
    label(OX+(OW-aw)/2,by+6,al,can?WHITE:0x8b96a8,0);
    if(umsg[0])lab(OX,412,umsg,umsgErr?0xc32943:0x0f7b0f,0);
    else lab(OX,412,"普通用户只能管理自己的文件；管理员可取得所有权；特殊权限可管理系统对象。",DIM,0);
}
static void accounts_click(int x,int y){
    int k=0;
    for(int i=0;i<MAXACCT;i++){
        AccountInfo *a=&ulist.item[i];
        if(!a->name[0])continue;
        int ry=78+k*38+OY;
        if(hit(x,y,OX+OW-72,ry+2,72,30)){
            if(user_deletable(a)){
                int j=0;while(a->name[j] && j<15){uconfirm[j]=a->name[j];j++;}uconfirm[j]=0;
                udlg=2;umsg[0]=0;umsgErr=0;
            }
            return;
        }
        k++;
    }
    if(hit(x,y,OX,378+OY,OW,30)){
        if(st.sessionRole<ROLE_ADMIN){put(umsg,0,"需要管理员或特殊权限才能管理账户。");umsgErr=1;return;}
        udlg=1;uname[0]=upass[0]=0;ufield=0;arole=ROLE_USER;umsg[0]=0;umsgErr=0;
    }
}
static void submit_add(void){
    AccountReq r;u8 *b=(u8*)&r;for(unsigned i=0;i<sizeof r;i++)b[i]=0;
    for(int i=0;i<15 && uname[i];i++)r.name[i]=uname[i];
    for(int i=0;i<ACCT_MAX_PASS-1 && upass[i];i++)r.password[i]=upass[i];
    r.role=(unsigned)arole;r.result=-1;
    call(USERADD,(u32)&r);
    if(r.result==0){
        int n=put(umsg,0,"已创建账户 ");n=put(umsg,n,uname);
        n=put(umsg,n,"（");n=put(umsg,n,role_text((unsigned)arole));n=put(umsg,n,"）");
        umsgErr=0;udlg=0;
    }else{
        if(r.result==-2)put(umsg,0,"账户表已满，无法再创建。");
        else put(umsg,0,"创建失败：需管理员权限、名称有效且唯一。");
        umsgErr=1;
    }
}
static void submit_del(void){
    AccountReq r;u8 *b=(u8*)&r;for(unsigned i=0;i<sizeof r;i++)b[i]=0;
    for(int i=0;i<15 && uconfirm[i];i++)r.name[i]=uconfirm[i];
    r.result=-1;
    call(USERDEL,(u32)&r);
    if(r.result==0){int n=put(umsg,0,"已删除账户 ");put(umsg,n,uconfirm);umsgErr=0;}
    else{put(umsg,0,"删除失败：不能删除内置账户、当前会话或最后一个管理员。");umsgErr=1;}
    udlg=0;
}
static void udlg_key(unsigned e){
    if(udlg==1){
        if(e==27){udlg=0;umsg[0]=0;return;}
        if(e==10 || e==13){submit_add();return;}
        if(e==9){ufield^=1;return;}
        char *buf=ufield?upass:uname;int max=ufield?ACCT_MAX_PASS-1:15;int n=slen(buf);
        if(e==8 && n)buf[n-1]=0;
        else if(e>=32 && e<127 && n<max){buf[n]=(char)e;buf[n+1]=0;}
    }else if(udlg==2){
        if(e==27){udlg=0;return;}
        if(e==10 || e==13)submit_del();
    }
}
static void udlg_field(int x,int y,int w,const char *val,int pw,int focus){
    box(x-1,y-1,w+2,38,9,focus?BLUE:0xcfd8e6);
    box(x+1,y+1,w-2,34,8,WHITE);
    char tmp[24];int n=0;
    while(val[n] && n<22){tmp[n]=pw?'*':val[n];n++;}
    if(focus && n<22)tmp[n++]='_';
    tmp[n]=0;
    label(x+12,y+9,tmp,INK,0);
}
static void udlg_click(int x,int y){
    if(udlg==1){
        int W=UDW,H=UDH,mx=(SW-W)/2,my=(SH-H)/2;
        if(hit(x,y,mx+24,my+84,360,34)){ufield=0;return;}
        if(hit(x,y,mx+24,my+148,360,34)){ufield=1;return;}
        for(int i=0;i<4;i++){
            if(hit(x,y,mx+24+i*86,my+210,82,30)){
                if(i==2 && st.sessionRole<ROLE_SYSTEM)return;
                arole=(int)uroles[i];return;
            }
        }
        if(hit(x,y,mx+W-24-96,my+274,96,34)){submit_add();return;}
        if(hit(x,y,mx+W-24-96-8-96,my+274,96,34)){udlg=0;umsg[0]=0;return;}
    }else if(udlg==2){
        int W=372,H=180,mx=(SW-W)/2,my=(SH-H)/2;
        if(hit(x,y,mx+W-24-96,my+H-50,96,34)){submit_del();return;}
        if(hit(x,y,mx+W-24-96-8-96,my+H-50,96,34)){udlg=0;return;}
    }
}
static void draw_udlg(void){
    if(udlg==1){
        int W=UDW,H=UDH,mx=(SW-W)/2,my=(SH-H)/2;
        box(mx-2,my-2,W+4,H+4,14,0xd6dfee);
        box(mx,my,W,H,13,CARD);
        label(mx+24,my+18,"添加账户",INK,1);
        label(mx+24,my+62,"用户名",DIM,0);
        udlg_field(mx+24,my+84,360,uname,0,ufield==0);
        label(mx+24,my+126,"密码",DIM,0);
        udlg_field(mx+24,my+148,360,upass,1,ufield==1);
        label(mx+24,my+190,"账户类型",DIM,0);
        for(int i=0;i<4;i++){
            int cx=mx+24+i*86,cy=my+210;
            int dis=(i==2 && st.sessionRole<ROLE_SYSTEM);
            int on=arole==(int)uroles[i];
            box(cx,cy,82,30,8,on?BLUE:0xeef2f8);
            int tw=mtext(urole_labels[i],0);
            label(cx+(82-tw)/2,cy+6,urole_labels[i],on?WHITE:(dis?0xaab4c4:0x42506a),0);
        }
        if(umsg[0])label(mx+24,my+250,umsg,umsgErr?0xc32943:0x0f7b0f,0);
        else label(mx+24,my+250,st.sessionRole>=ROLE_SYSTEM?"特殊权限可管理系统保护对象":"特殊权限账户仅可由特殊权限账户创建",DIM,0);
        int bx=mx+W-24-96-8-96;
        box(bx,my+274,96,34,9,0xeef2f8);
        int tw=mtext("取消",0);label(bx+(96-tw)/2,my+281,"取消",INK,0);
        box(mx+W-24-96,my+274,96,34,9,BLUE);
        tw=mtext("创建",0);label(mx+W-24-96+(96-tw)/2,my+281,"创建",WHITE,0);
    }else if(udlg==2){
        int W=372,H=180,mx=(SW-W)/2,my=(SH-H)/2;
        box(mx-2,my-2,W+4,H+4,14,0xd6dfee);
        box(mx,my,W,H,13,CARD);
        label(mx+24,my+18,"删除账户",INK,1);
        char q[80];int n=put(q,0,"确定要删除账户 “");
        n=put(q,n,uconfirm);n=put(q,n,"” 吗？");
        label(mx+24,my+64,q,INK,0);
        label(mx+24,my+90,"该账户创建的文件仍保留原所有者。",DIM,0);
        int bx=mx+W-24-96-8-96;
        box(bx,my+H-50,96,34,9,0xeef2f8);
        int tw=mtext("取消",0);label(bx+(96-tw)/2,my+H-43,"取消",INK,0);
        box(mx+W-24-96,my+H-50,96,34,9,0xc32943);
        tw=mtext("删除",0);label(mx+W-24-96+(96-tw)/2,my+H-43,"删除",WHITE,0);
    }
}
// Page transitions: the content sheet fades in and slides a few pixels from
// the right, while chrome and sidebar stay put.
#define ANIM_T 16
static unsigned switchAt,animStart;
static unsigned ease_out(unsigned t){
    // cubic ease-out, 0..256
    unsigned v=256-t;
    return 256-v*v*v/65536;
}
static void animate(void){
    if(!switchAt)return;
    unsigned t=st.uptime-animStart;
    unsigned e=t>=ANIM_T?256:ease_out(t*256/ANIM_T);
    int dx=(int)((256-e)*22/256);
    for(int y=0;y<SH;y++){
        u32 *row=surface+y*SW;
        if(dx){
            for(int x=SW-1;x>=182+dx;x--)row[x]=row[x-dx];
            for(int x=182;x<182+dx;x++)row[x]=BG;
        }
        if(e<256){
            for(int x=182;x<SW;x++)row[x]=mix(BG,row[x],e);
        }
    }
    if(e>=256)switchAt=0;
}
static void paint(void){
    // Fused chrome: the sidebar colour continues into the title bar drawn by
    // Prism, and the content panel is one rounded sheet below it.
    box(0,0,SW,SH,0,CHROME);
    box(182,0,SW-182,SH,14,BG);
    sidebar();
    if(nav==0 && page==0)system_page();
    else if(nav==1 || page==1)display_page();
    else if(nav==2 || page==4)storage_page();
    else if(nav==3 || page==5)about_page();
    else if(nav==4 || page==6)accounts_page();
    else if(page==2)gpu_page();
    else multitask_page();
    animate();
    if(udlg)draw_udlg();
}
static void go(int n,int p){
    if(nav==n && page==p)return;
    nav=n;page=p;
    switchAt=1;animStart=st.uptime;
}
    static WinStyle style={STYLE_FUSED,CHROME,0};
void app(void){
    target(surface,SW,SH);
    call(STYLE,(u32)&style);
    nav=0;page=0;
    for(;;){
        call(QUERY,(u32)&st);
        unsigned e;
        while((e=call(EVENT,0))){
            if(udlg){
                if(e&CLICK)udlg_click(e&4095,(e>>12)&4095);
                else{unsigned k=e&0xff;if(k)udlg_key(k);}
                continue;
            }
            if(!(e&CLICK))continue;
            int x=e&4095,y=(e>>12)&4095;
            if(x<182){
                if(hit(x,y,10,24,164,38))go(0,0);
                else if(hit(x,y,10,72,164,38))go(1,0);
                else if(hit(x,y,10,120,164,38))go(2,0);
                else if(hit(x,y,10,168,164,38))go(3,0);
                else if(hit(x,y,10,216,164,38))go(4,0);
                continue;
            }
            if(nav>0 && nav!=1 && nav!=4)continue;
            if(page>0 || nav==1 || nav==4){
                if(hit(x,y,200,16,40,34))go(0,0);
                else if(nav==4)accounts_click(x,y);
                else if((page==1 || nav==1) && st.gpuResize){
                    for(int k=0;k<4;k++) if(hit(x,y,OX+246,106+OY+k*74,246,62)){
                        unsigned w=modes[k][0],h=modes[k][1];
                        if(st.screenW!=w || st.screenH!=h){call(SETMODE,w|(h<<16));call(QUERY,(u32)&st);}
                    }
                }
                continue;
            }
            if(hit(x,y,OX,46+OY,OW,62))go(0,1);
            else if(hit(x,y,OX,118+OY,OW,62))go(0,2);
            else if(hit(x,y,OX,190+OY,OW,62))go(0,3);
            else if(hit(x,y,OX,262+OY,OW,62))go(0,4);
            else if(hit(x,y,OX,334+OY,OW,62))go(0,5);
        }
        paint();
        call(COMMIT,(u32)surface);
        if(!switchAt)call(WAIT,0);
    }
}
