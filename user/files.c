static int text_w(const char *,int,int);
#include "ui.h"
// Atlas 0.5: file manager over the StatFS volumes (real MBR partitions).
enum { HOME=0,LIST_Y=140,ROW_H=39 };
static int AW=FW,AH=FH;
static int list_rows(void){int r=(AH-46-LIST_Y)/ROW_H;return r<2?2:r;}
#define ROWS list_rows()
static FsReq req;
static u32 surface[WIN_MAX_PIXELS];
static Volume vols[IDE_SLOTS];
static DiskList disks;
static int diskPage;
static FsEntry list[256];
static int count,selected=-1,editing,field,confirm,error,scroll,sort,searching;
static int renameOnly;             /* rename an existing name without touching content */
static char origName[28];
// Breadcrumb hit areas captured while painting the toolbar.
enum { MAXSEG=10 };
static int segN,segX[MAXSEG],segEnd[MAXSEG];
static char segPath[MAXSEG][64];
// Whole-path editing from the toolbar path box.
static int pathEdit;
static char pathText[64];
static int atHome=1,vol,cur;        /* current volume and directory inode */
// Recycle bin: a folder at each volume root holding deleted items.
static const char binName[]="\xe5\x9b\x9e\xe6\x94\xb6\xe7\xab\x99";
static int inBin(void);
// Delete progress dialog state (one item processed per frame).
#define DL_MAX 128
static int dlOpen,dlMove,dlN,dlDone,dlAfter,dlTarget;
static void dl_step(void);
static void dl_collect(u32 inode,int depth);
static u32 dlList[DL_MAX];
static char dlLabel[30],dlNewName[28];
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
// 浏览服务的会话状态：只有在本进程被当作浏览服务拉起时才会生效。
static int dlgActive,dlgMode;
static void mid(int,int,int,int,const char *,u32,int);
static void dialog_bar(void);
static void file_dialog_reply(const char *);
static int dialog_pick(char *,int);
static int file_dialog_main(void);
static struct { char ext[8]; unsigned app; unsigned chosen; } assoc[16];
static int assocCount;
// Ownership / permissions: cached session identity and the Properties dialog.
static unsigned myUid,myRole;
static int propOpen,propMsg,propErr;
static FsReq preq;
static int propVol,propInode,propType,propSize,propBlocks,propFlags;
static unsigned propOwnerUid,propRole,propMode;
static char propName[28],propPath[64],propOwner[16];
static int propTab,propSigLoaded;
static SigQuery propSig;
static int sigDetailOpen,certOpen,certTab,sigSel,sigDetailTab,sigAdvSel;
#define PROP_W 580
#define PROP_H 420
#define SIGD_W 468
#define SIGD_H 536
#define CERT_W 468
#define CERT_H 536
#define MENU_W 168
#define MENU_ROW 32
#define MENU_TOP 6
static int menu_item_y(int k){return MENU_TOP+k*MENU_ROW+(k>=4?9:0);}
#define MENU_H (MENU_TOP+5*MENU_ROW+9+MENU_TOP)
static const char *errors[]={"","请输入有效名称","名称已存在","磁盘写入失败","目录已满","请先启动应用","请先清空该文件夹","名称过长","磁盘不可用","写入超出 4000 字节","找不到该路径","权限不足：需要所有者或管理员权限"};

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
static int ends(const char *s,const char *t);
static int app_icon(const char *name){
    if(ends(name,".deb") || !compare(name,"Store.stx"))return 22;
    if(ends(name,".html") || ends(name,".htm"))return 21;
    static const char *mods[]={"Prism.stx","Pulse.stx","Memo.stx","Atlas.stx","Beacon.stx","Settings.stx","Tools.stx","Viewer.stx","Desktop.stx","Terminal.stx","Browser.stx"};
    static const int ids[]={0,1,2,3,6,8,9,5,3,10,21};
    for(int i=0;i<11;i++)if(!compare(name,mods[i]))return ids[i];
    return 5;
}
static int ends(const char *s,const char *t){
    int n=length(s),m=length(t);
    if(n<m)return 0;
    for(int i=0;i<m;i++)if((s[n-m+i]|32)!=t[i])return 0;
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
static ArtQuery fileArt[257];
static int file_art(int row,FsEntry *e,int x,int y,int size){
    if(row<0 || row>=257)return 0;
    if(e->type==FS_DIR || (!ends(e->name,".elf") && !ends(e->name,".deb")))return 0;
    ArtQuery *r=fileArt+row;
    if(r->vol!=(u32)vol || r->inode!=e->inode){
        r->vol=vol;r->inode=e->inode;r->instance=0;r->art.magic=0;
        if(call(APP_ART,(u32)r))return 0;
    }
    return draw_art(x,y,size,&r->art);
}
static void take_entries(void){
    {int fr=ROWS;if(fr>256)fr=256;for(int i=0;i<=fr;i++)fileArt[i].inode=0;}
    count=0;
    for(int i=0;i<(int)req.count && i<256;i++){
        if(!contains(req.entries[i].name))continue;
        if(req.entries[i].type!=FS_DIR && dlgActive && dlgMode==FILEDLG_PKG && !ends(req.entries[i].name,".pkg"))continue;
        if(count<256)list[count++]=req.entries[i];
    }
    order();
    if(scroll>count-ROWS)scroll=count-ROWS;
    if(scroll<0)scroll=0;
}
static void reload(void){
    stat_vol(vol);
    req.vol=vol;req.parent=cur;req.count=0;req.result=0;
    if(call(FSTABLE,(u32)&req) || req.result<0){count=0;error=8;return;}
    copyb(path,req.path,64);
    take_entries();
}
static void navigate(int v,int inode,int push){
    if(v<0 || v>=IDE_SLOTS)return;
    if(push && (atHome || v!=vol || inode!=cur)){
        if(index==63){for(int i=0;i<63;i++){histVol[i]=histVol[i+1];histInode[i]=histInode[i+1];}index--;}
        histVol[++index]=vol;histInode[index]=cur;
        if(atHome){index--;}
        histVol[++index]=atHome?-1:vol;histInode[index]=atHome?-1:cur;top=index;
        if(atHome){index--;top=index;}
    }
    atHome=0;vol=v;cur=inode;selected=-1;scroll=editing=confirm=error=searching=0;filter[0]=0;pathEdit=0;
    menu=0;propOpen=0;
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
    static const char *n[]={"系统","活动监视器","便签","文件管理器","守护进程","设置","工具","文件查看器","桌面","测试","终端","StatkyOS WebDeck"};
    return p<12?n[p]:"应用";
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
    if(call(FSREAD,(u32)&req) || req.result<0){dialog(editName,"找不到文件或无法读取文件。",MSG_ERROR);return;}
    editSize=req.result;
    if(editSize>3999)editSize=3999;
    copyb(editText,req.data,editSize);editText[editSize]=0;
    renameOnly=0;editing=1;field=0;error=confirm=searching=0;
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
static void open_with(int i,int chooser){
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
            if(assoc[k].chosen && !chooser){hand_off(i,assoc[k].app);return;}
            break;
        }
    }
    owFor=i;menu=0;selected=i;error=0;
}
static void open_item(int i){
    if(i<0 || i>=count)return;
    FsEntry *e=&list[i];
    if(e->type==FS_DIR){navigate(vol,(int)e->inode,1);return;}
    if(ends(e->name,".deb")){
        SpawnReq file={vol,e->inode};
        if((int)call(STORE_ACTION,(u32)&file)<0)error=5;
        return;
    }
    if((ends(e->name,".stx") || ends(e->name,".elf") || ends(e->name,".exe"))){
        spawn_file(vol,e->inode);
        return;
    }
    // Documents go through the open-with chooser rather than straight into
    // the built-in editor.
    open_with(i,0);
}
static void start_new(int kind){
    if(!vols[vol].mounted){error=8;return;}
    newKind=kind;editInode=-1;editParent=cur;renameOnly=0;
    editName[0]=0;editText[0]=0;editSize=0;
    editing=1;field=0;error=confirm=searching=0;
}
static void save(void){
    char name[28];int n=0;
    while(editName[n] && n<28 && n<27){name[n]=editName[n];n++;}
    name[n]=0;
    error=0;
    if(!n || name[0]==' '){error=1;return;}
    if(length(editName)>27){error=7;return;}
    if(newKind==2 || editInode<0){
        req.vol=vol;req.parent=editParent;req.result=0;req.type=newKind==2?FS_DIR:FS_FILE;
        copyb(req.name,name,28);
        if(call(FSMKDIR,(u32)&req)){error=3;return;}
        if(req.result==-5){error=11;return;}
        if(req.result==-2){error=2;return;}
        if(req.result==-3){error=4;return;}
        if(req.result<0){error=3;return;}
        editInode=(int)req.result;
        if(newKind==2){editing=0;reload();return;}
    }else{
        if(compare(name,origName)){
            req.vol=vol;req.inode=editInode;req.result=0;
            copyb(req.name,name,28);
            if(call(FSRENAME,(u32)&req)){error=3;return;}
            if(req.result==-5){error=11;return;}
            if(req.result==-2){error=2;return;}
            if(req.result<0){error=3;return;}
            copyb(origName,name,28);
        }
        // Renaming only: keep the file content untouched.
        if(renameOnly){editing=0;error=0;reload();return;}
    }
    int sz=length(editText);
    if(sz>3999){error=9;return;}
    req.vol=vol;req.inode=editInode;req.size=sz;req.result=0;
    copyb(req.data,editText,sz+1);
    if(call(FSWRITE,(u32)&req) || req.result<0){error=req.result==-5?11:3;return;}
    editing=0;error=0;reload();
}
static void remove_item(void){
    if(selected<0)return;
    if(!confirm){confirm=1;return;}
    confirm=0;
    int i=selected;
    dlN=dlDone=dlAfter=0;dlMove=0;dlTarget=0;
    for(int k=0;k<28;k++)dlLabel[k]=list[i].name[k];
    dlLabel[27]=0;
    if(!inBin()){
        // Move to the volume's recycle bin instead of destroying the entry.
        // Folders are moved whole, contents included.
        int bin;
        if(resolve(vol,binName,&bin)<0){
            req.vol=vol;req.parent=0;req.result=0;req.type=FS_DIR;
            for(int k=0;k<28;k++)req.name[k]=0;
            for(int k=0;binName[k];k++)req.name[k]=binName[k];
            call(FSMKDIR,(u32)&req);
            if(req.result==-3){error=4;return;}
            if(resolve(vol,binName,&bin)<0){error=3;return;}
        }
        // Pick a name that does not collide with what is already in the bin.
        char base[28];for(int k=0;k<28;k++)base[k]=list[i].name[k];
        base[27]=0;
        int dot=-1;for(int k=0;base[k];k++)if(base[k]=='.')dot=k;
        for(int n=1;n<100;n++){
            char cand[28];int len=0;
            if(n==1){for(int k=0;base[k];k++)cand[len++]=base[k];}
            else{
                char suf[10];int sn=0;suf[sn++]=' ';suf[sn++]='(';
                int v=n;char tmp[4];int tn=0;do{tmp[tn++]='0'+v%10;v/=10;}while(v);
                while(tn)suf[sn++]=tmp[--tn];
                suf[sn++]=')';suf[sn]=0;
                int cut=dot>0?dot:28;
                for(int k=0;k<cut && len<27-sn;k++)cand[len++]=base[k];
                if(dot>0)for(int k=0;suf[k] && len<27;k++)cand[len++]=suf[k];
                else for(int k=0;suf[k] && len<27;k++)cand[len++]=suf[k];
                if(dot>0){int k=dot;for(;base[k] && len<27;k++)cand[len++]=base[k];}
            }
            cand[len]=0;
            req.vol=vol;req.parent=(u32)bin;req.count=0;req.result=0;
            int taken=0;
            if(!call(FSTABLE,(u32)&req) && req.result>=0){
                for(int e=0;e<(int)req.count;e++)if(!compare(req.entries[e].name,cand)){taken=1;break;}
            }
            if(taken)continue;
            for(int k=0;k<28;k++)dlNewName[k]=0;
            for(int k=0;cand[k] && k<27;k++)dlNewName[k]=cand[k];
            break;
        }
        if(!dlNewName[0]){error=3;return;}
        dlTarget=bin;dlMove=1;dlN=1;dlList[0]=(u32)list[i].inode;
    }else{
        // Inside the recycle bin a delete is permanent: collect the whole
        // subtree post-order so the progress is real.
        dl_collect((u32)list[i].inode,0);
        if(!dlN){error=3;return;}
    }
    dlOpen=1;selected=i;
}
// Collect a subtree post-order (children first) so a permanent delete can
// remove a whole folder one entry at a time with real progress.
static void dl_collect(u32 inode,int depth){
    if(depth>8)return;
    req.vol=vol;req.parent=inode;req.count=0;req.result=0;
    if(call(FSTABLE,(u32)&req) || req.result<0)return;
    int n=(int)req.count;
    for(int i=0;i<n;i++){
        u32 child=req.entries[i].inode;
        if(req.entries[i].type==FS_DIR)dl_collect(child,depth+1);
        if(dlN<DL_MAX)dlList[dlN++]=child;
    }
    if(depth==0 && dlN<DL_MAX)dlList[dlN++]=inode;
}
static void dl_step(void){
    if(!dlOpen)return;
    if(dlDone<dlN){
        int bad=0;
        if(dlMove){
            req.vol=vol;req.inode=dlList[0];req.parent=(u32)dlTarget;req.result=0;req.type=2;
            for(int k=0;k<28;k++)req.name[k]=dlNewName[k];
            if(call(FSRENAME,(u32)&req) || req.result<0)bad=req.result==-5?11:3;
            dlDone=1;
        }else{
            req.vol=vol;req.inode=dlList[dlDone];req.result=0;
            if(call(FSDELETE,(u32)&req) || req.result<0)bad=req.result==-5?11:3;
            dlDone++;
        }
        if(bad){error=bad;dlOpen=0;dlDone=0;selected=-1;reload();return;}
        if(dlDone>=dlN){selected=-1;reload();}
        return;
    }
    if(++dlAfter>16){dlOpen=0;error=0;}
}
static int inBin(void){
    // FSTABLE paths start with a slash: "/回收站" or "/回收站/...".
    const char *p=path;
    if(*p=='/')p++;
    int n=length(binName);
    for(int k=0;k<n;k++)if(p[k]!=binName[k])return 0;
    return p[n]==0 || p[n]=='/';
}
static char *putstr(char *p,const char *s){while(*s)*p++=*s++;return p;}
static int copytext(char *d,int n,const char *s){while(*s)d[n++]=*s++;d[n]=0;return n;}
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
    box(AW-138,18,112,36,10,BLUE);label(AW-100,25,"保存",WHITE,0);
    label(29,61,newKind==2?"文件夹名称":"文件名",DIM,0);
    box(28,88,AW-56,46,10,field?0xf3f6fb:0xeff4ff);
    int end=label(43,99,editName,INK,1);
    if(!field)box(end,102,2,19,0,BLUE);
    if(newKind!=2 && !renameOnly){
        box(28,158,AW-56,AH-222,12,field?0xf1f6ff:0xf5f7fa);
        int x=45,y=171;
        for(int j=0;j<editSize && editText[j];j++){
            if(x>AW-67){x=45;y+=25;}
            if(y>AH-82)break;
            char s[]={editText[j],0};x=label(x,y,s,INK,1);
        }
        if(field)box(x,y+3,2,19,0,BLUE);
    }
    label(30,AH-46,error?errors[error]:renameOnly?"输入新名称，按回车即可重命名。":"保存后写入磁盘，重启仍可查看。",error?0xc32943:DIM,0);
}
static void seg_add(const char *p,int x0,int x1){
    if(segN>=MAXSEG)return;
    segX[segN]=x0;segEnd[segN]=x1;
    int n=0;while(p[n] && n<63){segPath[segN][n]=p[n];n++;}segPath[segN][n]=0;
    segN++;
}
static void toolbar(void){
    int sx=AW-238,pw=sx-188;
    box(0,0,AW,52,0,0xeef3fa);
    {
        static const int navIds[]={IL_ARROW_LEFT,IL_ARROW_RIGHT,IL_ARROW_UP,IL_REFRESH};
        for(int i=0;i<4;i++){
            u32 c=(i==0&&!index)||(i==1&&index==top)||(i==2&&atHome)?0xa9b5c8:INK;
            lib_icon(21+i*40,14,navIds[i],24,c);
        }
    }
    box(176,8,pw,36,5,WHITE);
    segN=0;
    int x;
    if(pathEdit){
        x=label(190,15,pathText,INK,0);
        if(x>sx-28)x=sx-28;
        box(x,17,2,18,0,BLUE);
        box(190,42,pw-28,2,1,BLUE);
    }else{
        x=label(190,15,"此电脑",INK,0);
        if(!atHome){
            lib_icon(x+10,16,IL_ANGLE_RIGHT,20,DIM);
            int tx=x+10+20+4;
            x=label(tx,15,volume_title(vol),DIM,0);
            seg_add("/",tx,x);
            int p=0;
            char acc[64];int an=0;
            while(path[p]){
                while(path[p]=='/')p++;
                if(!path[p])break;
                int s=p;while(path[p] && path[p]!='/')p++;
                char seg[28];int m=p-s;if(m>27)m=27;
                for(int i=0;i<m;i++)seg[i]=path[s+i];seg[m]=0;
                acc[an++]='/';for(int i=0;i<m && an<63;i++)acc[an++]=seg[i];acc[an]=0;
                lib_icon(x+10,16,IL_ANGLE_RIGHT,20,DIM);
                int tx2=x+10+20+4;
                if(tx2<sx-20){x=label(tx2,15,seg,INK,0);seg_add(acc,tx2,x);}else break;
            }
        }
    }
    box(sx,8,222,36,5,WHITE);
    lib_icon(sx+10,14,IL_SEARCH,24,searching?BLUE:DIM);
    x=label(sx+38,15,filter[0]||searching?filter:"搜索当前目录",DIM,0);
    if(searching){box(x,17,2,18,0,BLUE);box(sx+2,42,218,2,1,BLUE);}
    box(0,52,AW,1,0,LINE);
    const char *buttons[]={"+ 新建文档","+ 新建文件夹","重命名","删除"};
    int xy[]={20,116,229,305};
    for(int j=0;j<4;j++){
        int enable=!atHome && vols[vol].mounted && (j<2 || selected>=0);
        if(j==2)box(217,64,1,21,0,LINE);
        label(xy[j],64,j==3&&confirm?"确认删除":buttons[j],enable?(j==3?0xca354b:INK):0xa6b1c1,0);
    }
    label(AW-101,64,sort==2?"大小排序":sort?"名称  ↓":"名称  ↑",BLUE,0);
    box(0,97,AW,1,0,LINE);
    box(177,106,1,AH-124,0,LINE);
    const int ys[]={111,158,201,291,334};
    const int icons[]={12,7,7,3,6};
    const char *titles[]={"此电脑","系统 /","个人 /home","应用","驱动"};
    box(20,248,136,1,0,LINE);
    label(25,256,"快速访问",DIM,0);
    for(int j=0;j<5;j++){
        int on=(j==0&&atHome)||(j==1&&!atHome&&vol==0)||(j==2&&!atHome&&vol==1);
        if(on){box(9,ys[j],159,39,5,0xf0f0f0);box(9,ys[j]+10,3,19,1,BLUE);}
        icon(23,ys[j]+9,icons[j],20);label(54,ys[j]+8,titles[j],INK,0);
    }

    // Recycle bin entry, one per volume (the bin folder at that volume's root).
    int by=377;
    if(!atHome && inBin()){box(9,by,159,39,5,0xf0f0f0);box(9,by+10,3,19,1,BLUE);}
    lib_icon(23,by+6,IL_TRASH,24,INK);label(54,by+8,"回收站",INK,0);
}
static void home(void){
    int dw=(AW-238)/2;
    label(205,122,"设备和驱动器",0x165d95,1);box(330,135,disks.count>4?AW-398:AW-360,1,0,LINE);
    if(disks.count>4)label(AW-18-text_w("切换磁盘",16,8),122,"切换磁盘",BLUE,0);
    for(int j=0;j<4 && diskPage+j<(int)disks.count;j++){
        DiskEntry *d=&disks.entries[diskPage+j];
        int x=201+(dw+8)*(j%2),y=154+74*(j/2);
        icon(x+6,y+9,7,36);
        char size[24],name[48];disk_capacity(size,d->mib);
        char *q=putnum(putstr(name,"磁盘 "),diskPage+j);*q=0;
        label(x+52,y,d->mounted?volume_title(d->slot):name,INK,1);
        label(x+dw-16-text_w(size,16,8),y+2,size,INK,0);
        if(d->mounted){
            Volume *v=&vols[d->slot];unsigned total=v->dataSectors;
            box(x+52,y+27,dw-72,5,2,LINE);
            int used=total?(total-v->freeSectors)*(dw-72)/total:0;
            if(used>0)box(x+52,y+27,used,5,2,BLUE);
            q=sizetext(name,v->freeSectors/2);q=putstr(q," 可用");*q=0;
            label(x+52,y+36,name,DIM,0);
        }else{
            char model[19];copyb(model,d->model,18);model[18]=0;
            label(x+52,y+30,model,DIM,0);
            label(x+dw-72,y+30,d->slot>=128?"仅识别":"未挂载",DIM,0);
        }
    }
    label(205,302,"常用位置",0x165d95,1);box(287,315,AW-319,1,0,LINE);
    const char *quick[]={"应用","驱动","个人文件"};
    int slot=(AW-222)/3;
    for(int j=0;j<3;j++){
        int x=202+j*slot;
        icon(x+8,339,3,48);label(x+66,352,quick[j],INK,0);
    }
    number_text(205,AH-38,disks.count," 个驱动器",DIM);
}
static int text_w(const char *s,int zh,int asc){
    int w=0;
    for(;*s;s++){u8 c=(u8)*s;if((c&0xc0)==0x80)continue;w+=c>=0x80?zh:asc;}
    return w;
}
// 把文字按字形实际墨迹范围垂直居中放进盒子（font.bin 基线不在格子中心）。
// 水平方向用 label 返回的真实终点宽度反推起点，避免等宽估算造成的偏移。
static void mid(int x,int y,int w,int h,const char *s,u32 c,int size){
    static const int inkTop[4]={3,4,6,8};
    static const int inkH[4]={13,16,19,26};
    int ty=y+(h-inkH[size]+1)/2-inkTop[size];
    int tw=text_w(s,size==3?15:size==2?13:9,9);
    int tx=x+(w-tw)/2;
    int end=label(tx,ty,s,c,size);
    int realW=end-tx;
    if(realW!=tw)label(x+(w-realW)/2,ty,s,c,size);
}
static const char *role_label(unsigned r){
    return r==ROLE_SYSTEM?"特殊权限":r==ROLE_ADMIN?"管理员":r==ROLE_USER?"普通用户":"来宾";
}
static void refresh_me(void){
    AccountInfo a;
    for(unsigned k=0;k<sizeof a;k++)((u8*)&a)[k]=0;
    call(WHOAMI,(u32)&a);
    myUid=a.uid;myRole=a.role;
}
static int owner_matches(unsigned owner){return myUid!=0 && owner==(unsigned)myUid;}
static int entry_can_modify(FsEntry *e){
    if(myRole==ROLE_SYSTEM)return 1;
    if(e->flags&IF_PROTECTED)return 0;
    if(owner_matches(e->owner))return (e->mode&FM_WRITE)!=0;
    if(myRole==ROLE_ADMIN)return 1;
    if(myRole<ROLE_USER)return 0;
    return (e->mode&(FM_WRITE<<4))!=0;
}
static int entry_can_delete(FsEntry *e){
    if(myRole==ROLE_SYSTEM)return 1;
    if(e->flags&IF_PROTECTED)return 0;
    if(owner_matches(e->owner))return (e->mode&FM_DELETE)!=0;
    if(myRole==ROLE_ADMIN)return 1;
    if(myRole<ROLE_USER)return 0;
    return e->type==FS_FILE && (e->mode&(FM_DELETE<<4))!=0;
}
static int prop_can_chmod(void){
    if(myRole==ROLE_SYSTEM)return 1;
    return myUid!=0 && propOwnerUid==(unsigned)myUid && !(propFlags&IF_PROTECTED);
}
static int prop_owned(void){
    if(myRole==ROLE_SYSTEM)return propOwnerUid==0;
    return myUid!=0 && propOwnerUid==(unsigned)myUid && !(propFlags&IF_PROTECTED);
}
static int prop_can_take(void){
    return myRole>=ROLE_ADMIN && !prop_owned();
}
static const char *prop_type_name(void){
    if(propType==FS_DIR)return "文件夹";
    if(ends(propName,".stx"))return "应用程序";
    if(ends(propName,".deb"))return "Debian 软件包";
    if(ends(propName,".elf"))return "Linux ELF";
    if(ends(propName,".html")||ends(propName,".htm"))return "HTML 文档";
    if(ends(propName,".exe"))return "应用程序";
    if(ends(propName,".sys")||ends(propName,".dll"))return "系统文件";
    return "文本文档";
}
static int load_prop_attr(void){
    preq.vol=(u32)propVol;preq.inode=(u32)propInode;preq.result=0;
    if(call(FSATTR,(u32)&preq) || preq.result<0)return -1;
    propType=preq.type;propSize=(int)preq.size;propBlocks=(int)preq.blocks;
    propOwnerUid=preq.ownerUid;propRole=preq.ownerRole;propMode=preq.mode;propFlags=preq.flags;
    for(int k=0;k<28;k++)propName[k]=preq.name[k];
    for(int k=0;k<64;k++)propPath[k]=preq.path[k];
    for(int k=0;k<16;k++)propOwner[k]=preq.ownerName[k];
    propName[27]=0;propPath[63]=0;propOwner[15]=0;
    return 0;
}
static void open_prop(int i){
    if(i<0 || i>=count)return;
    propOpen=1;propMsg=0;propErr=0;menu=0;propTab=0;propSigLoaded=0;
    sigDetailOpen=0;certOpen=0;certTab=2;sigSel=0;sigDetailTab=0;sigAdvSel=0;
    propVol=vol;propInode=(int)list[i].inode;
    if(load_prop_attr()<0){propOpen=0;error=3;}
}
static void prop_takeown(void){
    preq.vol=(u32)propVol;preq.inode=(u32)propInode;preq.result=0;
    if(call(FSTAKEOVER,(u32)&preq)){propMsg=2;propErr=1;return;}
    if(preq.result==0){
        if(load_prop_attr()<0){propOpen=0;return;}
        propMsg=1;propErr=0;
        // Reflect the new owner in the list behind the dialog.
        if(selected>=0 && selected<count){
            list[selected].owner=(u8)propOwnerUid;
            list[selected].flags=(u8)propFlags;
            list[selected].mode=(u8)propMode;
        }
    }else{propMsg=2;propErr=1;}
}
static void prop_toggle(int col,int otherRow){
    if(!prop_can_chmod())return;
    unsigned bit=col==0?FM_READ:col==1?FM_WRITE:FM_DELETE;
    if(otherRow)bit<<=4;
    unsigned nm=propMode;
    if(bit==FM_READ)nm^=1u;
    else if(bit==FM_WRITE)nm^=2u;
    else if(bit==FM_DELETE)nm^=4u;
    else if(bit==(FM_READ<<4))nm^=0x10u;
    else if(bit==(FM_WRITE<<4))nm^=0x20u;
    else if(bit==(FM_DELETE<<4))nm^=0x40u;
    preq.vol=(u32)propVol;preq.inode=(u32)propInode;preq.mode=nm;preq.result=0;
    if(call(FSCHMOD,(u32)&preq)){propMsg=2;propErr=1;return;}
    int rc=preq.result;
    if(load_prop_attr()<0){propOpen=0;return;}
    if(selected>=0 && selected<count){
        list[selected].owner=(u8)propOwnerUid;
        list[selected].flags=(u8)propFlags;
        list[selected].mode=(u8)propMode;
    }
    if(rc==0){propMsg=3;propErr=0;}
    else{propMsg=2;propErr=1;}
}
static void draw_perm_check(int x,int y,int on,int enabled){
    if(on){
        box(x,y,18,18,5,enabled?BLUE:0xa9c4e8);
        nav_line(x,y,38,82,68,110,WHITE,9);
        nav_line(x,y,68,110,122,44,WHITE,9);
    }else{
        box(x,y,18,18,5,enabled?0xa8b6cb:0xcbd4e0);
        box(x+2,y+2,14,14,4,enabled?WHITE:0xf1f4f8);
    }
}
// Right-aligned value that clips its head when it does not fit.
static void value_row(int x,int y,const char *s,int maxw,u32 color){
    while(*s && text_w(s,15,8)>maxw){s++;while((*s&0xc0)==0x80)s++;}
    int w=text_w(s,15,8);
    label(x-w,y,s,color,0);
}
static void load_prop_sig(void){
    if(propSigLoaded)return;
    for(unsigned k=0;k<sizeof propSig;k++)((u8*)&propSig)[k]=0;
    propSig.vol=(unsigned)propVol;propSig.inode=(unsigned)propInode;
    propSig.result=-1;
    int rc=sig_query(&propSig);
    if(rc)propSig.result=-1;
    if(sigSel<0 || (unsigned)sigSel>=propSig.count)sigSel=0;
    propSigLoaded=1;
}
static void draw_clipped(int x,int y,const char *s,int maxw,u32 color){
    if(text_w(s,15,8)<=maxw){label(x,y,s,color,0);return;}
    char buf[96];int bn=0,w=0;
    while(*s && bn<88){
        u8 c=(u8)*s;int cl=1;
        if((c&0xe0)==0xc0)cl=2;else if((c&0xf0)==0xe0)cl=3;else if((c&0xf8)==0xf0)cl=4;
        int cw=c>=0x80?15:8;
        if(w+cw+24>maxw)break;
        for(int k=0;k<cl && s[k];k++)buf[bn++]=s[k];
        s+=cl;w+=cw;
    }
    buf[bn++]='.';buf[bn++]='.';buf[bn++]='.';buf[bn]=0;
    label(x,y,buf,color,0);
}
static const char *sig_state_label(unsigned st){
    return st==SIGSTATUS_TRUSTED?"受信任":st==SIGSTATUS_UNKNOWN?"自签名":st==SIGSTATUS_INVALID?"签名无效":"无签名";
}
static u32 sig_state_color(unsigned st){
    return st==SIGSTATUS_TRUSTED?0x0058a6:st==SIGSTATUS_INVALID?0xc32943:st==SIGSTATUS_UNKNOWN?0xa15a00:DIM;
}
static void draw_general_tab(int x,int y,int rx){
    char val[96];
    int ly=y+124;
    label(x+24,ly,"类型",DIM,0);value_row(rx,ly,prop_type_name(),360,INK);ly+=23;
    label(x+24,ly,"位置",DIM,0);value_row(rx,ly,propPath,380,INK);ly+=23;
    label(x+24,ly,"大小",DIM,0);
    if(propType==FS_DIR){value_row(rx,ly,"-",360,INK);}
    else{
        char *q=val;
        if(propSize<1024){q=putnum(q,(unsigned)propSize);q=putstr(q," 字节");}
        else{
            unsigned t=((unsigned)propSize*10u+512u)/1024u;
            q=putnum(q,t/10);*q++='.';q=putnum(q,t%10);q=putstr(q," KiB");
            *q++=' ';*q++='(';q=putnum(q,(unsigned)propSize);q=putstr(q," 字节)");q=putstr(q,"");
        }
        *q=0;value_row(rx,ly,val,380,INK);
    }
    ly+=23;
    label(x+24,ly,"占用空间",DIM,0);
    {
        unsigned kb=((unsigned)propBlocks*512u+1023u)/1024u;
        char *q=putnum(val,kb);q=putstr(q," KiB");*q=0;
        value_row(rx,ly,val,360,INK);
    }
    ly+=23;
    label(x+24,ly,"所有者",DIM,0);
    {
        char *q=putstr(val,propOwner);q=putstr(q,"（");q=putstr(q,role_label(propRole));q=putstr(q,"）");*q=0;
        value_row(rx,ly,val,380,INK);
    }
    box(x+20,y+242,PROP_W-40,1,0,LINE);
    int can=prop_can_chmod();
    label(x+24,y+252,"权限",INK,1);
    if(!can)label(x+72,y+254,propFlags&IF_PROTECTED?"受系统保护":"只读查看",DIM,0);
    const char *cl[]={"读","写","删除"};
    int cbx[3]={x+150,x+222,x+294};
    int oy=y+276,ty=y+304;
    label(x+24,oy+3,"所有者",DIM,0);
    label(x+24,ty+3,"其他用户",DIM,0);
    for(int col=0;col<3;col++){
        unsigned bit=col==0?FM_READ:col==1?FM_WRITE:FM_DELETE;
        draw_perm_check(cbx[col],oy,(propMode&bit)!=0,can);
        label(cbx[col]+24,oy+3,cl[col],can?INK:0x8b96a8,0);
        draw_perm_check(cbx[col],ty,(propMode&(bit<<4))!=0,can);
        label(cbx[col]+24,ty+3,cl[col],can?INK:0x8b96a8,0);
    }
    if(propMsg){
        const char *m=propMsg==1?"已取得所有权，现在可以修改权限或删除。":
                      propMsg==3?"权限已更新。":"操作被拒绝：权限不足。";
        draw_clipped(x+24,y+336,m,PROP_W-48,propErr?0xc32943:0x0f7b0f);
    }else if(propFlags&IF_PROTECTED){
        draw_clipped(x+24,y+336,"受系统保护：管理员需先取得所有权才能修改。",PROP_W-48,0x9a6700);
    }
    // Bottom buttons on the General tab.
    int take=prop_can_take();
    box(x+24,y+366,172,36,10,take?BLUE:0xeef2fa);
    if(take)label(x+24+28,y+374,"取得所有权",WHITE,1);
    else label(x+24+ (myRole>=ROLE_ADMIN?30:22),y+374,myRole>=ROLE_ADMIN?"已拥有所有权":"需要管理员权限",myRole>=ROLE_ADMIN?DIM:0x8b96a8,0);
}
static void draw_cert_icon(int,int,int,int);
static void draw_sig_tab(int x,int y){
    load_prop_sig();
    int px=x+24,pw=PROP_W-48;
    if(propSig.result<0){
        box(px,y+126,pw,48,10,0xfdf1f2);
        label(px+16,y+136,"无法读取数字签名信息",0xc32943,1);
        draw_clipped(px+16,y+166,"文件不可读，或当前用户没有读取权限。",pw-32,DIM);
        draw_clipped(px+16,y+190,"请确认文件仍存在且具有读取权限后重新验证。",pw-32,DIM);
        return;
    }
    unsigned st=propSig.overall;
    const char *summary=st==SIGSTATUS_TRUSTED?"数字签名有效，发布者受信任":
                        st==SIGSTATUS_UNKNOWN?"数字签名来自未知发布者或自签名证书":
                        st==SIGSTATUS_INVALID?"数字签名无效，文件内容可能已被篡改":
                        "此文件没有数字签名";
    u32 sc=sig_state_color(st);
    u32 bg=st==SIGSTATUS_TRUSTED?0xe8f1fb:st==SIGSTATUS_UNKNOWN?0xfff6e0:st==SIGSTATUS_INVALID?0xfdeff0:0xf1f4f8;
    box(px,y+124,pw,42,10,bg);
    icon(px+10,y+133,23,24);
    label(px+42,y+134,summary,sc,1);
    // Summary line: signature count + required privilege.
    char line[80];int n=0;
    n=copytext(line,n,"共 ");
    {char nb[12];char *q=putnum(nb,propSig.count);*q=0;n=copytext(line,n,nb);}
    n=copytext(line,n," 个数字签名");
    if(propSig.requiredPriv==PRIV_ADMIN)n=copytext(line,n,"    |    清单要求：管理员权限");
    else if(propSig.hasManifest)n=copytext(line,n,"    |    清单要求：普通用户权限");
    line[n]=0;
    label(px,y+172,line,DIM,0);
    if(propSig.count==0){
        label(px,y+198,"此文件未附带数字签名或签名清单。",INK,0);
        label(px,y+224,"若它请求管理员权限，系统将显示黄色警告，提示来自未知发布者。",DIM,0);
        label(px,y+250,"系统仍会拦截 SYSTEM 权限申请；普通用户程序不会触发管理员授权。",DIM,0);
        return;
    }
    // List every signature record (up to four), each with signer, issuer,
    // algorithm and timestamp-verified signing time.
    int sy=y+194;
    for(unsigned k=0;k<propSig.count && k<SIG_MAX;k++){
        SignatureEntry *e=&propSig.sig[k];
        int sel=(int)k==sigSel;
        box(px,sy,pw,38,8,sel?0xe7f1fc:0xfafbfd);
        box(px,sy,3,38,1,sel?BLUE:sig_state_color(e->status));
        const char *signer=e->signer[0]?e->signer:"未知签名者";
        draw_clipped(px+12,sy+3,signer,300,INK);
        const char *sl=sig_state_label(e->status);
        int sw=text_w(sl,15,8);
        label(px+pw-12-sw,sy+3,sl,sig_state_color(e->status),0);
        // Second line: issuer | algorithm | signing time (+ timestamp status).
        const char *issuer=e->issuer[0]?e->issuer:"未知颁发者";
        draw_clipped(px+12,sy+22,issuer,170,DIM);
        int ax=px+188;
        const char *alg=e->algorithm==SIGALG_RSA2048_SHA256?"RSA-2048/SHA-256":e->algorithm?"未知算法":"无算法";
        draw_clipped(ax,sy+22,alg,126,DIM);
        int tx=px+320;
        if(e->timestampOk && e->timestampTime){
            char tb[28];ui_fmt_time(e->timestampTime,tb);
            char line2[64];int m=0;m=copytext(line2,m,tb);m=copytext(line2,m," 已验证");line2[m]=0;
            draw_clipped(tx,sy+22,line2,(px+pw-12)-tx,0x0058a6);
        }else if(e->signedTime){
            char tb[28];ui_fmt_time(e->signedTime,tb);
            char line2[64];int m=0;m=copytext(line2,m,tb);m=copytext(line2,m," 未验证");line2[m]=0;
            draw_clipped(tx,sy+22,line2,(px+pw-12)-tx,0xa15a00);
        }else{
            draw_clipped(tx,sy+22,"无签名时间",(px+pw-12)-tx,DIM);
        }
        sy+=40;
    }
    if(propSig.count>2 && sy>y+350){
        // Four records still fit at 40 px each; this guard only protects clipping.
        sy=y+350;
    }
}
static void hexstr(const unsigned char *b,int n,char *out){
    static const char h[]="0123456789ABCDEF";
    for(int i=0;i<n;i++){out[i*2]=h[b[i]>>4];out[i*2+1]=h[b[i]&15];}
    out[n*2]=0;
}
static void fmt_date(unsigned t,char *out){
    char tmp[32];ui_fmt_time(t,tmp);
    int i=0;while(tmp[i] && tmp[i]!=' '){out[i]=tmp[i];i++;}
    out[i]=0;
}
static SignatureEntry *sig_current(void){
    if(sigSel<0 || (unsigned)sigSel>=propSig.count || (unsigned)sigSel>=SIG_MAX)return 0;
    return &propSig.sig[sigSel];
}
static void draw_window_frame(int x,int y,int w,int h,const char *title){
    box(x-3,y-3,w+6,h+6,18,0xb7c2d4);
    box(x-2,y-2,w+4,h+4,17,0xd5deeb);
    box(x,y,w,h,14,0xf5f7fb);
    box(x,y,w,44,14,WHITE);
    box(x,y+28,w,16,0,WHITE);
    box(x+1,y+44,w-2,1,0,0xdde4ee);
    label(x+18,y+12,title,INK,1);
    lib_icon(x+w-40,y+12,IL_CROSS,20,DIM);
}
static void draw_btn(int x,int y,int w,int h,const char *s,u32 bg,u32 fg){
    box(x,y,w,h,8,bg);
    int tw=text_w(s,16,8);
    label(x+(w-tw)/2,y+(h-20)/2,s,fg,1);
}
// Certificate document icon (shared with the independent SigView windows).
static void draw_cert_icon(int x,int y,int w,int h){
    int sz=w<h?w:h;
    icon(x+(w-sz)/2,y+(h-sz)/2,23,sz);
}
static void group_box(int x,int y,int w,int h,const char *title){
    box(x,y,w,h,9,0xcbd5e2);
    box(x+1,y+1,w-2,h-2,8,WHITE);
    label(x+16,y+9,title,INK,0);
}
static void draw_field(int x,int y,int w,int h,const char *s,u32 bg){
    box(x,y,w,h,6,0xb9c6d8);
    box(x+1,y+1,w-2,h-2,5,bg);
    draw_clipped(x+10,y+6,s,w-20,INK);
}
static void draw_sig_detail(void){
    load_prop_sig();
    int x=(AW-SIGD_W)/2,y=(AH-SIGD_H)/2;
    draw_window_frame(x,y,SIGD_W,SIGD_H,"数字签名详细信息");
    if(propSig.result<0 || propSig.count==0 || !sig_current()){
        label(x+30,y+96,"没有可显示的数字签名。",DIM,1);
        box(x+1,y+SIGD_H-58,SIGD_W-2,1,0,LINE);
        draw_btn(x+SIGD_W-20-86,y+SIGD_H-46,86,32,"确定",0xeef2fa,INK);
        return;
    }
    SignatureEntry *e=sig_current();
    int good=e->status==SIGSTATUS_TRUSTED;
    int bad=e->status==SIGSTATUS_INVALID;
    u32 sc=sig_state_color(e->status);
    // Windows-style 常规 / 高级 tabs.
    label(x+22,y+55,"常规",sigDetailTab==0?INK:DIM,1);
    label(x+98,y+55,"高级",sigDetailTab==1?INK:DIM,1);
    if(sigDetailTab==0)box(x+16,y+78,44,3,1,BLUE);
    else box(x+92,y+78,44,3,1,BLUE);
    box(x+16,y+82,SIGD_W-32,1,0,LINE);
    if(sigDetailTab==0){
        draw_cert_icon(x+20,y+96,44,46);
        label(x+80,y+94,"数字签名信息",INK,1);
        label(x+80,y+120,good?"此数字签名正常。":bad?"此数字签名无效。":"此数字签名不受信任。",good?INK:sc,0);
        // Signer information group.
        group_box(x+14,y+152,SIGD_W-28,192,"签名者信息(S)");
        char name[64],when[48];
        const char *sn=e->signer[0]?e->signer:"未知签名者";
        int nn=0;while(sn[nn] && nn<60){name[nn]=sn[nn];nn++;}name[nn]=0;
        if(e->signedTime)ui_fmt_time(e->signedTime,when);
        else{int m=0;const char *z="无签名时间";while(*z)when[m++]=*z++;when[m]=0;}
        label(x+30,y+189,"名称:",INK,0);
        draw_field(x+100,y+180,344,30,name,0xf8fafd);
        label(x+30,y+227,"电子邮件:",INK,0);
        draw_field(x+100,y+218,344,30,"不可用",0xf2f4f8);
        label(x+30,y+265,"签名时间:",INK,0);
        draw_field(x+100,y+256,344,30,when,0xf8fafd);
        draw_btn(x+SIGD_W-24-132,y+298,132,28,"查看证书(V)",0xeef2fa,INK);
        // Countersignature / timestamp group.
        group_box(x+14,y+354,SIGD_W-28,116,"副署(U)");
        int tx=x+28,ty=y+384,tw=412,th=54;
        box(tx,ty,tw,th,4,0xb9c6d8);
        box(tx+1,ty+1,tw-2,th-2,3,WHITE);
        box(tx+1,ty+1,tw-2,21,2,0xf0f4fa);
        label(tx+8,ty+5,"签名者姓名",DIM,0);
        box(tx+124,ty+1,1,21,0,0xd3dce8);
        label(tx+132,ty+5,"电子邮件地址",DIM,0);
        box(tx+252,ty+1,1,21,0,0xd3dce8);
        label(tx+260,ty+5,"时间戳",DIM,0);
        draw_clipped(tx+8,ty+29,name,112,INK);
        label(tx+132,ty+29,"不可用",INK,0);
        if(e->timestampOk && e->timestampTime){char ts[40];ui_fmt_time(e->timestampTime,ts);draw_clipped(tx+260,ty+29,ts,144,INK);}
        else{if(e->signedTime){char ts[40];ui_fmt_time(e->signedTime,ts);draw_clipped(tx+260,ty+29,ts,144,INK);}else label(tx+260,ty+29,"不可用",DIM,0);}
        draw_btn(x+SIGD_W-24-118,y+442,118,24,"详细信息(D)",0xeef2fa,INK);
    }else{
        label(x+18,y+94,"签名详细信息(S):",INK,0);
        char serial[40],thumb[40],d8[24],digest[48],issuer[64],tsb[64];
        hexstr(e->serial,16,serial);hexstr(e->thumb,16,thumb);hexstr(e->thumb,8,d8);
        int dn=0;const char *dp="04 20 ";while(*dp)digest[dn++]=*dp++;
        const char *q=d8;while(*q)digest[dn++]=*q++;digest[dn++]='.';digest[dn++]='.';digest[dn++]='.';digest[dn]=0;
        const char *is=e->issuer[0]?e->issuer:"未知颁发者";
        int in=0;while(*is && in<60)issuer[in++]=*is++;issuer[in]=0;
        if(e->timestampOk && e->timestampTime){
            char tb[40];ui_fmt_time(e->timestampTime,tb);
            int m=0;const char *z="时间戳 ";while(*z)tsb[m++]=*z++;
            z=tb;while(*z)tsb[m++]=*z++;z=" 已验证";while(*z)tsb[m++]=*z++;tsb[m]=0;
        }else{int m=0;const char *z="未提供有效时间戳";while(*z)tsb[m++]=*z++;tsb[m]=0;}
        const char *fields[12]={"版本","颁发者","序列号","摘要算法","摘要加密算法","经过验证的属性","  内容类型","  1.3.6.1.4.1.31...","  消息摘要","  1.3.6.1.4.1.31...","未经身份验证的属性","  时间戳"};
        const char *vals[12]={"V2",issuer,serial,"sha256","RSA","","06 0a 2b 06 01 04 01 82 37...","30 0c 06 0a 2b 06 01 04 01...",digest,"30 4a a0 24 80 22 00 4d 00...","",tsb};
        int tx=x+16,ty=y+116,tw=SIGD_W-32,th=262;
        box(tx,ty,tw,th,6,0xb9c6d8);
        box(tx+1,ty+1,tw-2,th-2,5,0xffffff);
        box(tx+1,ty+1,tw-2,25,2,0xf0f4fa);
        label(tx+8,ty+6,"字段",DIM,0);
        label(tx+134,ty+6,"值",DIM,0);
        box(tx+126,ty+1,1,25,0,0xd3dce8);
        int sel=sigAdvSel;if(sel<0||sel>11)sel=0;
        for(int i=0;i<12;i++){
            int ry=ty+27+i*19;
            if(i==sel){box(tx+2,ry-1,tw-16,19,0,0xe7f1fc);box(tx+2,ry-1,2,19,0,BLUE);}
            u32 fc=(i==5||i==10)?BLUE:INK;
            draw_clipped(tx+8,ry+1,fields[i],118,fc);
            draw_clipped(tx+134,ry+1,vals[i],tw-172,INK);
        }
        // Scrollbar on the right of the field grid.
        box(tx+tw-11,ty+28,5,th-40,2,0xdde4ee);
        box(tx+tw-11,ty+28,5,92,2,0xb3c0d2);
        label(x+18,y+390,"值(V):",INK,0);
        box(x+16,y+408,SIGD_W-32,66,7,0xb9c6d8);
        box(x+17,y+409,SIGD_W-34,64,6,WHITE);
        draw_clipped(x+26,y+418,vals[sel],SIGD_W-52,INK);
    }
    box(x+1,y+SIGD_H-58,SIGD_W-2,1,0,LINE);
    draw_btn(x+SIGD_W-20-86,y+SIGD_H-46,86,32,"确定",0xeef2fa,INK);
}
static void draw_cert_node(int x,int y,int w,const char *tag,const char *name,const char *state,const char *l2,const char *l3,u32 chip,u32 stateCol){
    box(x,y,w,64,9,0xbfcbd9);
    box(x+1,y+1,w-2,62,8,WHITE);
    box(x,y+12,4,40,2,chip);
    int tw=text_w(tag,15,8);
    box(x+14,y+6,tw+16,22,6,chip);
    label(x+22,y+8,tag,WHITE,0);
    draw_clipped(x+14+tw+24,y+7,name,210,INK);
    int sw=text_w(state,15,8);
    label(x+w-14-sw,y+8,state,stateCol,0);
    draw_clipped(x+14,y+29,l2,w-28,DIM);
    draw_clipped(x+14,y+44,l3,w-28,DIM);
}
static void draw_cert_window(void){
    load_prop_sig();
    int x=(AW-CERT_W)/2,y=(AH-CERT_H)/2;
    draw_window_frame(x,y,CERT_W,CERT_H,"证书");
    if(propSig.result<0 || propSig.count==0 || !sig_current()){
        label(x+30,y+96,"没有可显示的证书。",DIM,1);
        box(x+1,y+CERT_H-58,CERT_W-2,1,0,LINE);
        draw_btn(x+CERT_W-20-86,y+CERT_H-46,86,32,"关闭",0xeef2fa,INK);
        return;
    }
    SignatureEntry *e=sig_current();
    int good=e->status==SIGSTATUS_TRUSTED;
    int bad=e->status==SIGSTATUS_INVALID;
    u32 sc=sig_state_color(e->status);
    const char *signer=e->signer[0]?e->signer:"未知签名者";
    const char *issuer=e->issuer[0]?e->issuer:"未知颁发者";
    draw_cert_icon(x+20,y+54,44,46);
    label(x+78,y+52,signer,INK,2);
    label(x+78,y+82,good?"代码签名证书 - 内置根 CA 信任":bad?"签名无效 - 证书链验证失败":"自签名证书 - 不受信任",sc,0);
    char trustline[140];int tl=0;tl=copytext(trustline,tl,"颁发者: ");tl=copytext(trustline,tl,issuer);trustline[tl]=0;
    draw_clipped(x+78,y+100,trustline,CERT_W-98,DIM);
    // Three Windows certificate tabs.
    const char *tabs[3]={"常规","详细信息","证书路径"};
    int tx[3]={x+22,x+98,x+206};
    for(int k=0;k<3;k++){
        label(tx[k],y+124,tabs[k],certTab==k?INK:DIM,1);
        if(certTab==k)box(tx[k]-6,y+146,text_w(tabs[k],16,8)+12,3,1,BLUE);
    }
    box(x+16,y+150,CERT_W-32,1,0,LINE);
    int cx=x+16,cy=y+158,cw=CERT_W-32,ch=310;
    box(cx,cy,cw,ch,8,0xb9c6d8);
    box(cx+1,cy+1,cw-2,ch-2,7,WHITE);
    if(certTab==0){
        char valid[64];
        if(good){int m=0;const char *z="2026/1/1 至 2036/1/1";while(*z)valid[m++]=*z++;valid[m]=0;}
        else if(e->signedTime){fmt_date(e->signedTime,valid);int m=0;while(valid[m])m++;const char *z="（签名时）";while(*z)valid[m++]=*z++;valid[m]=0;}
        else{int m=0;const char *z="-";while(*z)valid[m++]=*z++;valid[m]=0;}
        const char *labels[]={"证书名称","颁发给","颁发者","有效期","公钥","信任状态","说明"};
        const char *vals[]={signer,signer,issuer,valid,"RSA-2048（e=65537）",sig_state_label(e->status),
            good?"此证书由系统内置根证书直接签发并验证":
            bad?"签名摘要或时间戳校验失败，证书不受信任":"签发者不在系统内置受信任根证书列表中"};
        for(int i=0;i<7;i++){
            int yy=cy+18+i*30;
            label(cx+14,yy,labels[i],DIM,0);
            draw_clipped(cx+108,yy,vals[i],cw-124,i==5?sc:INK);
        }
    }else if(certTab==1){
        char serial[40],thumb[40],tb[40],tsb[80];
        hexstr(e->serial,16,serial);hexstr(e->thumb,16,thumb);
        if(e->signedTime)ui_fmt_time(e->signedTime,tb);else{tb[0]='-';tb[1]=0;}
        if(e->timestampOk && e->timestampTime){char t2[40];ui_fmt_time(e->timestampTime,t2);int m=0;tsb[m]=0;m=copytext(tsb,m,t2);m=copytext(tsb,m,"  已验证");tsb[m]=0;}
        else{tsb[0]=0;copytext(tsb,0,"未验证或未提供");}
        const char *labels[]={"版本","序列号","签名算法","摘要算法","公钥","颁发者","使用者","公钥指纹","签名时间","时间戳","状态"};
        const char *vals[]={"V3",serial,"SHA256withRSA","SHA-256","RSA 2048 位（e=65537）",issuer,signer,thumb,tb,tsb,sig_state_label(e->status)};
        for(int i=0;i<11;i++){
            int yy=cy+16+i*22;
            label(cx+14,yy,labels[i],DIM,0);
            draw_clipped(cx+126,yy,vals[i],cw-140,i==10?sc:INK);
        }
    }else{
        int nx=cx+12,nw=cw-24;
        char ser[40];
        if(good){
            int ny=cy+8;
            draw_cert_node(nx,ny,nw,"根证书","Statky Development CA","内置受信任根 CA",
                "序列号 6E634CF573735404E83E3F59F4A98199","有效期 2026/1/1 至 2036/1/1",BLUE,BLUE);
            box(nx+34,ny+66,2,16,1,0xb8c5d8);label(nx+44,ny+65,"签发",DIM,0);
            ny+=82;
            hexstr(e->serial,16,ser);
            char l2[80];int m=0;const char *z="序列号 ";while(*z)l2[m++]=*z++;z=ser;while(*z)l2[m++]=*z++;l2[m]=0;
            draw_cert_node(nx,ny,nw,"代码签名证书",signer,"受系统信任",l2,"RSA-2048 / SHA-256 · 根证书签发",BLUE,BLUE);
            box(nx+34,ny+66,2,16,1,0xb8c5d8);label(nx+44,ny+65,"时间戳",DIM,0);
            ny+=82;
            char tsline[80];
            if(e->timestampOk && e->timestampTime){char t2[40];ui_fmt_time(e->timestampTime,t2);int r=0;const char *z2="时间戳 ";while(*z2)tsline[r++]=*z2++;z2=t2;while(*z2)tsline[r++]=*z2++;z2=" 已验证";while(*z2)tsline[r++]=*z2++;tsline[r]=0;}
            else{int r=0;const char *z2="时间戳未验证或未提供";while(*z2)tsline[r++]=*z2++;tsline[r]=0;}
            draw_cert_node(nx,ny,nw,"时间戳机构","Statky Timestamp Authority",e->timestampOk?"已验证":"未验证",
                "序列号 A86D07A0D37996246BBA4585B441FAB3",tsline,e->timestampOk?BLUE:0xa15a00,e->timestampOk?BLUE:0xa15a00);
            box(cx+12,cy+256,cw-24,40,8,0xeaf4ff);
            label(cx+24,cy+268,"证书链已验证至系统内置受信任根 CA。",0x0058a6,0);
        }else{
            int ny=cy+8;
            hexstr(e->serial,16,ser);
            char l2[80];int m=0;const char *z="序列号 ";while(*z)l2[m++]=*z++;z=ser;while(*z)l2[m++]=*z++;l2[m]=0;
            draw_cert_node(nx,ny,nw,"自签名证书",signer,"不受信任",l2,"证书链未连接到内置根 CA",0xa15a00,0xa15a00);
            box(nx+34,ny+66,2,16,1,0xb8c5d8);label(nx+44,ny+65,"系统内置根证书",DIM,0);
            ny+=82;
            draw_cert_node(nx,ny,nw,"根证书","Statky Development CA","未被此证书信任",
                "序列号 6E634CF573735404E83E3F59F4A98199","有效期 2026/1/1 至 2036/1/1",0x8b96a8,0x8b96a8);
            box(cx+12,cy+238,cw-24,58,8,0xfff6e0);
            label(cx+24,cy+250,"证书路径不完整：无法验证到内置 CA。",0xa15a00,0);
            label(cx+24,cy+270,"因此发布者被标记为未知，不受系统信任。",0xa15a00,0);
        }
    }
    box(x+1,y+CERT_H-58,CERT_W-2,1,0,LINE);
    draw_btn(x+CERT_W-20-86,y+CERT_H-46,86,32,"关闭",0xeef2fa,INK);
}
static void draw_props(void){
    int x=(AW-PROP_W)/2,y=(AH-PROP_H)/2;
    int rx=x+PROP_W-24;
    box(x-2,y-2,PROP_W+4,PROP_H+4,14,0xd6dfee);
    box(x,y,PROP_W,PROP_H,13,WHITE);
    if(selected<0 || selected>=count || !file_art(ROWS,&list[selected],x+22,y+18,36))
        icon(x+22,y+18,propType==FS_DIR?3:app_icon(propName),36);
    int nw=text_w(propName,16,8);
    if(nw>330){nw=330;}
    label(x+70,y+15,propName,INK,1);
    label(x+70,y+42,prop_type_name(),DIM,0);
    lib_icon(x+PROP_W-44,y+16,IL_CROSS,20,DIM);
    // Windows-style property tabs.
    label(x+36,y+80,"常规",propTab==0?INK:DIM,1);
    label(x+132,y+80,"数字签名",propTab==1?INK:DIM,1);
    if(propTab==0)box(x+30,y+106,58,3,1,BLUE);
    else box(x+126,y+106,88,3,1,BLUE);
    box(x+20,y+109,PROP_W-40,1,0,LINE);
    if(propTab==0)draw_general_tab(x,y,rx);
    else draw_sig_tab(x,y);
    box(x+PROP_W-24-96,y+366,96,36,10,0xeef2fa);
    int tw=text_w("关闭",16,8);label(x+PROP_W-24-96+(96-tw)/2,y+374,"关闭",INK,1);
    if(propTab==1){
        box(x+24,y+366,120,36,10,propSig.count?0xeef2fa:0xf6f7fa);
        int dw=text_w("详细信息",16,8);
        label(x+24+(120-dw)/2,y+374,"详细信息",propSig.count?INK:0xa6b1c1,1);
        box(x+152,y+366,96,36,10,0xeef2fa);
        int rw=text_w("重新验证",16,8);
        label(x+152+(96-rw)/2,y+374,"重新验证",INK,1);
    }
}
static int prop_hit(int x,int y){
    int px=(AW-PROP_W)/2,py=(AH-PROP_H)/2;
    if(hit(x,y,px+PROP_W-54,py+6,48,48)||hit(x,y,px+PROP_W-24-96,py+366,96,36)){propOpen=0;return 1;}
    if(hit(x,y,px+20,py+72,100,40)){propTab=0;return 1;}
    if(hit(x,y,px+122,py+72,128,40)){propTab=1;propSigLoaded=0;return 1;}
    if(propTab==1){
        if(hit(x,y,px+24,py+366,120,36)){
            if(propSig.count)sigview_open((unsigned)propVol,(unsigned)propInode,(unsigned)sigSel,SIGVIEW_DETAIL);
            return 1;
        }
        if(hit(x,y,px+152,py+366,96,36)){propSigLoaded=0;return 1;}
        int sx=px+24,sy=py+194;
        for(unsigned k=0;k<propSig.count && k<SIG_MAX;k++){
            if(hit(x,y,sx,sy+(int)k*40,PROP_W-48,38)){sigSel=(int)k;return 1;}
        }
        return 1;
    }
    if(hit(x,y,px+24,py+366,172,36)){if(prop_can_take())prop_takeown();return 1;}
    if(prop_can_chmod()){
        int cbx[3]={px+150,px+222,px+294};
        for(int col=0;col<3;col++){
            if(hit(x,y,cbx[col]-2,py+274,70,28)){prop_toggle(col,0);return 1;}
            if(hit(x,y,cbx[col]-2,py+302,70,28)){prop_toggle(col,1);return 1;}
        }
    }
    return 1;
}
static void draw_menu(void){
    if(menuX>AW-MENU_W-2)menuX=AW-MENU_W-2;
    if(menuY>AH-MENU_H-2)menuY=AH-MENU_H-2;
    if(menuX<2)menuX=2;
    if(menuY<2)menuY=2;
    box(menuX-1,menuY-1,MENU_W+2,MENU_H+2,13,0xd6dfee);
    box(menuX,menuY,MENU_W,MENU_H,12,WHITE);
    const char *items[]={"打开","打开方式...","重命名","删除","属性"};
    for(int k=0;k<5;k++){
        int iy=menuY+menu_item_y(k);
        if(k==4)box(menuX+10,menuY+MENU_TOP+4*MENU_ROW+3,MENU_W-20,1,0,LINE);
        u32 c=k==3?0xc32943:INK;
        if(k==1 && selected>=0 && list[selected].type==FS_DIR)c=0xa6b1c1;
        label(menuX+18,iy+7,items[k],c,0);
    }
}
static void draw_openwith(void){
    if(owFor<0 || owFor>=count)return;
    int w=380,rows=1+assocCount,h=188+rows*40;
    int x=(AW-w)/2,y=(AH-h)/2;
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
// Windows-style delete progress dialog: percentage, block bar, current name,
// remaining items and time.
static void draw_dl(void){
    int w=470,h=262;
    int x=(AW-w)/2,y=(AH-h)/2;
    box(x-2,y-2,w+4,h+4,18,0xd6dfee);
    box(x,y,w,h,16,WHITE);
    int perc=dlN?dlDone*100/dlN:100;
    if(perc>100)perc=100;
    char pct[24];char *q=putnum(pct,perc);q=putstr(q,"%");*q=0;
    lib_icon(x+20,y+18,IL_TRASH,24,INK);
    label(x+52,y+22,"删除",INK,1);
    int pw=text_w(pct,16,8);
    label(x+w-24-pw,y+20,pct,INK,1);
    char op[160];int on=0;
    on=copytext(op,on,"正在将 ");{char nb[12];char *n=putnum(nb,dlN);*n=0;on=copytext(op,on,nb);}
    on=copytext(op,on,dlMove?" 个项目移动到回收站":" 个项目永久删除");
    op[on]=0;
    label(x+22,y+62,op,INK,0);
    // Block progress bar: 38 cells, filled green like the Windows copy dialog.
    int bx=x+22,by=y+98,bw=w-44,bh=44,cells=38;
    box(bx,by,bw,bh,2,WHITE);
    box(bx,by,bw,1,0,0xc9d0da);box(bx,by+bh-1,bw,1,0,0xc9d0da);
    box(bx,by,1,bh,0,0xc9d0da);box(bx+bw-1,by,1,bh,0,0xc9d0da);
    for(int k=1;k<cells;k++)box(bx+k*bw/cells,by,1,bh-1,0,0xdde3ea);
    int filled=cells*perc/100;
    for(int k=0;k<filled;k++){
        int cx0=bx+k*bw/cells+1,cx1=bx+(k+1)*bw/cells-1;
        box(cx0,by+1,cx1-cx0,bh-2,0,0x7bcf5c);
    }
    char nb[120];int nn=0;
    nn=copytext(nb,nn,"名称: ");
    for(int k=0;dlLabel[k] && nn<110;k++)nb[nn++]=dlLabel[k];
    nb[nn]=0;
    label(x+22,y+152,nb,DIM,0);
    char rb[120];int rn=0;
    rn=copytext(rb,rn,"剩余项目: ");
    {char t[12];char *p2=putnum(t,dlN-dlDone);*p2=0;rn=copytext(rb,rn,t);}
    rn=copytext(rb,rn," 个    剩余时间: ");
    if(dlDone==0)rn=copytext(rb,rn,"正在计算...");
    else{int secs=(dlN-dlDone)*2/dlDone;if(secs<1)secs=1;char t[12];char *p2=putnum(t,secs);*p2=0;rn=copytext(rb,rn,"约 ");rn=copytext(rb,rn,t);rn=copytext(rb,rn," 秒");}
    rb[rn]=0;
    label(x+22,y+178,rb,DIM,0);
    box(x+1,y+h-46,w-2,1,0,LINE);
    label(x+22,y+h-32,dlMove?"可从回收站还原":"回收站中的项目被永久删除，无法还原",DIM,0);
}
static void paint(void){
    box(0,0,AW,AH,0,WHITE);
    if(editing){editor();return;}
    toolbar();
    if(atHome){home();if(dlgActive)dialog_bar();return;}
    int lw=AW-216,colType=AW-367,colSize=AW-224,colLock=AW-128,colAct=AW-88,colArrow=AW-54,rows=ROWS;
    box(199,137,lw,1,0,LINE);
    label(211,108,"名称",DIM,0);label(colType,108,"类型",DIM,0);label(colSize,108,"大小",DIM,0);

    for(int k=0;k<rows && k+scroll<count;k++){
        int i=k+scroll,y=LIST_Y+k*ROW_H;
        FsEntry *e=&list[i];
        if(i==selected){box(199,y,lw,39,3,ACTIVE);box(199,y+10,3,19,1,BLUE);}
        int id=e->type==FS_DIR?3:app_icon(e->name);
        if(!file_art(k,e,211,y+7,24))icon(211,y+7,id,24);
        label(245,y+8,e->name,INK,0);
        if(e->flags&IF_PROTECTED)lib_icon(colLock,y+10,IL_LOCK,20,0x9a6700);
        const char *type=e->type==FS_DIR?"文件夹":(ends(e->name,".html")||ends(e->name,".htm"))?"HTML 文档":"文本文档";
        if(vol==0 && !compare(path,"/System/Drivers"))type="设备驱动";
        else if(ends(e->name,".deb"))type="Debian 软件包";
        else if(ends(e->name,".elf"))type="Linux ELF";
        else if(ends(e->name,".stx"))type="应用程序";
        label(colType,y+8,type,DIM,0);
        if(e->type!=FS_DIR){
            if(e->size<1024)number_text(colSize,y+8,e->size," B",DIM);
            else number_text(colSize,y+8,(e->size+1023)/1024," KiB",DIM);
        }
        int launchable=e->type!=FS_DIR && (ends(e->name,".stx") || ends(e->name,".elf") || ends(e->name,".exe"));
        if(i==selected)label(colAct,y+8,ends(e->name,".deb")?"安装":launchable?"启动":e->type==FS_DIR?"打开":"打开方式",BLUE,0);
        else lib_icon(colArrow,y+9,IL_ANGLE_RIGHT,20,DIM);
    }
    if(!count){icon((199+AW-17)/2-24,214,3,48);label((199+AW-17)/2-text_w(filter[0]?"没有匹配项":"文件夹为空",16,8)/2,280,filter[0]?"没有匹配项":"文件夹为空",DIM,1);}
    int fy=AH-46;
    box(196,fy,AW-220,1,0,LINE);
    if(error)label(207,fy+9,errors[error],0xbb274b,0);
    else{
        unsigned used=vols[vol].mounted?(vols[vol].dataSectors-vols[vol].freeSectors)/2:0;
        unsigned total=vols[vol].mounted?vols[vol].dataSectors/2:0;
        char buf[72];char *q=putnum(buf,count);
        q=putstr(q," 个项目   ·   已用 ");q=sizetext(q,used);q=putstr(q," / ");q=sizetext(q,total);*q=0;
        label(207,fy+9,buf,DIM,0);
const char *foot=vol?volume_title(vol):myRole>=ROLE_SYSTEM?"系统盘 · 特殊权限可写":myRole>=ROLE_ADMIN?"系统盘 · 管理员可写":"系统盘 · 只读";
        label(AW-18-text_w(foot,16,8),fy+9,foot,DIM,0);
    }
    // Scrollbar: the list scrolls with the wheel instead of paging.
    if(count>rows){
        int trackY=LIST_Y,trackH=rows*ROW_H;
        box(AW-28,trackY,6,trackH,3,0xedf0f5);
        int thumbH=trackH*rows/count;if(thumbH<28)thumbH=28;
        if(thumbH>trackH)thumbH=trackH;
        int thumbY=trackY+(trackH-thumbH)*scroll/(count-rows);
        box(AW-28,thumbY,6,thumbH,3,0xaeb9c9);
    }
    if(menu)draw_menu();
    if(owFor>=0)draw_openwith();
    if(dlOpen)draw_dl();
if(dlgActive)dialog_bar();
    if(propOpen)draw_props();
}
// 浏览会话底部条：文件名 + 打开/取消（按钮文字按字墨迹居中）。
static void dialog_bar(void){
    int by=AH-58;
    box(0,by,AW,1,0,LINE);
    label(20,by+18,"文件名:",INK,0);
    box(92,by+10,AW-92-236,32,5,WHITE);
    if(selected>=0 && selected<count)label(104,by+17,list[selected].name,INK,0);
    else label(104,by+17,dlgMode==FILEDLG_PKG?"请选择一个 .pkg 文件":"请选择一个文件",DIM,0);
    box(AW-228,by+10,96,32,6,0xeef2fa);
    mid(AW-228,by+10,96,32,"取消",INK,0);
    int can=selected>=0 && selected<count && list[selected].type!=FS_DIR;
    box(AW-124,by+10,96,32,6,can?BLUE:0xb8c4d4);
    mid(AW-124,by+10,96,32,"打开",WHITE,0);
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
    int ox=(AW-w)/2,oy=(AH-h)/2;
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
// Apply the whole-path text typed into the toolbar path box.
static void commit_path(void){
    pathEdit=0;
    const char *p=pathText;
    int v=vol;
    while(*p==' ')p++;
    if(data_slot(p)){v=data_slot(p);p+=v==1?5:6;}
    else if(*p=='/')v=0;
    else if((*p=='C'||*p=='c') && p[1]==':'){v=0;p+=2;}
    else if((*p=='D'||*p=='d') && p[1]==':'){v=1;p+=2;}
    char norm[65];int n=0;
    while(*p && n<63){
        char c=*p++;
        if(c=='\\')c='/';
        if(c=='/' && n && norm[n-1]=='/')continue;
        norm[n++]=c;
    }
    norm[n]=0;
    if(n && norm[0]!='/'){
        for(int i=n;i>=0;i--)norm[i+1]=norm[i];
        norm[0]='/';n++;
    }
    if(!n){norm[0]='/';norm[1]=0;n=1;}
    while(n>1 && norm[n-1]=='/')norm[--n]=0;
    if(!vols[v].mounted){error=8;return;}
    int inode;
    if(resolve(v,norm,&inode)<0){dialog("文件管理器","找不到该路径。请检查文件夹名称。",MSG_ERROR);return;}
    navigate(v,inode,1);
}
static void click(int x,int y){
    error=searching=0;
    if(dlOpen)return;
    if(propOpen){prop_hit(x,y);return;}
    if(pathEdit){
        if(hit(x,y,176,8,AW-238-188,36))return;
        commit_path();return;
    }
    if(owFor>=0){if(openwith_hit(x,y))return;}
    if(menu){
        if(menuX>AW-MENU_W-2)menuX=AW-MENU_W-2;
        if(menuY>AH-MENU_H-2)menuY=AH-MENU_H-2;
        if(menuX<2)menuX=2;if(menuY<2)menuY=2;
        if(hit(x,y,menuX,menuY,MENU_W,MENU_H)){
            for(int k=0;k<5;k++){
                if(hit(x,y,menuX,menuY+menu_item_y(k),MENU_W,MENU_ROW)){
                    menu=0;
                    if(selected<0 || selected>=count)return;
                    if(k==0)open_item(selected);
                    else if(k==1){if(list[selected].type!=FS_DIR)open_with(selected,1);}
                    else if(k==2){
                        if(!entry_can_modify(&list[selected])){error=11;return;}
                        copyb(editName,list[selected].name,28);editName[27]=0;
                        copyb(origName,list[selected].name,28);origName[27]=0;
                        editInode=(int)list[selected].inode;newKind=0;renameOnly=1;
                        editing=1;field=0;error=confirm=0;
                    }
                    else if(k==3){if(!entry_can_delete(&list[selected])){error=11;return;}remove_item();}
                    else if(k==4)open_prop(selected);
                    return;
                }
            }
        }
        menu=0;return;
    }
    if(editing){
        if(hit(x,y,24,18,90,36))editing=0;
        if(hit(x,y,AW-138,18,112,36))save();
        if(hit(x,y,28,88,AW-56,46))field=0;
        if(newKind!=2 && hit(x,y,28,158,AW-56,AH-222))field=1;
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
        else if(hit(x,y,130,7,38,38)){if(!atHome){reload();selected=-1;scroll=0;error=0;}}
        else if(x>=AW-238 && x<AW-16 && !atHome){searching=1;selected=-1;confirm=0;filter[0]=0;}
        else if(x>=176 && x<AW-250){
            // Breadcrumb: a segment jumps to that folder; blank area edits the path.
            for(int k=0;k<segN;k++){
                if(x>=segX[k]-6 && x<=segEnd[k]+6){
                    int inode;
                    if(resolve(vol,segPath[k],&inode)>=0)navigate(vol,inode,1);else error=10;
                    return;
                }
            }
            int n=0;
            if(atHome){pathText[n++]='/';}
            else{
                if(vol){n=vol==1?5:6;copyb(pathText,volume_prefix(vol),n);}
                for(int i=0;path[i] && n<63;i++)pathText[n++]=path[i];
                if(!n)pathText[n++]='/';
            }
            pathText[n]=0;
            pathEdit=1;selected=-1;confirm=0;
        }
        return;
    }
    if(x<178 && y>=98){
        if(hit(x,y,8,111,163,39)){atHome=1;selected=-1;scroll=0;error=confirm=0;return;}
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
        if(hit(x,y,8,377,163,39)){
            int inode;
            if(resolve(vol,binName,&inode)>=0)navigate(vol,inode,1);
            else if(vol!=0 && resolve(0,binName,&inode)>=0)navigate(0,inode,1);
            else error=10;
            return;
        }
        return;
    }
    if(y<98){
        if(x>=AW-112){sort=(sort+1)%3;scroll=0;order();return;}
        if(atHome || !vols[vol].mounted)return;
        if(x>=12 && x<105)start_new(1);
        else if(x>=105 && x<222)start_new(2);
        else if(x>=222 && x<292 && selected>=0){
            if(!entry_can_modify(&list[selected])){error=11;return;}
            copyb(editName,list[selected].name,28);editName[27]=0;
            copyb(origName,list[selected].name,28);origName[27]=0;
            editInode=(int)list[selected].inode;newKind=0;renameOnly=1;
            editing=1;field=0;error=confirm=searching=0;
        }
        else if(x>=292 && x<481 && selected>=0){
            if(!entry_can_delete(&list[selected])){error=11;return;}
            remove_item();return;
        }
        confirm=0;return;
    }
    confirm=0;
    if(atHome){
        if(disks.count>4 && hit(x,y,AW-132,119,114,32)){
            diskPage+=4;if(diskPage>=(int)disks.count)diskPage=0;return;
        }
        int dw=(AW-238)/2;
        for(int j=0;j<4 && diskPage+j<(int)disks.count;j++){
            if(!hit(x,y,201+(dw+8)*(j%2),154+74*(j/2),dw,69))continue;
            DiskEntry *d=&disks.entries[diskPage+j];
            if(d->mounted)navigate(d->slot,0,1);
            else dialog(d->model,d->slot>=128?"BIOS 已识别磁盘，当前缺少可读写的控制器驱动。":"未找到可挂载的 StatFS 分区。磁盘内容未修改。",MSG_INFO);
            return;
        }
        int slot=(AW-222)/3;
        if(hit(x,y,202,329,slot-8,68)){int inode;if(resolve(0,"/System/Apps",&inode)>=0)navigate(0,inode,1);}
        if(hit(x,y,202+slot,329,slot-8,68)){int inode;if(resolve(0,"/System/Drivers",&inode)>=0)navigate(0,inode,1);}
        if(hit(x,y,202+2*slot,329,slot-8,68))navigate(1,0,1);
        return;
    }
    if(y>=AH-44){selected=-1;return;}
    if(y<141){sort=x>=AW-243?2:sort==1?0:1;scroll=0;order();return;}
    int n=(y-LIST_Y)/ROW_H+scroll;
    if(n<count){
        int i=n,open=(i==selected || x>=AW-108);selected=i;
        confirm=0;
        if(open)open_item(i);
    }else selected=-1;
}
static void right_click(int x,int y){
    if(editing || owFor>=0 || atHome || propOpen || dlOpen)return;
    if(x<178 || y<140 || y>=AH-44)return;
    int n=(y-LIST_Y)/ROW_H+scroll;
    if(n<count){selected=n;menuX=x;menuY=y+3;menu=1;}
}
static void key(unsigned e){
    if(dlOpen)return;
    if(dlgActive){
        // 浏览会话：回车/点击“打开”回传路径，Esc/“取消”回传空路径。
        if(e&WHEEL){
            if(e&WHEEL_UP)scroll--;else scroll++;
            if(scroll>count-ROWS)scroll=count-ROWS;
            if(scroll<0)scroll=0;
            return;
        }
        if(e&CLICK){
            int x=e&4095,y=(e>>12)&4095;
            int by=AH-58;
            if(hit(x,y,AW-228,by+10,96,32)){file_dialog_reply(0);return;}
            if(hit(x,y,AW-124,by+10,96,32)){
                char p[64];
                if(dialog_pick(p,sizeof p)==0)file_dialog_reply(p);
                return;
            }
            click(x,y);
            return;
        }
        if(e==27){file_dialog_reply(0);return;}
        if(e==10||e==13){
            char p[64];
            if(dialog_pick(p,sizeof p)==0)file_dialog_reply(p);
            return;
        }
        return;
    }
    if(propOpen){
        if(e==27){propOpen=0;return;}
        if(e&CLICK){if(!(e&RIGHT))prop_hit(e&4095,(e>>12)&4095);}
        return;
    }
    if(pathEdit){
        int n=length(pathText);
        if(e==8 && n)pathText[--n]=0;
        else if(e==10 || e==13)commit_path();
        else if(e==27)pathEdit=0;
        else if(n<63 && e>=32 && e<127){pathText[n]=e;pathText[n+1]=0;}
        return;
    }
    if(e&WHEEL){
        if(!atHome && !editing && !searching){
            if(e&WHEEL_UP)scroll--;else scroll++;
            if(scroll>count-ROWS)scroll=count-ROWS;
            if(scroll<0)scroll=0;
        }
        return;
    }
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
        else if(newKind==2 || renameOnly)save();
        else if(field==0)field=1;
        else save();
    }else if(n<max && e>=32 && e<127 && (field || (e!='/' && e!=92 && e!=':'))){
        s[n]=e;s[n+1]=0;
    }
    if(editing && field)editSize=length(editText);
    if(searching){scroll=0;take_entries();}
}
// 浏览服务：每次主循环先问内核有没有待处理的会话，有就切换到浏览状态。
// 用户点“打开/取消”时把结果通过邮箱回给调用方，然后恢复为普通文件管理器。
static void file_dialog_reply(const char *path){
    FileDlg r;
    unsigned k;for(k=0;k<sizeof r;k++)((u8*)&r)[k]=0;
    int n=0;
    if(path)for(;path[n] && n<63;n++)r.path[n]=path[n];
    r.path[n]=0;
    call(FILEDLGREPLY,(u32)&r);
    dlgActive=0;dlgMode=0;
}
// 对话框激活时构造当前选中的绝对路径。
static int dialog_pick(char *out,int max){
    if(selected<0 || selected>=count || list[selected].type==FS_DIR)return -1;
    int n=0;
    if(vol)for(int j=0;volume_prefix(vol)[j];j++)out[n++]=volume_prefix(vol)[j];
    for(int i=0;path[i] && n<max-30;i++)out[n++]=path[i];
    if(!n || out[n-1]!='/')out[n++]='/';
    for(int i=0;list[selected].name[i] && n<max-1;i++)out[n++]=list[selected].name[i];
    out[n]=0;
    return 0;
}
static CursorZone fcz[CURSOR_ZONE_MAX];
static void fcz_add(int *n,int x,int y,int w,int h,unsigned role){
    if(*n>=CURSOR_ZONE_MAX || w<=0 || h<=0)return;
    CursorZone *z=&fcz[(*n)++];
    z->x=x;z->y=y;z->w=w;z->h=h;z->role=role;
}
// Publish the cursor map for the exact control under the pointer, for every
// Files mode (browser, editor overlay, menus, dialogs, properties).
static void files_cursor_sync(void){
    int n=0;
    if(dlOpen){cursor_map(0,0,(unsigned)(CF_BUSY+1));return;}
    if(propOpen){
        int px=(AW-PROP_W)/2,py=(AH-PROP_H)/2;
        fcz_add(&n,px+PROP_W-54,py+6,48,48,CF_LINK);
        fcz_add(&n,px+20,py+72,100,40,CF_LINK);
        fcz_add(&n,px+122,py+72,128,40,CF_LINK);
        fcz_add(&n,px+PROP_W-24-96,py+366,96,36,CF_LINK);
        if(propTab==1){
            fcz_add(&n,px+24,py+366,120,36,propSig.count?CF_LINK:CF_UNAVAIL);
            fcz_add(&n,px+152,py+366,96,36,CF_LINK);
            int sx=px+24,sy=py+194;
            for(unsigned k=0;k<propSig.count && k<SIG_MAX;k++)
                fcz_add(&n,sx,sy+(int)k*40,PROP_W-48,38,CF_LINK);
        }else{
            fcz_add(&n,px+24,py+366,172,36,prop_can_take()?CF_LINK:CF_UNAVAIL);
            int can=prop_can_chmod();
            int cbx[3]={px+150,px+222,px+294};
            for(int col=0;col<3;col++){
                fcz_add(&n,cbx[col]-2,py+274,70,28,can?CF_LINK:CF_UNAVAIL);
                fcz_add(&n,cbx[col]-2,py+302,70,28,can?CF_LINK:CF_UNAVAIL);
            }
        }
        cursor_map(fcz,(unsigned)n,0);
        return;
    }
    if(owFor>=0 && owFor<count){
        int w=380,rows=1+assocCount,h=188+rows*40;
        int x=(AW-w)/2,y=(AH-h)/2;
        for(int k=0;k<rows;k++)fcz_add(&n,x+20,y+86+k*40,w-40,34,CF_LINK);
        int cy=y+86+rows*40+8;
        fcz_add(&n,x+22,cy-3,w-44,26,CF_LINK);
        int bw=116,bh=40,by=y+h-60;
        int bx2=x+w-24-bw,bx1=bx2-bw-12;
        fcz_add(&n,bx1,by,bw,bh,CF_LINK);
        fcz_add(&n,bx2,by,bw,bh,CF_LINK);
        cursor_map(fcz,(unsigned)n,0);
        return;
    }
    if(menu){
        int mx=menuX,my=menuY;
        if(mx>AW-MENU_W-2)mx=AW-MENU_W-2;
        if(my>AH-MENU_H-2)my=AH-MENU_H-2;
        if(mx<2)mx=2;if(my<2)my=2;
        int valid=selected>=0 && selected<count;
        for(int k=0;k<5;k++){
            unsigned role=CF_LINK;
            if(!valid)role=CF_UNAVAIL;
            else if(k==1 && list[selected].type==FS_DIR)role=CF_UNAVAIL;
            else if(k==2 && !entry_can_modify(&list[selected]))role=CF_UNAVAIL;
            else if(k==3 && !entry_can_delete(&list[selected]))role=CF_UNAVAIL;
            fcz_add(&n,mx,my+menu_item_y(k),MENU_W,MENU_ROW,role);
        }
        cursor_map(fcz,(unsigned)n,0);
        return;
    }
    if(editing){
        fcz_add(&n,24,18,90,36,CF_LINK);
        fcz_add(&n,AW-138,18,112,36,CF_LINK);
        fcz_add(&n,28,88,AW-56,46,CF_TEXT);
        if(newKind!=2 && !renameOnly)fcz_add(&n,28,158,AW-56,AH-222,CF_TEXT);
        fcz_add(&n,30,AH-50,AW-60,24,CF_HELP);
        cursor_map(fcz,(unsigned)n,0);
        return;
    }
    if(pathEdit){
        fcz_add(&n,176,8,AW-426,36,CF_TEXT);
        cursor_map(fcz,(unsigned)n,0);
        return;
    }
    // Toolbar row (y < 52).
    fcz_add(&n,10,7,38,38,index?CF_LINK:CF_UNAVAIL);
    fcz_add(&n,50,7,38,38,index<top?CF_LINK:CF_UNAVAIL);
    fcz_add(&n,90,7,38,38,!atHome?CF_LINK:CF_UNAVAIL);
    fcz_add(&n,130,7,38,38,CF_LINK);
    fcz_add(&n,176,8,AW-426,36,CF_TEXT);
    for(int k=0;k<segN;k++)
        fcz_add(&n,segX[k]-6,8,segEnd[k]-segX[k]+12,36,CF_LINK);
    fcz_add(&n,AW-238,8,222,36,CF_TEXT);
    // Action bar (52 <= y < 98).
    int mounted=!atHome && vols[vol].mounted;
    fcz_add(&n,12,56,93,34,mounted?CF_LINK:CF_UNAVAIL);
    fcz_add(&n,105,56,117,34,mounted?CF_LINK:CF_UNAVAIL);
    fcz_add(&n,222,56,70,34,(mounted && selected>=0 && entry_can_modify(&list[selected]))?CF_LINK:CF_UNAVAIL);
    fcz_add(&n,292,56,189,34,(mounted && selected>=0 && entry_can_delete(&list[selected]))?CF_LINK:CF_UNAVAIL);
    fcz_add(&n,AW-112,54,100,40,CF_LINK);
    // Left navigation.
    const int sideY[]={111,158,201,291,334,377};
    for(int k=0;k<6;k++)fcz_add(&n,8,sideY[k],163,39,CF_LINK);
    if(atHome){
        if(disks.count>4)fcz_add(&n,AW-132,119,114,32,CF_LINK);
        int dw=(AW-238)/2;
        for(int j=0;j<4 && diskPage+j<(int)disks.count;j++)
            fcz_add(&n,201+(dw+8)*(j%2),154+74*(j/2),dw,69,CF_LINK);
        int slot=(AW-222)/3;
        fcz_add(&n,202,329,slot-8,68,CF_LINK);
        fcz_add(&n,202+slot,329,slot-8,68,CF_LINK);
        fcz_add(&n,202+2*slot,329,slot-8,68,CF_LINK);
    }else{
        for(int k=0;k<ROWS && k+scroll<count;k++)
            fcz_add(&n,199,LIST_Y+k*ROW_H,AW-216,ROW_H,CF_LINK);
        if(!count)fcz_add(&n,(199+AW-17)/2-150,264,300,42,CF_HELP);
    }
    if(dlgActive){
        int by=AH-58;
        fcz_add(&n,92,by+10,AW-92-236,32,CF_TEXT);
        fcz_add(&n,AW-228,by+10,96,32,CF_LINK);
        int can=selected>=0 && selected<count && list[selected].type!=FS_DIR;
        fcz_add(&n,AW-124,by+10,96,32,can?CF_LINK:CF_UNAVAIL);
    }
    cursor_map(fcz,(unsigned)n,0);
}
// 独立浏览窗口的入口：本进程被内核当作文件浏览服务拉起时走这条路，
// 它自己向合成器申请一个窗口，用完就退出；不接管普通文件管理器的主窗口。
// 返回 1 表示本次进程就是浏览服务（已处理完毕，应退出）。
static int file_dialog_main(void){
    FileDlg r;
    unsigned k;for(k=0;k<sizeof r;k++)((u8*)&r)[k]=0;
    if(call(FILEDLGREQ,(u32)&r)!=1)return 0;
    dlgActive=1;dlgMode=(int)r.mode;
    static u32 dlgSurf[DLGW*DLGH];
    if(create_window(dlgMode==FILEDLG_PKG?"选择 .pkg 安装包":"浏览",DLGW,DLGH,3))return 1;
    target(dlgSurf,DLGW,DLGH);
    atHome=0;vol=r.vol<IDE_SLOTS?r.vol:0;cur=0;index=0;top=0;histVol[0]=-1;
    selected=-1;scroll=0;error=0;searching=0;filter[0]=0;menu=0;owFor=-1;editing=0;
    call(DISK_LIST,(u32)&disks);for(int i=0;i<IDE_SLOTS;i++)stat_vol(i);
    navigate(vol,0,1);
    for(;;){
        unsigned e;
        while((e=call(EVENT,0))){
            if(e&WHEEL){
                if(e&WHEEL_UP)scroll--;else scroll++;
                if(scroll>count-ROWS)scroll=count-ROWS;
                if(scroll<0)scroll=0;
                continue;
            }
            if(e&CLICK){
                int x=e&4095,y=(e>>12)&4095;
                int by=AH-58;
                if(hit(x,y,AW-228,by+10,96,32)){file_dialog_reply(0);return 1;}
                if(hit(x,y,AW-124,by+10,96,32)){
                    char p[64];
                    if(dialog_pick(p,sizeof p)==0){file_dialog_reply(p);return 1;}
                    continue;
                }
                click(x,y);
                continue;
            }
            if(e==27){file_dialog_reply(0);return 1;}
            if(e==10||e==13){
                char p[64];
                if(dialog_pick(p,sizeof p)==0){file_dialog_reply(p);return 1;}
            }
        }
        paint();call(COMMIT,(u32)dlgSurf);
        files_cursor_sync();
        call(WAIT,0);
    }
}
void app(void){
    target(surface,AW,AH);
    call(DISK_LIST,(u32)&disks);for(int i=0;i<IDE_SLOTS;i++)stat_vol(i);
    atHome=1;vol=0;cur=0;index=0;top=0;histVol[0]=-1;
    for(;;){
        if(client_sync(&AW,&AH)){target(surface,AW,AH);if(scroll>count-ROWS)scroll=count-ROWS;if(scroll<0)scroll=0;}
        unsigned e;while((e=call(EVENT,0))){if(e&RESIZED)continue;key(e);}
        if(dlOpen)dl_step();
        if(error && !dialog("文件管理器",errors[error],MSG_ERROR))error=0;
        paint();call(COMMIT,(u32)surface);
        files_cursor_sync();
        if(!dlOpen)call(WAIT,0);
    }
}
