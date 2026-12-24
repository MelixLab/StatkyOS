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
static void open_item(int i){
    if(i<0 || i>=count)return;
    FsEntry *e=&list[i];
    if(e->type==FS_DIR){navigate(vol,(int)e->inode,1);return;}
    // Applications can only be launched from /System/Apps on the system volume.
    if(vol==0 && compare(path,"/System/Apps") && (length(e->name)>4 && e->name[length(e->name)-4]=='.')){
        int id=e->name[0]=='P'&&e->name[1]=='u'?1:e->name[0]=='M'?2:e->name[0]=='A'&&e->name[1]=='t'?3:-1;
        if(id>0 && call(LAUNCH,id)){error=5;return;}
        if(id>0)return;
    }
    newKind=0;editInode=(int)e->inode;editParent=cur;
    copyb(editName,e->name,28);editName[27]=0;
    req.vol=vol;req.inode=e->inode;req.size=0;req.result=0;
    if(call(FSREAD,(u32)&req) || req.result<0){error=3;return;}
    editSize=req.result;
    if(editSize>3999)editSize=3999;
    copyb(editText,req.data,editSize);editText[editSize]=0;
    editing=1;field=0;error=confirm=searching=0;
}
static void start_new(int kind){
    if(!vols[vol].mounted){error=8;return;}
    newKind=kind;editInode=-1;editParent=cur;
    editName[0]=0;editText[0]=0;editSize=0;
    editing=1;field=kind==2?0:1;error=confirm=searching=0;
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
static void number_text(int x,int y,unsigned v,const char *unit,u32 c){
    char buf[12];int n=11;buf[n]=0;
    do{buf[--n]='0'+v%10;v/=10;}while(v);
    int e=label(x,y,buf+n,c,0);
    label(e,y,unit,c,0);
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
    for(int i=0;i<4;i++)nav_icon(21+i*40,18,i,(i==0&&!index)||(i==1&&index==top)||(i==2&&atHome)?0xa9b5c8:INK);
    box(176,8,416,36,9,0xf1f5fc);
    int x=label(190,15,"此电脑",INK,0);
    if(!atHome){
        x=label(x,15,vol?"   >   D:":"   >   C:",DIM,0);
        int y=0,n=0;
        for(const char *p=path+1;*p;p++){
            if(*p!='/')continue;
            char seg[28];int m=(int)(p-(path+1+y));if(m>27)m=27;
            for(int i=0;i<m;i++)seg[i]=path[1+y+i];
            seg[m]=0;
            x=label(x,15,n?"   >   ":"   >   ",DIM,0);
            x=label(x,15,seg,INK,0);
            y+=m+1;n++;
        }
    }
    box(604,8,222,36,9,searching?0xe2ecff:0xf1f5fc);
    x=label(618,15,filter[0]||searching?filter:"搜索当前目录",DIM,0);
    if(searching)box(x,17,2,18,0,BLUE);
    box(0,52,FW,1,0,LINE);
    const char *buttons[]={"+ 新建文档","+ 新建文件夹","重命名","删除"};
    int xy[]={20,116,229,305};
    for(int j=0;j<4;j++){
        int enable=!atHome && vols[vol].mounted && (j<2 || selected>=0);
        label(xy[j],64,j==3&&confirm?"确认删除":buttons[j],enable?(j==3?0xca354b:INK):0xa6b1c1,0);
    }
    label(741,64,sort==2?"大小排序":sort?"名称  ↓":"名称  ↑",BLUE,0);
    box(0,97,FW,1,0,LINE);
    box(0,98,178,FH-98,0,0xf7f9fe);
    const int ys[]={111,158,201,291,334},icons[]={0,7,7,3,6};
    const char *titles[]={"此电脑","系统 (C:)","个人 (D:)","应用","驱动"};
    label(25,256,"快速访问",DIM,0);
    for(int j=0;j<5;j++){
        int on=(j==0&&atHome)||(j==1&&!atHome&&vol==0)||(j==2&&!atHome&&vol==1);
        if(on)box(9,ys[j],159,39,9,0xe3edff);
        icon(21,ys[j]+7,icons[j],24);label(56,ys[j]+7,titles[j],on?BLUE:INK,1);
    }
    label(22,422,"Atlas  /  0.5",DIM,0);
}
static void home(void){
    label(205,118,"设备和驱动器",INK,2);
    for(int j=0;j<2;j++){
        int x=201+310*j;Volume *d=&vols[j];
        box(x,171,299,109,14,0xf4f7fd);
        icon(x+15,197,7,48);
        label(x+76,182,j?"个人 (D:)":"系统 (C:)",INK,1);
        if(d->mounted)label(x+76,203,d->model,DIM,0);
        unsigned total=d->dataSectors,free=d->freeSectors;
        box(x+77,223,196,7,3,0xdce5f3);
        if(d->mounted && total){
            unsigned used=total-free;
            int prog=total?(int)(used*196/total):0;
            if(prog>196)prog=196;
            if(prog)box(x+77,223,prog,7,3,j?GREEN:BLUE);
            number_text(x+76,237,used/2," KiB 已用",DIM);
            number_text(x+76+92,237,total/2," KiB 总计",DIM);
        }else if(d->mounted){
            label(x+76,237,"未格式化",DIM,0);
        }else{
            label(x+76,237,"未挂载",DIM,0);
        }
    }
    label(205,291,"常用位置",INK,1);
    const char *quick[]={"应用","驱动","个人文件"};
    for(int j=0;j<3;j++){
        int x=202+j*204;box(x,329,187,68,11,0xf6f8fc);
        icon(x+16,345,3,36);label(x+64,350,quick[j],INK,1);
    }
    number_text(205,424,2," 个驱动器",DIM);
}
static void paint(void){
    box(0,0,FW,FH,0,WHITE);
    if(editing){editor();return;}
    toolbar();
    if(atHome){home();return;}
    label(211,108,"名称",DIM,0);label(475,108,"类型",DIM,0);label(618,108,"大小",DIM,0);
    box(200,138,622,1,0,LINE);
    for(int k=0;k<ROWS && k+page*ROWS<count;k++){
        int i=k+page*ROWS,y=140+k*39;
        FsEntry *e=&list[i];
        if(i==selected)box(199,y,626,39,8,0xe6efff);
        int id=e->type==FS_DIR?3:5;
        icon(211,y+7,id,24);
        label(245,y+8,e->name,INK,0);
        const char *type=e->type==FS_DIR?"文件夹":"文本文档";
        if(vol==0 && !compare(path,"/System/Drivers"))type="设备驱动";
        else if(vol==0 && !compare(path,"/System/Apps"))type="应用程序";
        label(475,y+8,type,DIM,0);
        if(e->type!=FS_DIR){
            if(e->size<1024)number_text(618,y+8,e->size," B",DIM);
            else number_text(618,y+8,(e->size+1023)/1024," KiB",DIM);
        }
        label(754,y+8,!compare(path,"/System/Apps")&&e->type!=FS_DIR&&(e->name[0]=='P'||e->name[0]=='M'||e->name[0]=='A')?"启动":e->type==FS_DIR?"打开":"编辑",BLUE,0);
    }
    if(!count){icon(476,214,3,48);label(452,280,filter[0]?"没有匹配项":"文件夹为空",DIM,1);}
    box(196,416,622,1,0,LINE);
    if(error)label(207,425,errors[error],0xbb274b,0);
    else{
        number_text(207,425,count," 个项目",DIM);
        number_text(290,425,vols[vol].freeSectors/2," KiB 可用",DIM);
        char usage[24];int w=0;
        unsigned a=vols[vol].mounted?(vols[vol].dataSectors-vols[vol].freeSectors)/2:0,b=vols[vol].mounted?vols[vol].dataSectors/2:0;
        char tmp[12];int n=0;
        if(!b)tmp[n++]='0';
        while(b){tmp[n++]='0'+b%10;b/=10;}
        while(n && w<22)usage[w++]=tmp[--n];
        usage[w++]=' ';usage[w++]='/';usage[w++]=' ';
        n=0;if(!a)tmp[n++]='0';
        while(a){tmp[n++]='0'+a%10;a/=10;}
        while(n && w<23)usage[w++]=tmp[--n];
        usage[w]=0;
        label(400,425,usage,DIM,0);
        label(490,425,"KiB",DIM,0);
        label(535,425,vol?"可读写":"只读系统盘",DIM,0);
    }
    if(page)label(685,425,"上一页",BLUE,0);
    if((page+1)*ROWS<count)label(766,425,"下一页",BLUE,0);
}
static void click(int x,int y){
    error=searching=0;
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
static void key(unsigned e){
    if(e&CLICK){click(e&4095,(e>>12)&4095);return;}
    if(!editing && !searching){
        if(e==8 && !atHome)click(109,25);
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
