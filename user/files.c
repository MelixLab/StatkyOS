#include "ui.h"
// Atlas 0.5: file manager over the StatFS volumes (real MBR partitions).
enum { HOME=0,ROWS=7 };
static FsReq req;
static u32 surface[FW*FH];
static Volume vols[2];
static FsEntry list[256];
static int count,selected=-1,editing,field,confirm,error,page,sort,searching;
static int atHome=1,vol,cur;        /* current volume and directory inode */
static int histVol[64],histInode[64],index,top;
static char path[64];
static int newKind;                 /* 0=edit existing, 1=new file, 2=new dir */
static int editInode,editParent;
static char editName[28],editText[4000];
static int editSize;
static char filter[21];
// Right-click menu and "open with" chooser.
static int menu,menuX,menuY;
static int owFor=-1,owSel;
static int alwaysOpen;
static struct { char ext[8]; unsigned app; unsigned chosen; } assoc[16];
static int assocCount;
static const char *errors[]={"","请输入有效名称","名称已存在","磁盘写入失败","目录已满","请先启动应用","请先清空该文件夹","名称过长","磁盘不可用","写入超出 4000 字节"};

static int length(const char *s){int n=0;while(*s++)n++;return n;}
static int lower(int c){return c>='A'&&c<='Z'?c+32:c;}
static int compare(const char *s,const char *t){
    while(*s && lower(*s)==lower(*t)){s++;t++;}
    return lower(*s)-lower(*t);
}
static int contains(const char *s){
    if(!*filter)return 1;
    for(;*s;s++){
        int i=0;while(filter[i] && lower(s[i])==lower(filter[i]))i++;
        if(!filter[i])return 1;
    }
    return 0;
}
static void copyb(void *d,const void *s,unsigned n){
    asm volatile("rep movsb":"+D"(d),"+S"(s),"+c"(n)::"memory");
}
// Icon id of a module file, matching the icons used on the desktop dock and task list.
static int app_icon(const char *name){
    static const char *mods[]={"Dwm.exe","Pulse.exe","Memo.exe","Atlas.exe","Beacon.exe","Settings.exe","Tools.exe","Viewer.exe","Desktop.exe"};
    static const int ids[]={0,1,2,3,6,8,9,5,3};
    for(int i=0;i<9;i++)if(!compare(name,mods[i]))return ids[i];
    return 5;
}
static int launch_id(const char *name){
    if(!compare(name,"Pulse.exe"))return 1;
    if(!compare(name,"Memo.exe"))return 2;
    if(!compare(name,"Settings.exe"))return 5;
    if(!compare(name,"Tools.exe"))return 6;
    return -1;
}
static int ends(const char *s,const char *t){
    int n=length(s),m=length(t);
    if(n<m)return 0;
    for(int i=0;i<m;i++)if(s[n-m+i]!=t[i])return 0;
    return 1;
}
static void stat_vol(int v){
    req.vol=v;req.result=0;
    if(call(FSSTAT,(u32)&req))return;
    vols[v]=req.volume;
}
static int cmp_entry(const FsEntry *a,const FsEntry *b){
    int da=a->type==FS_DIR,db=b->type==FS_DIR;
    if(da!=db)return db-da;
    if(sort==2 && a->size!=b->size)return a->size>b->size?1:-1;
    int c=compare(a->name,b->name);
    return sort==1?-c:c;
}
static void order(void){
    for(int i=1;i<count;i++){
        FsEntry key=list[i];int j=i;
        while(j>0 && cmp_entry(&key,&list[j-1])<0){list[j]=list[j-1];j--;}
        list[j]=key;
    }
}
static void take_entries(void){
    count=0;
    for(int i=0;i<(int)req.count && i<256;i++){
        if(!contains(req.entries[i].name))continue;
        if(count<256)list[count++]=req.entries[i];
    }
    order();
    if(page*ROWS>=count)page=count?(count-1)/ROWS:0;
}
static void reload(void){
    stat_vol(vol);
    req.vol=vol;req.parent=cur;req.count=0;req.result=0;
    if(call(FSTABLE,(u32)&req) || req.result<0){count=0;error=8;return;}
    copyb(path,req.path,64);
    take_entries();
}
static void navigate(int v,int inode,int push){
    if(v<0 || v>1)return;
    if(push && (atHome || v!=vol || inode!=cur)){
        if(index==63){for(int i=0;i<63;i++){histVol[i]=histVol[i+1];histInode[i]=histInode[i+1];}index--;}
        histVol[++index]=vol;histInode[index]=cur;
        if(atHome){index--;}
        histVol[++index]=atHome?-1:vol;histInode[index]=atHome?-1:cur;top=index;
        if(atHome){index--;top=index;}
    }
    atHome=0;vol=v;cur=inode;selected=-1;page=editing=confirm=error=searching=0;filter[0]=0;
    reload();
}
// Resolve an absolute directory path on a volume.
static int resolve(int v,const char *wanted,int *out){
    int node=0;
    const char *p=wanted;
    while(*p=='/')p++;
    if(!*p){*out=0;return 0;}
    while(*p){
        char comp[28];int n=0;
        while(*p && *p!='/' && n<27)comp[n++]=*p++;
        comp[n]=0;
        while(*p=='/')p++;
        req.vol=v;req.parent=node;req.count=0;
        if(call(FSTABLE,(u32)&req) || req.result<0)return -1;
        int found=-1;
        for(int i=0;i<(int)req.count;i++){
            if(req.entries[i].type!=FS_DIR)continue;
            if(!compare(req.entries[i].name,comp)){found=(int)req.entries[i].inode;break;}
        }
        if(found<0)return -1;
        node=found;
    }
    *out=node;return 0;
}
static void load_assoc(void){
    assocCount=0;
    for(int i=0;i<16;i++){
        RegReq r;r.mask=i;r.result=0;r.ext[0]=0;r.app=0;
        if(call(REGQUERY,(u32)&r))break;
        if(r.result<=i)break;
        for(int k=0;k<7;k++)assoc[assocCount].ext[k]=r.ext[k];
        assoc[assocCount].ext[7]=0;assoc[assocCount].app=r.app;
        assoc[assocCount].chosen=r.chosen;
        assocCount++;
    }
}
// Friendly names shown in the open-with list instead of module file names.
static const char *app_name(unsigned p){
    static const char *n[]={"系统","活动监视器","便签","文件管理器","守护进程","设置","工具","文件查看器"};
    return p<8?n[p]:"应用";
}
// Extension of a file name, lowercase, including the dot.
static void ext_of(const char *n,char *out){
    int dot=-1;
    for(int i=0;n[i];i++)if(n[i]=='.')dot=i;
    int k=0;
    if(dot>=0)for(int i=dot;n[i] && k<7;i++)out[k++]=lower(n[i]);
    out[k]=0;
}
static void edit_file(int i){
    FsEntry *e=&list[i];
    newKind=0;editInode=(int)e->inode;editParent=cur;
    copyb(editName,e->name,28);editName[27]=0;
    req.vol=vol;req.inode=e->inode;req.size=0;req.result=0;
    if(call(FSREAD,(u32)&req) || req.result<0){error=3;return;}
    editSize=req.result;
    if(editSize>3999)editSize=3999;
    copyb(editText,req.data,editSize);editText[editSize]=0;
    editing=1;field=0;error=confirm=searching=0;
}
static void hand_off(int i,unsigned app){
    FsEntry *e=&list[i];
    OpenReq o;
    o.vol=vol;o.inode=e->inode;o.app=app;o.result=0;
    for(int k=0;k<28;k++)o.name[k]=0;
    for(int k=0;k<27 && e->name[k];k++)o.name[k]=e->name[k];
    if(call(OPENFILE,(u32)&o) || o.result!=0){error=5;return;}
    call(LAUNCH,(int)app);
}
static void open_with(int i){
    if(i<0 || i>=count || list[i].type==FS_DIR)return;
    load_assoc();
    char ext[8];ext_of(list[i].name,ext);
    owSel=0;alwaysOpen=0;
    for(int k=0;k<assocCount;k++){
        int same=1;
        for(int m=0;ext[m]||assoc[k].ext[m];m++)if(ext[m]!=assoc[k].ext[m]){same=0;break;}
        if(same && ext[0]){
            owSel=k+1;
            // A remembered "always open with" choice skips the dialog.
            if(assoc[k].chosen){hand_off(i,assoc[k].app);return;}
            break;
        }
    }
    owFor=i;menu=0;selected=i;error=0;
}
static void open_item(int i){
    if(i<0 || i>=count)return;
    FsEntry *e=&list[i];
    if(e->type==FS_DIR){navigate(vol,(int)e->inode,1);return;}
    // Applications can only be launched from /System/Apps on the system volume.
    if(ends(e->name,".exe")){
        if(vol==0 && !compare(path,"/System/Apps")){
            int id=launch_id(e->name);
            if(id>0 && call(LAUNCH,id))error=5;
        }
        return;
    }
    // Documents go through the open-with chooser rather than straight into
    // the built-in editor.
    open_with(i);
}
static void start_new(int kind){
    if(!vols[vol].mounted){error=8;return;}
    newKind=kind;editInode=-1;editParent=cur;
    editName[0]=0;editText[0]=0;editSize=0;
    editing=1;field=0;error=confirm=searching=0;
}
static void save(void){
    char name[28];int n=0;
    while(editName[n] && n<28 && n<27){name[n]=editName[n];n++;}
    name[n]=0;
    char oldName[28];copyb(oldName,editName,28);
    error=0;
    if(!n || name[0]==' '){error=1;return;}
    if(length(editName)>27){error=7;return;}
    if(newKind==2 || editInode<0){
        req.vol=vol;req.parent=editParent;req.result=0;req.type=newKind==2?FS_DIR:FS_FILE;
        copyb(req.name,name,28);
        if(call(FSMKDIR,(u32)&req)){error=3;return;}
        if(req.result==-2){error=2;return;}
        if(req.result==-3){error=4;return;}
        if(req.result<0){error=3;return;}
        editInode=(int)req.result;
        if(newKind==2){editing=0;reload();return;}
    }else{
        int ren=compare(name,oldName);
        if(ren){
            req.vol=vol;req.inode=editInode;req.result=0;
            copyb(req.name,name,28);
            if(call(FSRENAME,(u32)&req)){error=3;return;}
            if(req.result==-2){error=2;return;}
            if(req.result<0){error=3;return;}
            copyb(editName,name,28);
        }
    }
    int sz=length(editText);
    if(sz>3999){error=9;return;}
    req.vol=vol;req.inode=editInode;req.size=sz;req.result=0;
    copyb(req.data,editText,sz+1);
    if(call(FSWRITE,(u32)&req) || req.result<0){error=3;return;}
    editing=0;error=0;reload();
}
static void remove_item(void){
    if(selected<0)return;
    if(!confirm){confirm=1;return;}
    confirm=0;
    req.vol=vol;req.inode=list[selected].inode;req.result=0;
    if(call(FSDELETE,(u32)&req)){error=3;return;}
    if(req.result==-2){error=6;return;}
    if(req.result<0){error=3;return;}
    selected=-1;reload();
}
static char *putstr(char *p,const char *s){while(*s)*p++=*s++;return p;}
static char *putnum(char *p,unsigned v){char t[10];int n=0;do{t[n++]='0'+v%10;v/=10;}while(v);while(n)*p++=t[--n];return p;}
// Compact size text: "123 KiB" or "2.6 MiB".
static char *sizetext(char *p,unsigned kib){
    if(kib>=1024){
        unsigned t=(kib*10+512)/1024;
        p=putnum(p,t/10);*p++='.';p=putnum(p,t%10);p=putstr(p," MiB");
    }else{p=putnum(p,kib);p=putstr(p," KiB");}
    return p;
}
static int number_text(int x,int y,unsigned v,const char *unit,u32 c){
    char buf[12];int n=11;buf[n]=0;
    do{buf[--n]='0'+v%10;v/=10;}while(v);
    int e=label(x,y,buf+n,c,0);
    return label(e,y,unit,c,0);
}
static void editor(void){
    box(24,18,92,36,10,0xeff3fa);label(52,25,"取消",INK,0);
    box(704,18,112,36,10,BLUE);label(742,25,"保存",WHITE,0);
    label(29,61,newKind==2?"文件夹名称":"文件名",DIM,0);
    box(28,88,786,46,10,field?0xf3f6fb:0xeff4ff);
    int end=label(43,99,editName,INK,1);
    if(!field)box(end,102,2,19,0,BLUE);
    if(newKind!=2){
        box(28,158,786,240,12,field?0xf1f6ff:0xf5f7fa);
        int x=45,y=171;
        for(int j=0;j<editSize && editText[j];j++){
            if(x>775){x=45;y+=25;}
            if(y>380)break;
            char s[]={editText[j],0};x=label(x,y,s,INK,1);
        }
        if(field)box(x,y+3,2,19,0,BLUE);
    }
    label(30,416,error?errors[error]:"保存后写入磁盘，重启仍可查看。",error?0xc32943:DIM,0);
}
static void toolbar(void){
    box(0,0,FW,52,0,0xeef3fa);
    {
        static const int navIds[]={IL_ARROW_LEFT,IL_ARROW_RIGHT,IL_ANGLE_UP,IL_REFRESH};
        for(int i=0;i<4;i++){
            u32 c=(i==0&&!index)||(i==1&&index==top)||(i==2&&atHome)?0xa9b5c8:INK;
            lib_icon(21+i*40,18,navIds[i],24,c);
        }
    }
    box(176,8,416,36,5,WHITE);
    int x=label(190,15,"此电脑",INK,0);
    if(!atHome){
        x=label(x,15,vol?"   >   D:":"   >   C:",DIM,0);
        int p=0,first=1;
        while(path[p]){
            while(path[p]=='/')p++;
            if(!path[p])break;
            int s=p;while(path[p] && path[p]!='/')p++;
            char seg[28];int m=p-s;if(m>27)m=27;
            for(int i=0;i<m;i++)seg[i]=path[s+i];seg[m]=0;
            x=label(x,15,first?"   >   ":"   >   ",DIM,0);first=0;
            x=label(x,15,seg,INK,0);
        }
    }
    box(604,8,222,36,5,WHITE);
    u32 lens=searching?BLUE:DIM;
    box(618,18,13,13,6,lens);
    box(620,20,9,9,4,WHITE);
    nav_line(617,17,98,98,139,139,lens,8);
    x=label(644,15,filter[0]||searching?filter:"搜索当前目录",DIM,0);
    if(searching){box(x,17,2,18,0,BLUE);box(606,42,218,2,1,BLUE);}
    box(0,52,FW,1,0,LINE);
    const char *buttons[]={"+ 新建文档","+ 新建文件夹","重命名","删除"};
    int xy[]={20,116,229,305};
    for(int j=0;j<4;j++){
        int enable=!atHome && vols[vol].mounted && (j<2 || selected>=0);
        if(j==2)box(217,64,1,21,0,LINE);
        label(xy[j],64,j==3&&confirm?"确认删除":buttons[j],enable?(j==3?0xca354b:INK):0xa6b1c1,0);
    }
    label(741,64,sort==2?"大小排序":sort?"名称  ↓":"名称  ↑",BLUE,0);
    box(0,97,FW,1,0,LINE);
    box(177,106,1,FH-124,0,LINE);
    const int ys[]={111,158,201,291,334};
    static const int icons[]={IL_DESKTOP,IL_HDD,IL_HDD,IL_FOLDER,IL_PUZZLE};
    const char *titles[]={"此电脑","系统 (C:)","个人 (D:)","应用","驱动"};
    box(20,248,136,1,0,LINE);
    label(25,256,"快速访问",DIM,0);
    for(int j=0;j<5;j++){
        int on=(j==0&&atHome)||(j==1&&!atHome&&vol==0)||(j==2&&!atHome&&vol==1);
        if(on){box(9,ys[j],159,39,5,0xf0f0f0);box(9,ys[j]+10,3,19,1,BLUE);}
        lib_icon(23,ys[j]+9,icons[j],20,INK);label(54,ys[j]+8,titles[j],INK,0);
    }

}
static void home(void){
    label(205,122,"设备和驱动器",0x165d95,1);box(318,135,492,1,0,LINE);
    for(int j=0;j<2;j++){
        int x=201+310*j;Volume *d=&vols[j];
        lib_icon(x+8,190,IL_HDD,48,INK);
        label(x+68,177,j?"个人 (D:)":"系统 (C:)",INK,1);
        unsigned total=d->dataSectors,free=d->freeSectors;
        if(d->mounted)box(x+69,205,196,10,1,0xe5e5e5);
        if(d->mounted && total){
            unsigned used=total-free;
            int prog=total?(int)(used*196/total):0;
            if(prog>196)prog=196;
            if(prog)box(x+69,205,prog,10,1,0x1685d5);
            unsigned u=used/2,t=total/2;
            char buf[48];char *q=buf;
            if(t>=1024){unsigned a=(u*10+512)/1024,b=(t*10+512)/1024;
                q=putnum(q,a/10);*q++='.';q=putnum(q,a%10);q=putstr(q," / ");
                q=putnum(q,b/10);*q++='.';q=putnum(q,b%10);q=putstr(q," MiB");
            }else{q=sizetext(q,u);q=putstr(q," / ");q=sizetext(q,t);}
            *q=0;label(x+68,221,buf,DIM,0);
        }else if(d->mounted){
            label(x+68,221,"未格式化",DIM,0);
        }else{
            label(x+68,221,"未挂载",DIM,0);
        }
    }
    label(205,291,"常用位置",0x165d95,1);box(287,304,523,1,0,LINE);
    const char *quick[]={"应用","驱动","个人文件"};
    for(int j=0;j<3;j++){
        int x=202+j*204;
        static const int qIds[]={IL_FOLDER,IL_PUZZLE,IL_FOLDER};
        lib_icon(x+8,339,qIds[j],48,INK);label(x+66,352,quick[j],INK,0);
    }
    number_text(205,424,2," 个驱动器",DIM);
}
static int text_w(const char *s,int zh,int asc){
    int w=0;
    for(;*s;s++){u8 c=(u8)*s;if((c&0xc0)==0x80)continue;w+=c>=0x80?zh:asc;}
    return w;
}
static void draw_menu(void){
    if(menuX>FW-160)menuX=FW-160;
    if(menuY>FH-150)menuY=FH-150;
    box(menuX-1,menuY-1,162,146,13,0xd6dfee);
    box(menuX,menuY,160,144,12,WHITE);
    const char *items[]={"编辑","打开方式...","重命名","删除"};
    for(int k=0;k<4;k++){
        if(k)box(menuX+10,menuY+8+k*32,140,1,0,LINE);
        label(menuX+18,menuY+10+k*32+2,items[k],k==3?0xc32943:INK,0);
    }
}
static void draw_openwith(void){
    if(owFor<0 || owFor>=count)return;
    int w=380,rows=1+assocCount,h=188+rows*40;
    int x=(FW-w)/2,y=(FH-h)/2;
    box(x-2,y-2,w+4,h+4,20,0xd6dfee);
    box(x,y,w,h,18,WHITE);
    label(x+24,y+18,"打开方式",INK,2);
    label(x+24,y+48,list[owFor].name,DIM,0);
    box(x+20,y+76,w-40,1,0,LINE);
    for(int k=0;k<rows;k++){
        int ry=y+86+k*40;
        if(k==owSel)box(x+20,ry,w-40,34,9,ACTIVE);
        if(k==0)label(x+34,ry+7,"文本编辑器  (Atlas)",owSel==0?BLUE:INK,0);
        else{
            int n=label(x+34,ry+7,app_name(assoc[k-1].app),owSel==k?BLUE:INK,0);
            label(n+10,ry+7,assoc[k-1].ext,DIM,0);
        }
    }
    int cy=y+86+rows*40+8;
    // Checkbox: rounded square with an antialiased tick drawn by nav_line.
    if(alwaysOpen){
        box(x+24,cy,18,18,5,BLUE);
        nav_line(x+24,cy,38,82,68,110,WHITE,9);
        nav_line(x+24,cy,68,110,122,44,WHITE,9);
    }else{
        box(x+24,cy,18,18,5,0xa8b6cb);
        box(x+26,cy+2,14,14,4,WHITE);
    }
    label(x+50,cy+1,"始终以此程序打开",INK,0);
    int bw=116,bh=40,by=y+h-60;
    int bx2=x+w-24-bw,bx1=bx2-bw-12;
    box(bx1,by,bw,bh,10,0xeef2fa);
    int tw=text_w("取消",16,8);label(bx1+(bw-tw)/2,by+8,"取消",INK,1);
    box(bx2,by,bw,bh,10,BLUE);
    tw=text_w("打开",16,8);label(bx2+(bw-tw)/2,by+8,"打开",WHITE,1);
}
static void paint(void){
    box(0,0,FW,FH,0,WHITE);
    if(editing){editor();return;}
    toolbar();
    if(atHome){home();return;}
    box(199,137,626,1,0,LINE);
    label(211,108,"名称",DIM,0);label(475,108,"类型",DIM,0);label(618,108,"大小",DIM,0);

    for(int k=0;k<ROWS && k+page*ROWS<count;k++){
        int i=k+page*ROWS,y=140+k*39;
        FsEntry *e=&list[i];
        if(i==selected){box(199,y,626,39,3,ACTIVE);box(199,y+10,3,19,1,BLUE);}
        if(e->type==FS_DIR)lib_icon(211,y+7,IL_FOLDER,24,INK);
        else if(ends(e->name,".exe"))icon(211,y+7,app_icon(e->name),24);
        else if(ends(e->name,".txt"))lib_icon(211,y+7,IL_DOCUMENT,24,INK);
        else if(ends(e->name,".sys"))lib_icon(211,y+7,IL_PUZZLE,24,INK);
        else lib_icon(211,y+7,IL_FILE,24,INK);
        label(245,y+8,e->name,INK,0);
        const char *type=e->type==FS_DIR?"文件夹":"文本文档";
        if(vol==0 && !compare(path,"/System/Drivers"))type="设备驱动";
        else if(vol==0 && !compare(path,"/System/Apps"))type="应用程序";
        label(475,y+8,type,DIM,0);
        if(e->type!=FS_DIR){
            if(e->size<1024)number_text(618,y+8,e->size," B",DIM);
            else number_text(618,y+8,(e->size+1023)/1024," KiB",DIM);
        }
        int launchable=!compare(path,"/System/Apps") && launch_id(e->name)>0;
        if(i==selected)label(754,y+8,launchable?"启动":e->type==FS_DIR?"打开":ends(e->name,".exe")?"不可打开":"打开方式",BLUE,0);
        else lib_icon(788,y+9,IL_ANGLE_RIGHT,20,DIM);
    }
    if(!count){lib_icon(476,214,IL_OPENED_FOLDER,48,DIM);label(452,280,filter[0]?"没有匹配项":"文件夹为空",DIM,1);}
    box(196,416,622,1,0,LINE);
    if(error)label(207,425,errors[error],0xbb274b,0);
    else{
        unsigned used=vols[vol].mounted?(vols[vol].dataSectors-vols[vol].freeSectors)/2:0;
        unsigned total=vols[vol].mounted?vols[vol].dataSectors/2:0;
        char buf[72];char *q=putnum(buf,count);
        q=putstr(q," 个项目   ·   已用 ");q=sizetext(q,used);q=putstr(q," / ");q=sizetext(q,total);*q=0;
        label(207,425,buf,DIM,0);
        label(560,425,vol?"个人盘 · 可读写":"系统盘 · 可写",DIM,0);
    }
    if(page)label(685,425,"上一页",BLUE,0);
    if((page+1)*ROWS<count)label(766,425,"下一页",BLUE,0);
    if(menu)draw_menu();
    if(owFor>=0)draw_openwith();
}
static void finish_openwith(void){
    if(owFor<0 || owFor>=count)return;
    int i=owFor;owFor=-1;
    FsEntry *e=&list[i];
    if(owSel>=1 && owSel<=assocCount){
        unsigned app=assoc[owSel-1].app;
        if(alwaysOpen){char ext[8];ext_of(e->name,ext);RegReq r;for(int k=0;k<8;k++)r.ext[k]=0;for(int k=0;k<7;k++)r.ext[k]=ext[k];r.app=app;r.mask=0;r.chosen=0;r.result=0;call(REGSET,(u32)&r);}
        hand_off(i,app);
        return;
    }
    if(alwaysOpen){char ext[8];ext_of(e->name,ext);RegReq r;for(int k=0;k<8;k++)r.ext[k]=0;for(int k=0;k<7;k++)r.ext[k]=ext[k];r.app=3;r.mask=0;r.chosen=0;r.result=0;call(REGSET,(u32)&r);}
    edit_file(i);
}
static int openwith_hit(int x,int y){
    if(owFor<0 || owFor>=count)return 0;
    int w=380,rows=1+assocCount,h=188+rows*40;
    int ox=(FW-w)/2,oy=(FH-h)/2;
    int bw=116,bh=40,by=oy+h-60;
    int bx2=ox+w-24-bw,bx1=bx2-bw-12;
    if(hit(x,y,bx1,by,bw,bh)){owFor=-1;alwaysOpen=0;return 1;}
    if(hit(x,y,bx2,by,bw,bh)){finish_openwith();alwaysOpen=0;return 1;}
    int cy=oy+86+rows*40+8;
    if(hit(x,y,ox+22,cy-3,w-44,26)){alwaysOpen=!alwaysOpen;return 1;}
    for(int k=0;k<rows;k++){
        int ry=oy+86+k*40;
        if(hit(x,y,ox+20,ry,w-40,34)){owSel=k;return 1;}
    }
    return 1;
}
static void click(int x,int y){
    error=searching=0;
    if(owFor>=0){if(openwith_hit(x,y))return;}
    if(menu){
        if(menuX>FW-160)menuX=FW-160;
        if(menuY>FH-150)menuY=FH-150;
        if(hit(x,y,menuX,menuY,160,32)){menu=0;if(selected>=0)edit_file(selected);return;}
        else if(hit(x,y,menuX,menuY+32,160,32)){menu=0;open_with(selected);return;}
        else if(hit(x,y,menuX,menuY+64,160,32)){menu=0;if(selected>=0){copyb(editName,list[selected].name,28);editInode=(int)list[selected].inode;newKind=0;editing=1;field=0;error=confirm=0;}return;}
        else if(hit(x,y,menuX,menuY+96,160,48)){menu=0;remove_item();return;}
        menu=0;return;
    }
    if(editing){
        if(hit(x,y,24,18,90,36))editing=0;
        if(hit(x,y,704,18,112,36))save();
        if(hit(x,y,28,88,786,46))field=0;
        if(newKind!=2 && hit(x,y,28,158,786,240))field=1;
        return;
    }
    if(y<52){
        if(hit(x,y,10,7,38,38) && index){index--;atHome=histVol[index]<0;if(!atHome){vol=histVol[index];cur=histInode[index];reload();}}
        else if(hit(x,y,50,7,38,38)&&index<top){index++;atHome=histVol[index]<0;if(!atHome){vol=histVol[index];cur=histInode[index];reload();}}
        else if(hit(x,y,90,7,38,38) && !atHome){
            if(cur==0)navigate(vol,0,1);
            else{
                // Locate parent through the filesystem table of the parent inode:
                // FSTABLE reports the absolute path; drop its last component.
                int n=length(path);
                while(n>1 && path[n-1]!='/')n--;
                char parent[64];copyb(parent,path,n);
                if(n>1)parent[n-1]=0;
                parent[n]=0;
                int inode;
                if(resolve(vol,parent,&inode)<0)navigate(vol,0,1);else navigate(vol,inode,1);
            }
        }
        else if(hit(x,y,130,7,38,38)){if(!atHome){reload();selected=-1;page=0;error=0;}}
        else if(x>=605 && !atHome){searching=1;selected=-1;confirm=0;filter[0]=0;}
        else if(x>=180 && x<270)navigate(0,0,1),atHome=0;
        return;
    }
    if(x<178 && y>=98){
        if(hit(x,y,8,111,163,39)){atHome=1;selected=-1;page=0;error=confirm=0;return;}
        if(hit(x,y,8,158,163,39)){navigate(0,0,1);return;}
        if(hit(x,y,8,201,163,39)){navigate(1,0,1);return;}
        if(hit(x,y,8,291,163,39)){
            int inode;if(resolve(0,"/System/Apps",&inode)>=0)navigate(0,inode,1);else error=8;
            return;
        }
        if(hit(x,y,8,334,163,39)){
            int inode;if(resolve(0,"/System/Drivers",&inode)>=0)navigate(0,inode,1);else error=8;
            return;
        }
        return;
    }
    if(y<98){
        if(x>=737){sort=(sort+1)%3;order();return;}
        if(atHome || !vols[vol].mounted)return;
        if(x>=12 && x<105)start_new(1);
        else if(x>=105 && x<222)start_new(2);
        else if(x>=222 && x<292 && selected>=0){
            copyb(editName,list[selected].name,28);editInode=(int)list[selected].inode;newKind=0;
            editing=1;field=0;error=confirm=searching=0;
        }
        else if(x>=292 && x<481 && selected>=0)remove_item();
        confirm=0;return;
    }
    confirm=0;
    if(atHome){
        if(hit(x,y,201,171,299,109))navigate(0,0,1);
        if(hit(x,y,511,171,306,109))navigate(1,0,1);
        if(hit(x,y,201,329,187,68)){int inode;if(resolve(0,"/System/Apps",&inode)>=0)navigate(0,inode,1);}
        if(hit(x,y,405,329,187,68)){int inode;if(resolve(0,"/System/Drivers",&inode)>=0)navigate(0,inode,1);}
        if(hit(x,y,609,329,199,68))navigate(1,0,1);
        return;
    }
    if(y>=418){
        if(x>=686 && x<745 && page)page--;
        if(x>=767 && (page+1)*ROWS<count)page++;
        selected=-1;return;
    }
    if(y<141){sort=x>=599?2:sort==1?0:1;order();return;}
    int n=(y-140)/39+page*ROWS;
    if(n<count){
        int i=n,open=(i==selected || x>=734);selected=i;
        confirm=0;
        if(open)open_item(i);
    }else selected=-1;
}
static void right_click(int x,int y){
    if(editing || owFor>=0 || atHome)return;
    if(x<178 || y<140 || y>=418)return;
    int n=(y-140)/39+page*ROWS;
    if(n<count){selected=n;menuX=x;menuY=y+3;menu=1;}
}
static void key(unsigned e){
    if(e&CLICK){
        if(e&RIGHT){right_click(e&4095,(e>>12)&4095);return;}
        click(e&4095,(e>>12)&4095);return;
    }
    if(!editing && !searching){
        if(e==8 && menu){menu=0;return;}
        if(e==8 && (owFor>=0)){owFor=-1;return;}
        if(e==8 && !atHome)click(109,25);
        else if(e==10 && owFor>=0)finish_openwith();
        else if(e==10 && selected>=0)open_item(selected);
        return;
    }
    error=0;
    char *s=searching?filter:field?editText:editName;
    int n=length(s);
    int max=searching?18:field?3999:27;
    if(e==8 && n)s[n-1]=0;
    else if(e==10){
        if(searching){searching=0;take_entries();}
        else if(newKind==2)save();
        else if(field==0)field=1;
        else save();
    }else if(n<max && e>=32 && e<127 && (field || (e!='/' && e!=92 && e!=':'))){
        s[n]=e;s[n+1]=0;
    }
    if(editing && field)editSize=length(editText);
    if(searching){page=0;take_entries();}
}
void app(void){
    target(surface,FW,FH);
    stat_vol(0);stat_vol(1);
    atHome=1;vol=0;cur=0;index=0;top=0;histVol[0]=-1;
    for(;;){
        unsigned e;while((e=call(EVENT,0)))key(e);
        paint();call(COMMIT,(u32)surface);call(WAIT,0);
    }
}
