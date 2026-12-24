#include "ui.h"
enum { CROOT=-1,SYSTEM=-2,APPS=-3,DRIVERS=-4,HOME=0,DATA=4,ROWS=7 };
static Catalog dir;
static Document doc;
static u32 surface[FW*FH];
static int loc,selected=-1,editing,field,confirm,error,page,sort,searching;
static int history[64],index,top,items[128],count,clipboard=-1,cut;
static char filter[21];
static const char *errors[]={"","请输入有效名称","名称已存在","磁盘写入失败","目录空间已满","请先启动应用","请先清空文件夹","目标目录相同","文件夹层级过深","磁盘不可用"};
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
static void duplicate(Document *d,const Document *s){
    for(unsigned i=0;i<sizeof *d;i++)((u8*)d)[i]=((const u8*)s)[i];
}
static int app_id(const char *s){
    if(s[0]=='B')return 6;
    return s[0]=='P'?(s[1]=='r'?0:1):s[0]=='A'?3:2;
}
static void reload(void){if(call(LIST,(u32)&dir))error=9;}
static int prefix(const char *s,const char *p){
    while(*p){if(*s++!=*p++)return 0;}
    return *s==0;
}
static const char *leaf(const char *p){
    const char *s=p;while(*s)s++;
    while(s>p && s[-1]!='/')s--;
    return s;
}
static int cdir(int i,int l){
    const char *p=l==APPS?"System/Apps/":l==DRIVERS?"System/Drivers/":"";
    return prefix(dir.files[i].path,p);
}
static int folder(int i){return loc==CROOT || loc==SYSTEM || (loc>=DATA && dir.docs[i].folder);}
static const char *name(int i){
    if(loc==CROOT)return "System";
    if(loc==SYSTEM)return i?"Drivers":"Apps";
    return loc>=DATA?dir.docs[i].name:leaf(dir.files[i].path);
}
static int size(int i){return folder(i)?0:loc>=DATA?length(dir.docs[i].text):(int)dir.files[i].bytes;}
static int before(int i,int j){
    if(folder(i)!=folder(j))return folder(i);
    if(sort==2 && size(i)!=size(j))return size(i)>size(j);
    return sort==1?compare(name(i),name(j))>0:compare(name(i),name(j))<0;
}
static void list(void){
    count=0;
    if(loc==HOME)return;
    if(loc==CROOT){items[0]=0;count=1;page=0;return;}
    int limit=loc==SYSTEM?2:loc>=DATA?128:18;
    for(int i=0;i<limit;i++){
        if(loc>=DATA && dir.docs[i].parent!=loc-DATA)continue;
        if(loc<0 && loc!=SYSTEM && !dir.files[i].path[0])continue;
        if(loc<0 && loc!=SYSTEM && !cdir(i,loc))continue;
        const char *s=name(i);int n=length(s);
        if(!n || !contains(s))continue;
        int j=count++;
        while(j && before(i,items[j-1])){items[j]=items[j-1];j--;}
        items[j]=i;
    }
    if(page*ROWS>=count)page=count?(count-1)/ROWS:0;
}
static int parent(int l){
    if(l>DATA)return DATA+dir.docs[l-DATA-1].parent;
    if(l==APPS||l==DRIVERS)return SYSTEM;
    if(l==SYSTEM)return CROOT;
    return HOME;
}
static int depth(int l){int n=0;while(l>DATA && n<128){n++;l=parent(l);}return n;}
static void navigate(int to,int push){
    if(to>DATA && (!dir.docs[to-DATA-1].name[0] || !dir.docs[to-DATA-1].folder || depth(to)>12))to=DATA;
    if(push && to!=loc){
        if(index==63){for(int i=0;i<63;i++)history[i]=history[i+1];index--;}
        history[++index]=to;top=index;
    }
    loc=to;selected=-1;page=editing=confirm=error=searching=0;filter[0]=0;list();
}
static int empty_slot(void){
    for(int i=0;i<128;i++)if(!dir.docs[i].name[0])return i;
    error=4;return -1;
}
static void edit(int i,int isfolder){
    if(i<0 || !dir.writable){error=dir.writable?4:9;return;}
    duplicate(&doc,&dir.docs[i]);
    doc.slot=i;doc.parent=loc-DATA;doc.folder=isfolder;
    editing=1;field=doc.name[0]&&!doc.folder;error=confirm=searching=0;
    if(!doc.name[0])doc.text[0]=0;
}
static void save(int remove){
    if(!remove){
        if(!doc.name[0] || !compare(doc.name,".") || !compare(doc.name,"..") || doc.name[0]==' '){error=1;return;}
        for(int j=0;j<128;j++)if(j!=(int)doc.slot && dir.docs[j].parent==doc.parent && !compare(dir.docs[j].name,doc.name)){error=2;return;}
    }
    if(call(STORE,(u32)&doc)){error=3;return;}
    duplicate(&dir.docs[doc.slot],&doc);
    editing=confirm=error=0;selected=remove?-1:(int)doc.slot;
    filter[0]=0;list();
    for(int i=0;i<count;i++)if(items[i]==selected)page=i/ROWS;
}
static void remove_item(void){
    if(!confirm){confirm=1;return;}
    confirm=0;
    for(int i=0;i<128;i++)if(dir.docs[i].name[0] && dir.docs[i].parent==selected+1){error=6;return;}
    if(clipboard==selected)clipboard=-1;
    for(unsigned j=0;j<sizeof doc;j++)((u8*)&doc)[j]=0;
    doc.slot=selected;save(1);
}
static void paste(void){
    if(clipboard<0)return;
    if(cut && dir.docs[clipboard].parent==loc-DATA){error=7;return;}
    int slot=cut?clipboard:empty_slot();if(slot<0)return;
    edit(clipboard,0);if(!editing)return;
    doc.slot=slot;doc.parent=loc-DATA;
    if(!cut && dir.docs[clipboard].parent==doc.parent){
        int j=clamp(length(doc.name),0,18);
        doc.name[j++]='-';doc.name[j++]='c';doc.name[j++]='p';doc.name[j]=0;
    }
    save(0);if(!error && cut)clipboard=-1;
}
static void open_item(int i){
    if(loc==CROOT)navigate(SYSTEM,1);
    else if(loc==SYSTEM)navigate(i?DRIVERS:APPS,1);
    else if(loc>=DATA){
        if(folder(i))navigate(DATA+1+i,1);
        else edit(i,0);
    }else if(loc==APPS){
        int id=app_id(name(i));
        if((id==1||id==2) && call(LAUNCH,id))error=5;
    }
}
static void click(int x,int y){
    error=searching=0;
    if(editing){
        if(hit(x,y,24,18,90,36))editing=0;
        if(hit(x,y,704,18,112,36))save(0);
        if(hit(x,y,28,88,786,46))field=0;
        if(!doc.folder && hit(x,y,28,158,786,240))field=1;
        return;
    }
    if(y<52){
        if(hit(x,y,10,7,38,38) && index){index--;navigate(history[index],0);}
        else if(hit(x,y,50,7,38,38)&&index<top){index++;navigate(history[index],0);}
        else if(hit(x,y,90,7,38,38))navigate(parent(loc),1);
        else if(hit(x,y,130,7,38,38)){reload();navigate(loc,0);}
        else if(x>=605 && loc){searching=1;selected=-1;confirm=0;}
        else if(x>=180 && x<270)navigate(HOME,1);
        else if(x>=270 && x<335 && loc)navigate(loc>=DATA?DATA:SYSTEM,1);
        return;
    }
    if(x<178 && y>=98){
        if(hit(x,y,8,111,163,39))navigate(HOME,1);
        if(hit(x,y,8,158,163,39))navigate(CROOT,1);
        if(hit(x,y,8,201,163,39))navigate(DATA,1);
        if(hit(x,y,8,291,163,39))navigate(APPS,1);
        if(hit(x,y,8,334,163,39))navigate(DRIVERS,1);
        return;
    }
    if(y<98){
        if(x>=737){sort=(sort+1)%3;list();return;}
        if(loc<DATA || !dir.writable)return;
        if(x>=12 && x<105)edit(empty_slot(),0);
        else if(x>=105 && x<222){if(depth(loc)>=12)error=8;else edit(empty_slot(),1);}
        else if(x>=222 && x<292 && selected>=0)edit(selected,folder(selected));
        else if(x>=292 && x<418 && selected>=0 && !folder(selected)){clipboard=selected;cut=x>=355;}
        else if(x>=418 && x<481)paste();
        else if(x>=481 && x<576 && selected>=0){remove_item();return;}
        confirm=0;return;
    }
    confirm=0;
    if(!loc){
        if(hit(x,y,201,171,299,109))navigate(CROOT,1);
        if(hit(x,y,511,171,306,109))navigate(DATA,1);
        if(hit(x,y,201,329,187,68))navigate(APPS,1);
        if(hit(x,y,405,329,187,68))navigate(DRIVERS,1);
        if(hit(x,y,609,329,199,68))navigate(DATA,1);
        return;
    }
    if(y>=418){
        if(x>=686 && x<745 && page)page--;
        if(x>=767 && (page+1)*ROWS<count)page++;
        selected=-1;return;
    }
    if(y<141){sort=x>=599?2:sort==1?0:1;list();return;}
    int n=(y-141)/39+page*ROWS;
    if(n<count){
        int i=items[n],open=i==selected || x>=734;selected=i;
        if(open)open_item(i);
    }else selected=-1;
}
static void key(unsigned e){
    if(e&CLICK){click(e&4095,(e>>12)&4095);return;}
    if(!editing && !searching){
        if(e==8)navigate(parent(loc),1);
        else if(e==10 && selected>=0)open_item(selected);
        return;
    }
    error=0;
    char *s=searching?filter:field?doc.text:doc.name;
    int n=length(s);
    if(e==8 && n)s[n-1]=0;
    else if(e==10){
        if(searching)searching=0;
        else if(doc.folder)save(0);else field=1;
    }else if(n<(searching?18:field?240:23) && e>=32 && e<127 && (field || (e!='/'&& e!=92 && e!=':'))){
        s[n]=e;s[n+1]=0;
    }
    if(!editing){page=0;list();}
}
static void editor(void){
    box(24,18,92,36,10,0xeff3fa);label(52,25,"取消",INK,0);
    box(704,18,112,36,10,BLUE);label(742,25,"保存",WHITE,0);
    label(29,61,doc.folder?"文件夹名称":"文件名",DIM,0);
    box(28,88,786,46,10,field?0xf3f6fb:0xeff4ff);
    int end=label(43,99,doc.name,INK,1);
    if(!field)box(end,102,2,19,0,BLUE);
    if(!doc.folder){
        box(28,158,786,240,12,field?0xf1f6ff:0xf5f7fa);
        int x=45,y=171;
        for(int j=0;doc.text[j];j++){
            if(x>775){x=45;y+=25;}
            char s[]={doc.text[j],0};x=label(x,y,s,INK,1);
        }
        if(field)box(x,y+3,2,19,0,BLUE);
    }
    label(30,416,error?errors[error]:"英文输入，保存后重启仍可查看。",error?0xc32943:DIM,0);
}
static void toolbar(void){
    for(int i=0;i<4;i++)nav_icon(21+i*40,18,i,(i==0&&!index)||(i==1&&index==top)||(i==2&&!loc)?0xa9b5c8:INK);
    box(176,8,416,36,9,0xf1f5fc);
    int x=label(190,15,"此电脑",INK,0);
    if(loc){
        x=label(x,15,loc>=DATA?"   >   D:":"   >   C:",DIM,0);
        if(loc<=SYSTEM)x=label(x,15,"   >   System",loc==SYSTEM?INK:DIM,0);
        if(loc==APPS||loc==DRIVERS)label(x,15,loc==APPS?"   >   Apps":"   >   Drivers",INK,0);
        if(loc>DATA)label(label(x,15,depth(loc)>1?"   >   ...   >   ":"   >   ",DIM,0),15,dir.docs[loc-DATA-1].name,INK,0);
    }
    box(604,8,222,36,9,searching?0xe2ecff:0xf1f5fc);
    x=label(618,15,filter[0]||searching?filter:"搜索当前目录",DIM,0);
    if(searching)box(x,17,2,18,0,BLUE);
    box(0,52,FW,1,0,LINE);
    const char *buttons[]={"+ 新建文档","+ 新建文件夹","重命名","复制","剪切","粘贴","删除"};
    int xy[]={20,116,229,305,365,429,496};
    for(int j=0;j<7;j++){
        int enable=loc>=DATA && dir.writable && (j<2 || (j==5?clipboard>=0:selected>=0 && ((j!=3 && j!=4)||!folder(selected))));
        label(xy[j],64,j==6&&confirm?"确认删除":buttons[j],enable?(j==6?0xca354b:INK):0xa6b1c1,0);
    }
    label(741,64,sort==2?"大小排序":sort?"名称  ↓":"名称  ↑",BLUE,0);
    box(0,97,FW,1,0,LINE);
    box(0,98,178,FH-98,0,0xf7f9fe);
    const int ys[]={111,158,201,291,334},ids[]={HOME,CROOT,DATA,APPS,DRIVERS},icons[]={0,7,7,3,6};
    const char *titles[]={"此电脑","系统 (C:)","个人 (D:)","应用","驱动"};
    label(25,256,"快速访问",DIM,0);
    for(int j=0;j<5;j++){
        int on=ids[j]==loc||(loc>DATA && j==2)||(j==1 && (loc==SYSTEM||loc==APPS||loc==DRIVERS));
        if(on)box(9,ys[j],159,39,9,0xe3edff);
        icon(21,ys[j]+7,icons[j],24);label(56,ys[j]+7,titles[j],on?BLUE:INK,1);
    }
    label(22,422,"Atlas  /  0.4",DIM,0);
}
static void home(void){
    label(205,118,"设备和驱动器",INK,2);
    unsigned used=1025,docs=0;
    for(int j=0;j<18;j++)if(dir.files[j].path[0])used+=(dir.files[j].bytes+511)/512;
    for(int j=0;j<128;j++)if(dir.docs[j].name[0])docs++;
    for(int j=0;j<2;j++){
        int x=201+310*j;DiskInfo *d=&dir.disks[j];
        int mounted=j?(dir.writable!=0):(d->type!=0);
        box(x,171,299,109,14,0xf4f7fd);
        icon(x+15,197,7,48);
        label(x+76,186,j?"个人 (D:)":"系统 (C:)",INK,1);
        if(d->type)label(x+76,207,d->model,DIM,0);
        box(x+77,221,196,7,3,0xdce5f3);
        int progress=j?(int)docs*196/128:(int)used*196/(d->sectors?d->sectors:32768);
        if(progress>196)progress=196;
        if(progress)box(x+77,221,progress,7,3,j?GREEN:BLUE);
        if(j && dir.writable)number(x+76,236,docs," / 128 项    可读写",DIM,0);
        else if(j && !mounted)label(x+76,236,"未挂载",DIM,0);
        else if(j)label(x+76,236,"可读写",DIM,0);
        else if(d->sectors)number(x+76,236,(d->sectors+2047)/2048," MiB    只读",DIM,0);
        else number(x+76,236,used/2," KiB    只读",DIM,0);
    }
    label(205,291,"常用位置",INK,1);
    const char *quick[]={"应用","驱动","个人文件"};
    for(int j=0;j<3;j++){
        int x=202+j*204;box(x,329,187,68,11,0xf6f8fc);
        icon(x+16,345,3,36);label(x+64,350,quick[j],INK,1);
    }
    label(205,424,"2 个驱动器",DIM,0);
}
static void paint(void){
    box(0,0,FW,FH,0,WHITE);
    if(editing){editor();return;}
    toolbar();
    if(!loc){home();return;}
    label(211,108,"名称",DIM,0);label(475,108,"类型",DIM,0);label(618,108,"大小",DIM,0);
    box(200,138,622,1,0,LINE);
    for(int k=0;k<ROWS && k+page*ROWS<count;k++){
        int i=items[k+page*ROWS],y=141+k*39;
        if(i==selected)box(199,y,626,39,8,0xe6efff);
        int id=folder(i)?3:loc>=DATA?5:loc<=DRIVERS?6:app_id(name(i));
        icon(211,y+7,id,24);
        label(245,y+8,name(i),INK,0);
        const char *types[]={"桌面合成器","活动监视器","便笺","文件管理器","","文本文档","系统服务"};
        label(475,y+8,folder(i)?"文件夹":loc==DRIVERS?"设备驱动":types[id],DIM,0);
        if(!folder(i) && loc!=SYSTEM)number(618,y+8,loc>=DATA?size(i):(size(i)+1023)/1024,loc>=DATA?" B":" KiB",DIM,0);
        label(754,y+8,!folder(i)&&(id==0||id==6)?"详情":"打开",BLUE,0);
    }
    if(!count){icon(476,214,3,48);label(452,280,filter[0]?"没有匹配项":"文件夹为空",DIM,1);}
    box(196,416,622,1,0,LINE);
    if(error)label(207,425,errors[error],0xbb274b,0);
    else if(selected>=0 && loc<=SYSTEM){
        int x=number(207,425,size(selected)," 字节",DIM,0);
        number(label(x+20,425,"起始扇区  ",DIM,0),425,dir.files[selected].lba,"",DIM,0);
    }else{
        int x=number(207,425,count," 个项目",DIM,0);
        if(clipboard>=0)label(x+20,425,cut?"已剪切":"已复制",BLUE,0);
        else if(loc<DATA)label(x+20,425,"只读系统盘",DIM,0);
    }
    if(page)label(685,425,"上一页",BLUE,0);
    if((page+1)*ROWS<count)label(766,425,"下一页",BLUE,0);
}
void app(void){
    target(surface,FW,FH);reload();list();
    for(;;){
        unsigned e;while((e=call(EVENT,0)))key(e);
        paint();call(COMMIT,(u32)surface);call(WAIT,0);
    }
}
