// Independent software catalog. Package.stx continues to handle native packages.
#include "ui.h"
#include "store_catalog.h"
enum { W=792,H=460, ACCENT=0x0067c0, MUTED=0x576781 };
typedef struct {char name[28]; unsigned bytes,inode,vol; int installed;} Item;
static Item items[512];
static FsReq q;
static int count,tab,first,confirm=-1,sourceOK;
static const char *notice;
static int same(const char *a,const char *b){
    while(*a && *a==*b){a++;b++;}
    return *a==*b;
}
static ArtQuery art[4],debArt;
static void refresh(void){
    for(int i=0;i<4;i++)art[i].inode=~0u;
    count=0;confirm=-1;
    for(int mode=0;mode<2;mode++){
        q.vol=mode;q.count=0;
        int ok=call(STORE_ACTION,(u32)&q)==0;
        if(!mode)sourceOK=ok;
        if(!ok)continue;
        for(unsigned i=0;i<q.count && i<256;i++){
            FsEntry *e=q.entries+i;
            if(e->type!=FS_FILE)continue;
            int n=0;
            while(n<27 && e->name[n] && e->name[n]!='.')n++;
            if(!n || n>22 || !same(e->name+n,".elf"))continue;
            int k=0;while(k<count && !same(items[k].name,e->name))k++;
            if(k==count)count++;
            Item *v=&items[k];
            for(int j=0;j<28;j++)v->name[j]=e->name[j];
            v->vol=mode?1:2;v->inode=e->inode;v->bytes=e->size;v->installed=mode;
        }
    }
    if(tab){
        int j=0;for(int k=0;k<count;k++)if(items[k].installed)items[j++]=items[k];
        count=j;
    }
    while(first>=count && first)first-=4;
}
static void button(int x,int y,int w,const char *s,u32 bg,u32 fg){
    box(x,y,w,34,9,bg);label(x+(w-label_w(s,0))/2,y+6,s,fg,0);
}
static void entry(int k,int y){
    Item *v=items+k;
    box(194,y,574,72,13,WHITE);
    ArtQuery *meta=art+(k%4);
    if(meta->vol!=v->vol || meta->inode!=v->inode){
        meta->vol=v->vol;meta->inode=v->inode;meta->instance=0;
        if(call(APP_ART,(u32)meta))meta->art.magic=0;
    }
    if(!draw_art(213,y+18,36,&meta->art))lib_icon(219,y+24,IL_TERMINAL,24,MUTED);
    char title[28];int n=0;
    while(n<22 && v->name[n]!='.'){title[n]=v->name[n];n++;}title[n]=0;
    const char *name=meta->art.magic==ART_MAGIC && meta->art.title[0]?meta->art.title:title;
    label(269,y+10,label_w(name,1)>275?title:name,INK,1);
    label(269,y+37,meta->art.magic==ART_MAGIC && meta->art.version[0]?meta->art.version:"Linux  /  amd64",MUTED,0);
    number(445,y+37,(v->bytes+1023)/1024," KiB",MUTED,0);
    if(confirm==k){
        button(562,y+19,84,"取消",0xeff3f8,MUTED);
        button(656,y+19,96,"确认卸载",0xb93247,WHITE);
    }else{
        if(v->installed)button(562,y+19,84,"卸载",0xf4f6fa,MUTED);
        button(656,y+19,96,v->installed?"打开":"安装",v->installed?0xe8f0ff:ACCENT,v->installed?ACCENT:WHITE);
    }
}
// COM2 reply: little endian request id, size, crc32, status, then body.
typedef struct {char id[24],version[24],summary[48];} Result;
static Result results[40];
// One slot per directory key, plus the live search page.
static AppArt artCache[CATALOG_COUNT+40],packageArt;
static u32 artRetry[CATALOG_COUNT+40],artNext;
static int artSlot=-1,waiting=-2,waitingSave;
static const char *artTitle(const Listing *a){
    AppArt *art=&artCache[a-catalog];
    return art->title[0] && label_w(art->title,0)<=154?art->title:a->title;
}
static const char *summary_text(const AppArt *art,const char *fallback,int width){
    if(art->magic!=ART_MAGIC || !art->summary[0])return fallback;
    static char shortText[128];
    int i=0;
    while(art->summary[i] && i<123){
        int start=i;
        do{shortText[i]=art->summary[i];i++;}while(i<123 && (art->summary[i]&192)==128);
        shortText[i]=0;
        if(label_w(shortText,0)>width-16){
            shortText[start]=0;
            memcpy(shortText+start,"...",4);break;
        }
    }
    return shortText;
}
static const char *artDesc(const Listing *a,int width){
    return summary_text(artCache+(a-catalog),a->desc,width);
}
static struct {u32 id,size,crc,status;u8 data[524288];} reply;
static char query[23];
static int gallery=1,category,offset,detail=-1,visible[CATALOG_COUNT],matches;
static int contains(const char *s,const char *key){
    if(!*key)return 1;
    for(;*s;s++){
        int j=0;
        while(key[j] && s[j]){
            int c=(unsigned char)s[j];if(c>=65 && c<=90)c+=32;
            if(c!=(unsigned char)key[j])break;
            j++;
        }
        if(!key[j])return 1;
    }
    return 0;
}
static int prefix(const char *s,const char *key){
    while(*key && *key==*s){s++;key++;}
    return !*key;
}
static void browse(int group){
    artNext=0;gallery=1;category=group;detail=-1;offset=matches=0;notice=0;
    for(int j=0;j<CATALOG_COUNT;j++){
        const Listing *a=catalog+j;
        if(group==0){
            // “已适配”只列出当前兼容层确实提供安装入口的命令行程序。
            if(a->mode==TRY_INSTALL || a->mode==VERIFIED)visible[matches++]=j;
        }else if(group>0){
            if(group==a->group)visible[matches++]=j;
        }else if(prefix(a->id,query) || contains(a->title,query) || contains(artTitle(a),query) || contains(a->alias,query) ||
            contains(a->desc,query) || contains(groups[a->group],query))visible[matches++]=j;
    }
}
static int installed(const char *id){
    for(int j=0;j<count;j++){
        int n=0;while(id[n] && id[n]==items[j].name[n])n++;
        if(!id[n] && same(items[j].name+n,".elf") && items[j].installed)return 1;
    }
    return 0;
}
static int queued,typed,busy,selected,found,page,saveOnly;
static u32 received,last,id,upload,staged,checksum,chunk,discard;
static int streamed,trailerGot;
static u32 trailer,busyStart,speedTime,speedBytes,speedKB;
static FsReq disk;
static char debName[28],program[24];
static u32 debVol,debNode,debSize;
static int installing;
static void inspect(u32 vol,u32 node,const char *name,u32 size){
    debArt.vol=vol;debArt.inode=node;debArt.instance=0;
    if(call(APP_ART,(u32)&debArt))debArt.art.magic=0;
    tab=3;debVol=vol;debNode=node;debSize=size;notice=0;
    int n=0;
    while(n<27 && name[n]){debName[n]=name[n];n++;}
    debName[n]=0;
    int j=0;
    while(j<n-4 && j<22 && name[j]!='_'){program[j]=name[j];j++;}
    program[j]=0;
}
static void header(char mode,const char *s){
    id=(call(TIME,0)+id+1)&0x7fffffff;
    int n=0;q.data[n++]=mode;
    for(int j=7;j>=0;j--)q.data[n++]="0123456789abcdef"[(id>>(4*j))&15];
    while(*s)q.data[n++]=*s++;
    if(mode=='D' || mode=='G' || mode=='I' || mode=='A'){
        static Stats space;
        call(QUERY,(u32)&space);if(space.disk1Total){
            q.data[n++]='@';
            for(int j=7;j>=0;j--)q.data[n++]="0123456789abcdef"[(space.disk1Free>>(4*j))&15];
        }
    }
    q.data[n++]='\n';q.size=n;q.vol=STORE_SEND;
    received=upload=staged=chunk=discard=0;checksum=~0u;
    streamed=trailerGot=trailer=0;
}
static void from_disk(void){
    if(artSlot>=0){waiting=-3;return;}
    if(!debSize || debSize>8388608){notice="仅支持 8 MiB 以内的安装包";return;}
    for(int j=0;program[j];j++){
        char c=program[j];
        if(!((c>='a' && c<='z') || (c>='0' && c<='9') || c=='+' || c=='-')){
            notice="当前不支持这个包名";return;
        }
    }
    int cached=debArt.art.magic==ART_MAGIC;
    header(cached?'A':'I',program);
    for(int j=0;j<4;j++)q.data[q.size++]=debSize>>(8*j);
    if(cached){
        memcpy(q.data+q.size,&debArt.art,sizeof(AppArt));
        q.size+=sizeof(AppArt);
    }
    if((int)call(STORE_ACTION,(u32)&q)<0){notice="解包服务不可用";return;}
    installing=busy=1;saveOnly=0;selected=0;last=busyStart=call(TIME,0);
    speedTime=speedBytes=speedKB=0;
    notice="正在解包并检查共享库…";
}
static void send_chunk(void){
    q.vol=STORE_READ;q.parent=debVol;q.inode=debNode;q.count=upload;
    int n=(int)call(STORE_ACTION,(u32)&q);
    if(n<=0 || q.size!=debSize){busy=0;notice="无法读取安装包";return;}
    q.vol=STORE_DATA;q.size=n;
    if((int)call(STORE_ACTION,(u32)&q)<0){busy=0;notice="解包服务连接失败";return;}
    upload+=n;last=call(TIME,0);
}
static void request(int k,int save){
    if(artSlot>=0){waiting=k;waitingSave=save;return;}
    if(busy)return;
    saveOnly=save;packageArt.magic=0;
    const char *s=k<0?query:results[k].id;
    installing=0;header(k<0?'S':save?'D':'G',s);
    if((int)call(STORE_ACTION,(u32)&q)<0){notice="暂时无法联网，可从本地软件安装";return;}
    if(k<0){
        artNext=0;found=page=0;
        for(int i=CATALOG_COUNT;i<CATALOG_COUNT+40;i++){artRetry[i]=0;artCache[i].magic=0;}
    }
    selected=k;received=0;busy=1;last=busyStart=call(TIME,0);
    speedTime=speedBytes=speedKB=0;
    notice=k<0?"正在查询 Debian 软件源…":save?"正在连接国内软件源…":"正在获取软件包与依赖…";
}
static void fetch_art(void){
    u32 now=call(TIME,0);
    if(artSlot<0){
        if(tab!=2 || now<artNext)return;
        for(int i=0;i<(gallery?6:4);i++){
            if(gallery?i+offset>=matches:i+page>=found)break;
            int k=gallery?(detail>=0?detail:visible[offset+i]):CATALOG_COUNT+page+i;
            if(artRetry[k]>now)continue;
            header('M',gallery?catalog[k].id:results[k-CATALOG_COUNT].id);
            if((int)call(STORE_ACTION,(u32)&q)<0){artNext=now+500;return;}
            artSlot=k;last=now;break;
        }
        if(artSlot<0){artNext=now+25;return;}
    }
    q.vol=STORE_RECEIVE;int n=(int)call(STORE_ACTION,(u32)&q);
    if(!n && now-last<400)return;
    int k=artSlot;
    if(n>0 && received+n<=16+sizeof(AppArt)){
        last=now;
        for(int j=0;j<n;j++)((u8*)&reply)[received++]=q.data[j];
        if(received<16 || (reply.size<=sizeof(AppArt) && received<16+reply.size))return;
        if(reply.id==id && reply.size==sizeof(AppArt) && received==16+reply.size && !reply.status){
            u32 crc=~0u;
            for(u32 j=0;j<reply.size;j++){
                crc^=reply.data[j];for(int b=0;b<8;b++)crc=(crc>>1)^((crc&1)?0xedb88320u:0);
            }
            if(~crc==reply.crc){
                memcpy(artCache+k,reply.data,sizeof(AppArt));
                artCache[k].title[63]=artCache[k].summary[127]=artCache[k].version[23]=0;
            }
        }
    }
    artRetry[k]=now+(n>0 && reply.status==8?300:6000);
    artSlot=-1;artNext=now+1;
    int pending=waiting;waiting=-2;
    if(pending==-3)from_disk();else if(pending>=-1)request(pending,waitingSave);
}
static int progress_pct(void){
    if(received<=16 || !reply.size)return 0;
    u32 done=received-16,size=reply.size;
    if(done>=size)return 100;
    u32 denom=size/100+1;
    int pct=(int)(done/denom);
    return pct>=100?99:pct;
}
static int bput(char *b,int n,const char *s){
    while(*s && n<100)b[n++]=*s++;
    return n;
}
static int bnum(char *b,int n,unsigned v){
    char t[12];int k=0;
    do{t[k++]=(char)('0'+v%10);v/=10;}while(v);
    while(k && n<100)b[n++]=t[--k];
    return n;
}
static int bsize(char *b,int n,u64 bytes){
    if(bytes>=1048576ULL){
        unsigned t=(unsigned)((bytes*10ULL+524288ULL)>>20);
        n=bnum(b,n,t/10);b[n++]='.';b[n++]=(char)('0'+t%10);
        return bput(b,n," MiB");
    }
    unsigned k=(unsigned)((bytes+1023ULL)>>10);
    if(!k)k=1;
    n=bnum(b,n,k);
    return bput(b,n," KiB");
}
static const char *busy_note(void){
    static char b[112];int n=0;
    u32 now=call(TIME,0);
    if(received<=16 || !reply.size){
        unsigned waited=(now>=busyStart?now-busyStart:0)/100;
        n=bput(b,n,installing?"正在国内镜像获取并解析依赖… ":"正在连接国内软件源… ");
        n=bnum(b,n,waited);n=bput(b,n,"s");
        b[n]=0;return b;
    }
    n=bput(b,n,"下载中 ");n=bnum(b,n,(unsigned)progress_pct());n=bput(b,n,"%  ·  ");
    u64 done=received>16?(u64)(received-16):0;
    if(done>reply.size)done=reply.size;
    n=bsize(b,n,done);n=bput(b,n," / ");n=bsize(b,n,reply.size);n=bput(b,n,"  ·  ");
    if(speedKB>=1024){
        unsigned t=speedKB*10/1024;
        n=bnum(b,n,t/10);b[n++]='.';b[n++]=(char)('0'+t%10);n=bput(b,n," MiB/s");
    }else{
        n=bnum(b,n,speedKB);n=bput(b,n," KiB/s");
    }
    b[n]=0;return b;
}
static void progress_sample(void){
    if(received<=16)return;
    u32 now=call(TIME,0),bytes=received-16;
    if(!speedTime){speedTime=now;speedBytes=bytes;return;}
    u32 dt=now-speedTime;
    if(dt>=20){
        u32 delta=bytes>=speedBytes?bytes-speedBytes:0;
        speedKB=(delta*100u)/(dt*1024u);
        speedTime=now;speedBytes=bytes;
    }
}
static void receive(void){
    q.vol=STORE_RECEIVE;
    int n=(int)call(STORE_ACTION,(u32)&q);
    if(n==0 && call(TIME,0)-last<30000)return;
    busy=0;notice="连接失败，请检查启动器或重试";
    if(n<=0){if(staged)call(FSDELETE,(u32)&disk);return;}
    last=call(TIME,0);
    for(int j=0;j<n;j++){
        if(received<16){
            ((u8 *)&reply)[received++]=q.data[j];
            if(received==16){
                streamed=0;trailerGot=0;trailer=0;
                if(reply.status&0x100){streamed=1;reply.status&=~0x100;}
                if(reply.status==10 && saveOnly && reply.size>sizeof(AppArt)){
                    reply.status=0;packageArt.magic=0;disk.flags=2;
                }else disk.flags=0;
                if(reply.id!=id || reply.size>((saveOnly || selected>=0) && !reply.status?536870912u:sizeof reply.data))return;
                if((saveOnly || selected>=0) && !reply.status){
                    disk.flags=saveOnly?disk.flags:1;
                    disk.vol=STORE_STAGE;disk.size=reply.size-(disk.flags==2?sizeof(AppArt):0);
                    int node=(int)call(STORE_ACTION,(u32)&disk);
                    if(node<=0)discard=1;
                    else staged=disk.inode=node;
                }
            }
            continue;
        }
        if(received<16+reply.size){
            u8 v=q.data[j];checksum^=v;
            for(int b=0;b<8;b++)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0);
            if(saveOnly && disk.flags==2 && received-16<sizeof(AppArt)){
                ((u8*)&packageArt)[received++-16]=v;continue;
            }
            if(!reply.status && (saveOnly || selected>=0)){
                if(!discard){
                    disk.data[chunk++]=v;
                    if(chunk==sizeof disk.data || received+1==16+reply.size){
                        disk.count=received+1-16-chunk-(disk.flags==2?sizeof(AppArt):0);disk.size=chunk;
                        if(call(FSWRITE,(u32)&disk))discard=1;
                        chunk=0;
                    }
                }
            }else reply.data[received-16]=v;
            received++;
            continue;
        }
        if(streamed && trailerGot<4){
            ((u8*)&trailer)[trailerGot++]=q.data[j];
        }
    }
    progress_sample();
    if(received<16 || received<16+reply.size || (streamed && trailerGot<4)){busy=1;return;}
    if(~checksum!=(streamed?trailer:reply.crc) || discard){
        if(staged)call(FSDELETE,(u32)&disk);
        notice=discard?"个人盘空间不足或无法写入":"传输校验失败，请重试";return;
    }
    if(reply.status==5){
        static char missing[70];
        int k=0;
        for(const char *s="缺少依赖  ";*s;)missing[k++]=*s++;
        for(unsigned j=0;j<reply.size && j<36;j++)missing[k++]=reply.data[j];
        missing[k]=0;notice=missing;return;
    }
    if(reply.status){
        notice=reply.status==6?"当前软件源暂无此包":reply.status==7?"厂商下载不可用，请稍后重试":
               reply.status==9?"此程序未适配：当前兼容层仅支持命令行应用":
               reply.status==2?"此软件包不包含可兼容的 x86-64 主程序":
               reply.status==4?"空间不足或软件包超出限制":
               reply.status==3?"软件源校验失败，已停止安装":"无法连接国内镜像，请检查网络和代理";
        return;
    }
    if(saveOnly){
        int j=0;const char *s=results[selected].id;
        while(*s)disk.name[j++]=*s++;
        for(int k=0;k<5;k++)disk.name[j+k]=".deb"[k];
        if(disk.flags==2)reply.size-=sizeof(AppArt);
        disk.flags=0;
        if(packageArt.magic!=ART_MAGIC && detail>=0 && artCache[detail].magic==ART_MAGIC)
            memcpy(&packageArt,&artCache[detail],sizeof(AppArt));
        if(packageArt.magic!=ART_MAGIC)packageArt.magic=0;
        memcpy(disk.data,&packageArt,sizeof(AppArt));
        disk.vol=STORE_PUBLISH;
        if((int)call(STORE_ACTION,(u32)&disk)<0){
            call(FSDELETE,(u32)&disk);notice="文件已存在或个人盘不可写";return;
        }
        if(detail>=0 && catalog[detail].mode==VENDOR){notice="已保存到 /home/Downloads";return;}
        inspect(1,staged,disk.name,reply.size);
        notice="已保存到 /home/Downloads";return;
    }
    if(selected<0){
        if(reply.size>sizeof results || reply.size%sizeof(Result))return;
        for(u32 j=0;j<reply.size;j++)((u8 *)results)[j]=reply.data[j];
        found=reply.size/sizeof(Result);
        for(int j=0;j<found;j++){
            results[j].id[22]=results[j].version[23]=results[j].summary[47]=0;
        }
        notice=found?"安装时自动从国内镜像补齐共享库":"没有匹配的软件包";
    }else{
        int j=0;const char *s=installing?program:results[selected].id;
        while(*s)disk.name[j++]=*s++;
        for(int i=0;i<5;i++)disk.name[j+i]=".elf"[i];
        disk.vol=STORE_PUBLISH;
        int rc=(int)call(STORE_ACTION,(u32)&disk);
        if(rc)call(FSDELETE,(u32)&disk);
        if(!rc && installing){tab=1;first=0;}
        notice=rc?"安装失败，请检查个人盘或已安装列表":"安装成功，前往已安装打开";
        refresh();
    }
}
static void search_store(int full){
    if(!typed){browse(0);return;}
    browse(-1);
    for(int j=0;j<typed;j++)if((unsigned char)query[j]>=128)return;
    if(full || !matches){gallery=0;request(-1,0);}
}
static void tile_icon(const Listing *a,int x,int y){
    if(!draw_art(x,y,42,artCache+(a-catalog)))lib_icon(x+3,y+3,IL_GRID,36,0x8193a5);
}
static const char *vendor(const Listing *a){
    if(a->mode!=VENDOR)return "Debian Bookworm";
    if(same(a->id,"vscode"))return "Microsoft";
    if(same(a->id,"google-chrome"))return "Google";
    return "腾讯";
}
static const char *support(const Listing *a){
    return a->mode==VERIFIED?"已验证":a->mode==VENDOR?"仅下载":a->mode==PACKAGE_ONLY?"未适配":"可安装";
}
static void gallery_page(void){
    if(detail>=0){
        const Listing *a=catalog+detail;
        lib_icon(195,24,IL_ARROW_LEFT,20,ACCENT);label(224,22,"返回",ACCENT,0);
        tile_icon(a,200,78);label(260,72,artTitle(a),INK,2);
        label(261,106,artDesc(a,480),MUTED,0);
        if(label_w(artCache[detail].version,0)<204)label(550,169,artCache[detail].version,MUTED,0);
        box(196,150,568,1,0,LINE);
        const char *keys[]={"来源","包名","兼容性"};
        const char *values[]={vendor(a),a->id,support(a)};
        for(int j=0;j<3;j++){label(200,169+j*34,keys[j],MUTED,0);label(303,169+j*34,values[j],INK,0);}
        int canInstall=a->mode==VERIFIED || a->mode==TRY_INSTALL;
        label(200,282,a->mode==VENDOR?"官方桌面应用尚未适配，仅提供 .deb 下载，不可安装运行。":
              a->mode==PACKAGE_ONLY?"此应用未适配：当前兼容层仅支持命令行程序，仅保留 .deb 下载。":
              "安装时自动从国内 Debian 镜像补齐所需共享库。",MUTED,0);
        button(200,335,145,busy && saveOnly?"下载中":"下载 .deb",0xe9f2fc,ACCENT);
        if(canInstall)button(357,335,142,installed(a->id)?"查看已安装":busy?"安装中":a->mode==VERIFIED?"安装":"安装",ACCENT,WHITE);
        if(busy){
            box(200,380,548,6,3,0xd8e3ef);
            if(received>16 && reply.size){
                int pw=progress_pct()*548/100;
                if(pw>548)pw=548;if(pw>0)box(200,380,pw,6,3,ACCENT);
            }
            label(200,393,busy_note(),MUTED,0);
            label(200,414,notice?notice:"",MUTED,0);
        }else label(200,411,notice?notice:"下载目录   /home/Downloads",MUTED,0);
        return;
    }
    label(193,18,category<0?"搜索结果":"发现应用",INK,2);
    box(354,15,412,36,8,0xdce3eb);box(355,16,410,34,7,WHITE);
    lib_icon(366,23,IL_SEARCH,20,MUTED);
    label(396,22,typed?query:"搜索名称、包名或拼音",typed?INK:MUTED,0);
    if(typed)lib_icon(676,23,IL_CROSS,20,MUTED);
    label(716,22,"搜索",ACCENT,0);
    for(int j=0;j<9;j++){
        int x=194+64*j;
        label(x+6,63,groups[j],category==j?ACCENT:MUTED,0);
        if(category==j)box(x+6,88,28,3,1,ACCENT);
    }
    box(194,92,572,1,0,LINE);
    for(int i=0;i<6 && i+offset<matches;i++){
        const Listing *a=catalog+visible[i+offset];
        int x=194+i%3*194,y=105+i/3*151;
        box(x,y+1,184,140,11,0xe3e8ef);
        box(x,y,184,139,11,0xf6f8fb);
        tile_icon(a,x+14,y+13);
        label(x+111,y+20,support(a),a->mode==VERIFIED?0x087960:a->mode==TRY_INSTALL?0x2563a6:0xa0601c,0);
        label(x+14,y+64,artTitle(a),INK,label_w(artTitle(a),1)>155?0:1);
        label(x+14,y+95,artDesc(a,133),MUTED,0);
        lib_icon(x+152,y+96,IL_ANGLE_RIGHT,20,MUTED);
    }
    if(!matches)label(202,160,"目录中没有匹配的应用",MUTED,1);
    number(196,418,matches," 款应用",MUTED,0);
    if(category<0)label(303,418,"搜索 Debian 全库",ACCENT,0);
    if(offset)button(598,412,80,"上一页",0xf1f5fa,ACCENT);
    if(offset+6<matches)button(688,412,80,"下一页",0xf1f5fa,ACCENT);
}
static void gallery_click(int x,int y){
    if(detail>=0){
        if(hit(x,y,187,12,110,44)){detail=-1;return;}
        int save=hit(x,y,200,335,145,34);
        const Listing *a=catalog+detail;
        if(!save){
            if(a->mode!=TRY_INSTALL && a->mode!=VERIFIED)return;
            if(!hit(x,y,357,335,142,34))return;
        }
        if(!save && installed(a->id)){tab=1;first=0;refresh();return;}
        if(!save && a->mode==VERIFIED && sourceOK){
            q.vol=STORE_ADD;memcpy(q.name,"hello.elf",10);
            if(!call(STORE_ACTION,(u32)&q)){tab=1;first=0;refresh();notice="安装成功";return;}
        }
        int j=0;do{results[0].id[j]=a->id[j];}while(a->id[j++]);
        request(0,save);return;
    }
    if(hit(x,y,666,14,38,39)){typed=0;query[0]=0;browse(0);return;}
    if(hit(x,y,705,14,61,39)){search_store(0);return;}
    if(category<0 && hit(x,y,297,412,162,36)){search_store(1);return;}
    if(y>=57 && y<94 && x>=194 && x<770){
        typed=0;query[0]=0;browse((x-194)/64);return;
    }
    if(offset && hit(x,y,598,412,80,34)){offset-=6;return;}
    if(offset+6<matches && hit(x,y,688,412,80,34)){offset+=6;return;}
    for(int i=0;i<6 && i+offset<matches;i++)
        if(hit(x,y,194+i%3*194,105+i/3*151,184,140)){detail=visible[offset+i];return;}
}
static void online(void){
    if(gallery){gallery_page();return;}
    label(195,9,typed?"搜索结果":"发现应用",INK,2);
    box(614,12,151,25,12,0xdff3ec);
    label(629,13,"自动管理依赖",0x126a5a,0);
    box(193,44,463,37,11,0xd9e3ee);
    box(194,45,461,35,10,WHITE);
    box(208,55,13,13,6,MUTED);box(210,57,9,9,4,WHITE);
    line(219,66,224,71,MUTED);line(220,66,225,71,MUTED);
    label(236,51,typed?query:"搜索应用或软件包",typed?INK:MUTED,0);
    button(665,45,103,busy?"请稍候":"搜索",ACCENT,WHITE);
    for(int i=0;i<4 && i+page<found;i++){
        Result *r=results+page+i;int y=90+79*i;
        box(194,y+1,574,72,14,0xe0e7ef);
        box(194,y,574,72,14,WHITE);
        AppArt *art=artCache+CATALOG_COUNT+page+i;
        if(!draw_art(209,y+15,42,art))lib_icon(212,y+18,IL_GRID,36,0x8193a5);
        if(same(r->id,"linuxqq")){
            label(266,y+10,art->magic==ART_MAGIC && art->title[0] && label_w(art->title,1)<90?art->title:"腾讯 QQ",INK,1);
            label(358,y+12,"Linux  ·  腾讯官网",MUTED,0);
            label(266,y+38,"仅下载，暂不支持运行",0xa0601c,0);
            button(622,y+19,130,busy && selected==page+i?"下载中":"下载 .deb",ACCENT,WHITE);
            if(busy && selected==page+i){
                box(622,y+57,130,3,1,0xd8e3ef);
                if(received>16 && reply.size){
                    int pw=progress_pct()*130/100;if(pw>130)pw=130;
                    if(pw>0)box(622,y+57,pw,3,1,ACCENT);
                }
            }
            continue;
        }
        const char *title=art->magic==ART_MAGIC && art->title[0] && label_w(art->title,1)<260?art->title:r->id;
        label(266,y+10,title,INK,1);
        int vx=276+label_w(title,1);
        if(vx+label_w(r->version,0)<540)label(vx,y+13,r->version,MUTED,0);
        char desc[48];int m=0;desc[0]=0;
        while(r->summary[m] && m<46){
            desc[m]=r->summary[m];desc[++m]=0;
            if(label_w(desc,0)>257){desc[m-1]=0;break;}
        }
        label(266,y+38,summary_text(art,desc,257),MUTED,0);
        int exists=0;
        for(int j=0;j<count;j++){
            int n=0;while(r->id[n] && r->id[n]==items[j].name[n])n++;
            if(!r->id[n] && items[j].name[n]=='.' && items[j].installed)exists=1;
        }
        button(547,y+19,107,busy && saveOnly && selected==page+i?"下载中":"下载 .deb",0xf1f5fc,ACCENT);
        button(661,y+19,91,exists?"已安装":busy && !saveOnly && selected==page+i?"下载中":"安装",
               exists?0xeaf0ff:ACCENT,exists?ACCENT:WHITE);
        if(busy && selected==page+i){
            int bx=saveOnly?547:661,bw=saveOnly?107:91;
            box(bx,y+57,bw,3,1,0xd8e3ef);
            if(received>16 && reply.size){
                int pw=progress_pct()*bw/100;if(pw>bw)pw=bw;
                if(pw>0)box(bx,y+57,pw,3,1,ACCENT);
            }
        }
    }
    label(195,418,busy?busy_note():notice?notice:"Linux amd64   /   国内 Debian 镜像",MUTED,0);
    if(page)button(598,412,80,"上一页",WHITE,ACCENT);
    if(page+4<found)button(688,412,80,"下一页",WHITE,ACCENT);
}
static void package_page(void){
    label(195,19,"安装软件包",INK,2);
    box(194,82,574,226,16,WHITE);
    if(!draw_art(219,103,48,&debArt.art))lib_icon(225,109,IL_GRID,36,MUTED);
    label(284,104,debName,INK,1);
    number(284,132,(debSize+1023)/1024," KiB    ·    Debian amd64",MUTED,0);
    box(218,174,525,1,0,0xe6ebf4);
    label(219,192,"安装位置",MUTED,0);label(340,192,"/home/StoreApps",INK,0);
    label(219,226,"自动下载缺少的共享库，与程序一起安装。",INK,0);
    label(219,256,"仅安装可信软件。不会运行包内脚本。",MUTED,0);
    button(514,330,104,"返回",WHITE,MUTED);
    button(630,330,138,busy?"正在安装":"确认安装",ACCENT,WHITE);
    label(195,416,notice?notice:"",MUTED,0);
}
static void paint(void){
    box(0,0,W,H,0,0xecf2f9);
    box(171,0,W-171,H,14,0xdde4ec);box(172,1,W-172,H,13,WHITE);
    box(W-16,1,16,H,0,WHITE);box(172,H-16,W-172,16,0,WHITE);
    icon(17,21,22,36);label(60,27,"软件商店",INK,1);
    int symbols[]={IL_HOME,IL_CHECKMARK,IL_FOLDER};
    const char *tabs[]={"发现","已安装","本地软件"};
    for(int row=0;row<3;row++){
        int i=2-row,y=87+row*49;
        if(i==tab){box(10,y,151,40,7,0xdfe8f2);box(10,y+10,3,20,1,ACCENT);}
        lib_icon(25,y+10,symbols[row],20,i==tab?ACCENT:MUTED);
        label(57,y+9,tabs[row],INK,0);
    }
    box(20,247,129,1,0,0xdce3eb);
    label(25,269,"软件来源",MUTED,0);
    const char *sources[]={"Debian","腾讯","Microsoft","Google"};
    for(int i=0;i<4;i++){
        box(27,312+i*32,6,6,3,0x8ca3be);
        label(45,304+i*32,sources[i],MUTED,0);
    }
    if(tab==3){package_page();return;}
    if(tab==2){online();return;}
    label(195,19,tab?"已安装的应用":"探索应用",INK,2);
    label(196,51,tab?"/home/StoreApps":"安装到个人盘",MUTED,0);
    button(686,26,82,"刷新",WHITE,ACCENT);
    if(!count)label(214,168,tab?"还没有安装应用":sourceOK?"软件源为空":"暂无本地软件，请使用在线软件",MUTED,1);
    for(int i=0;i<4 && first+i<count;i++)entry(first+i,90+79*i);
    label(195,418,notice?notice:"仅安装来自可信来源的程序",MUTED,0);
    if(first)button(598,412,80,"上一页",WHITE,ACCENT);
    if(first+4<count)button(688,412,80,"下一页",WHITE,ACCENT);
}
static void click(int x,int y){
    if(tab==3 && !busy && hit(x,y,630,330,138,34)){from_disk();return;}
    if(tab==3 && !busy && hit(x,y,514,330,104,34)){tab=2;refresh();browse(0);return;}
    if(busy){
        if(gallery)return;
        if(tab==2 && selected<0 && hit(x,y,665,45,103,34))queued=1;
        for(int i=0;i<3;i++)if(hit(x,y,12,87+i*49,146,42)){tab=2-i;first=0;refresh();}
        return;
    }
    notice=0;
    for(int i=0;i<3;i++)if(hit(x,y,12,87+i*49,146,42)){tab=2-i;first=0;refresh();if(tab==2){typed=0;query[0]=0;browse(0);}return;}
    if(tab==3)return;
    if(tab==2){
        if(gallery){gallery_click(x,y);return;}
        if(hit(x,y,665,45,103,34))search_store(1);
        else if(page && hit(x,y,598,412,80,34))page-=4;
        else if(page+4<found && hit(x,y,688,412,80,34))page+=4;
        else for(int i=0;i<4 && page+i<found;i++){
            if(same(results[page+i].id,"linuxqq")){
                if(hit(x,y,622,109+79*i,130,34)){
                    static Stats stats;
                    call(QUERY,(u32)&stats);
                    if(stats.disk1Free<524288){notice="QQ 下载需要个人盘预留 512 MiB";return;}
                    request(page+i,1);
                }
                return;
            }
            if(hit(x,y,547,109+79*i,107,34)){request(page+i,1);return;}
            if(!hit(x,y,661,109+79*i,91,34))continue;
            const char *s=results[page+i].id;
            for(int j=0;j<count;j++){
                int n=0;while(s[n] && s[n]==items[j].name[n])n++;
                if(!s[n] && items[j].name[n]=='.'){tab=1;refresh();return;}
            }
            request(page+i,0);return;
        }
        return;
    }
    if(hit(x,y,686,26,82,34)){refresh();return;}
    if(first && hit(x,y,598,412,80,34)){first-=4;confirm=-1;return;}
    if(first+4<count && hit(x,y,688,412,80,34)){first+=4;confirm=-1;return;}
    for(int i=0;i<4 && first+i<count;i++){
        int k=first+i,by=109+79*i;Item *v=items+k;
        if(v->installed && hit(x,y,562,by,84,34)){confirm=confirm==k?-1:k;return;}
        if(!hit(x,y,656,by,96,34))continue;
        int op=confirm==k?STORE_REMOVE:v->installed?STORE_RUN:STORE_ADD;
        q.vol=op;for(int j=0;j<28;j++)q.name[j]=v->name[j];
        int rc=(int)call(STORE_ACTION,(u32)&q);
        if(rc<0)notice=rc==-2?"格式不支持或超过 512 KiB":rc==-3?"请关闭应用后再卸载":rc==-4?"无法写入个人盘":rc==-5?"启动失败，请检查运行库":"操作失败，请检查磁盘并刷新";
        else notice=op==STORE_ADD?"安装完成":op==STORE_REMOVE?"已卸载":same(v->name,"hello.elf")?"请在终端查看输出":"已启动";
        refresh();return;
    }
    confirm=-1;
}
void app(void){
    target((u32*)PKGSURF,W,H);create_window("软件商店",W,H,22);
    q.vol=STORE_OPEN;
    if((int)call(STORE_ACTION,(u32)&q)==0)inspect(q.parent,q.inode,q.name,q.size);
    else {tab=2;refresh();browse(0);}
    u32 frame=0;
    for(;;){
        unsigned e;int dirty=!frame;
        while((e=call(EVENT,0))){
            dirty=1;if(waiting!=-2)continue;
            if((e&WHEEL) && tab==2 && gallery && detail<0 && !busy){
                if(e&WHEEL_UP){if(offset)offset-=6;}else if(offset+6<matches)offset+=6;
            }else if(e&CLICK)click(e&4095,(e>>12)&4095);
            else if(tab==2 && (!busy || selected<0) && !(e&WHEEL)){
                int c=e&65535;if(c>=65 && c<=90)c+=32;
                if(c==10 || c==13){if(busy)queued=1;else search_store(0);}
                else if((c==8 || c==127) && typed){
                    do{typed--;}while(typed && (query[typed]&192)==128);
                    query[typed]=0;if(!typed)browse(0);
                }else if(c>=0x4e00 && c<=0x9fff && typed<=19){
                    query[typed++]=224|(c>>12);query[typed++]=128|((c>>6)&63);
                    query[typed++]=128|(c&63);query[typed]=0;
                }
                else if(typed<22 && ((c>='a' && c<='z') || (c>='0' && c<='9') || c=='-' || c=='+' || c=='.')){
                    query[typed++]=c;query[typed]=0;
                }
            }
        }
        int wasBusy=busy;
        if(!busy){int before=artSlot;fetch_art();if(before>=0 && artSlot<0)dirty=1;}
        else if(installing && upload<debSize)send_chunk();
        else if(busy)receive();
        if(wasBusy && !busy)dirty=1;
        if(!busy && queued){queued=0;if(tab==2 && !reply.status && found)request(-1,0);}
        if(dirty || (busy && call(TIME,0)-frame>=10) || (!busy && received && artSlot<0)){paint();call(COMMIT,PKGSURF);frame=call(TIME,0);if(!busy && artSlot<0)received=0;}
        if(artSlot>=0){
            if(!received || last!=call(TIME,0))call(WAIT,1);
        }else if(!busy || (!received && !(installing && upload<debSize)))
            call(WAIT,busy?2:tab==2?(artNext<=call(TIME,0)+1?1:25):0);
        else if(last!=call(TIME,0))call(WAIT,1);
    }
}
