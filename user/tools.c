#include "ui.h"
#include "cursorcfg.h"
static Stats st;
static u32 surface[WIN_MAX_PIXELS];
static int AW=CW,AH=CH;
static int view;
static Clock rtc;
static unsigned lastRtc,rtcOk;
static long acc,val;
static char op;
static int fresh=1,err;
static const char *btn[]={"C","<","÷","×","7","8","9","-","4","5","6","+","1","2","3","=","+/-",".","0","="};
static int months[]={0,31,28,31,30,31,30,31,31,30,31,30,31};
static const char *wdnames[]={"日","一","二","三","四","五","六"};

static int twidth(const char *s,int size){
    const int sizes[]={14,16,22,30};
    int count=*(const int*)font,w=sizes[size]+4,h=w+4;
    const u8 *start=font+4+count*2;
    for(int i=0;i<size;i++)start+=count*(1+(sizes[i]+4)*(sizes[i]+8)/2);
    int x=0;
    while(*s){
        const u8 *p=(const u8*)s;int k=*p++;
        if(k>=224){k=((k&15)<<12)|((p[0]&63)<<6)|(p[1]&63);p+=2;}
        else if(k>=192)k=((k&31)<<6)|(*p++&63);
        s=(const char*)p;
        if(k>=128 && cjk_find((unsigned)k)>=0){x+=cjk_adv(size);continue;}
        int lo=0,hi=count,idx=0;
        const u16 *keys=(const u16*)(font+4);
        while(lo<hi){
            int mid=(lo+hi)/2;
            if(keys[mid]==k){idx=mid;break;}
            if(keys[mid]<k)lo=mid+1;else hi=mid;
        }
        x+=start[idx*(1+w*h/2)];
    }
    return x;
}
static void center(int cx,int y,const char *s,u32 c,int size){label(cx-twidth(s,size)/2,y,s,c,size);}
static int seq(const char *a,const char *b){while(*a && *a==*b){a++;b++;}return *a-*b;}
static int sapp(char *d,int n,const char *s){while(*s)d[n++]=*s++;d[n]=0;return n;}
static void fmt(long v,char *o){
    char t[14];int n=0;unsigned long u=v<0?(unsigned long)(-v):(unsigned long)v;
    if(v<0)*o++='-';
    do{t[n++]='0'+u%10;u/=10;}while(u);
    while(n)*o++=t[--n];
    *o=0;
}
static long apply(long a,long b,char o){
    if(o=='+')return a+b;
    if(o=='-')return a-b;
    if(o=='*')return a*b;
    if(o=='/'){if(!b){err=1;return 0;}return a/b;}
    return b;
}
static void calc_clear(void){acc=val=0;op=0;fresh=1;err=0;}
static void calc_num(int d){
    if(err)calc_clear();
    if(fresh){val=d;fresh=0;}
    else if(val<100000000)val=val*10+d;
}
static void calc_op(char o){
    if(err)return;
    if(op && !fresh)val=apply(acc,val,op);
    acc=val;op=o;fresh=1;
}
static void calc_eq(void){
    if(err)return;
    if(op){val=apply(acc,val,op);op=0;}
    fresh=1;acc=val;
}
static void calc_press(const char *b){
    if(b[0]>='0' && b[0]<='9' && !b[1]){calc_num(b[0]-'0');return;}
    if(b[0]=='C' && !b[1]){calc_clear();return;}
    if(b[0]=='<' && !b[1]){if(!err && !fresh)val/=10;return;}
    if(b[0]=='+' && b[1]=='/' && !b[2]){if(!err){val=-val;}return;}
    if(b[0]=='+' && b[1]==0){calc_op('+');return;}
    if(b[0]=='-' && b[1]==0){calc_op('-');return;}
    if(b[0]=='='){calc_eq();return;}
    if(!seq(b,"×")){calc_op('*');return;}
    if(!seq(b,"÷")){calc_op('/');return;}
    if(b[0]=='.' && b[1]==0)return;
}
static void calc_key(unsigned k){
    char b[2]={0,0};
    if(k>='0' && k<='9'){b[0]=k;calc_press(b);}
    else if(k=='+'){calc_op('+');}
    else if(k=='-'){calc_op('-');}
    else if(k=='*'){calc_op('*');}
    else if(k=='/'){calc_op('/');}
    else if(k==10 || k=='='){calc_eq();}
    else if(k==8){if(!err && !fresh)val/=10;}
    else if(k==27 || k=='c' || k=='C'){calc_clear();}
}
static void calc_page(void){
    int bw=(AW-116)/4,step=bw+12;
    box(40,74,AW-80,82,14,0xf4f7fd);
    if(op && !err){
        char e[20];int n=0;fmt(acc,e);while(e[n])n++;e[n++]=' ';e[n++]=op;e[n]=0;
        label(58,83,e,DIM,0);
    }
    char buf[16];
    if(err){buf[0]='E';buf[1]=0;}
    else fmt(val,buf);
    int tw=twidth(buf,3);
    label(AW-60-tw,98,buf,INK,3);
    for(int j=0;j<5;j++)for(int i=0;i<4;i++){
        int k=j*4+i;
        int x=40+i*step,y=162+j*52,w=bw,h=46;
        const char *lab=btn[k];
        u32 fill=0xf1f5fc,txt=INK;
        if(!seq(lab,"=")){fill=BLUE;txt=WHITE;}
        else if(!seq(lab,"C")){fill=0xffedef;txt=0xc32943;}
        else if(!seq(lab,"+")||!seq(lab,"-")||!seq(lab,"×")||!seq(lab,"÷")||!seq(lab,"<")){fill=0xe8f0ff;txt=BLUE;}
        box(x,y,w,h,11,fill);
        center(x+w/2,y+10,lab,txt,2);
    }
    label(40,AH-34,"支持键盘输入数字、加减乘除、回车与退格。",DIM,0);
}
static int is_leap(unsigned y){return (y%4==0 && y%100!=0)||y%400==0;}
static int weekday_of(unsigned y,unsigned m,unsigned d){
    static const int t[]={0,3,2,5,0,3,5,1,4,6,2,4};
    if(m<3)y--;
    return (y+y/4-y/100+y/400+t[m]+d)%7;
}
static void clock_page(void){
    char clock[]="00:00:00",date[40];
    unsigned y=rtcOk?rtc.year:2026,m=rtcOk?rtc.month:1,d=rtcOk?rtc.day:1;
    if(rtcOk){
        clock[0]='0'+rtc.hour/10;clock[1]='0'+rtc.hour%10;
        clock[3]='0'+rtc.minute/10;clock[4]='0'+rtc.minute%10;
        clock[6]='0'+rtc.second/10;clock[7]='0'+rtc.second%10;
    }else{
        unsigned t=st.uptime/100;
        clock[0]='0'+t/36000%10;clock[1]='0'+t/3600%10;clock[3]='0'+t/600%10;clock[4]='0'+t/60%10;clock[6]='0'+t%60/10;clock[7]='0'+t%10;
    }
    int n=0;
    static const char *ds[]={"","年","月","日"};
    char nb[6];
    unsigned nums[3]={y,m,d};
    for(int i=0;i<3;i++){
        int k=5,v=nums[i];nb[k]=0;do{nb[--k]='0'+v%10;v/=10;}while(v);
        n=sapp(date,n,nb+k);
        n=sapp(date,n,ds[i+1]);
        if(i<2)n=sapp(date,n," ");
    }
    box(34,78,300,300,16,0xf4f7fd);
    label(54,96,"当前时间",DIM,0);
    center(184,130,clock,INK,3);
    center(184,178,date,INK,1);
    char line[32];
    n=sapp(line,0,"星期");
    n=sapp(line,n,wdnames[weekday_of(y,m,d)]);
    center(184,212,line,BLUE,1);
    label(54,252,"运行时间",DIM,0);
    char up[]="00:00:00";unsigned t=st.uptime/100;
    up[0]='0'+t/36000%10;up[1]='0'+t/3600%10;up[3]='0'+t/600%10;up[4]='0'+t/60%10;up[6]='0'+t%60/10;up[7]='0'+t%10;
    label(160,252,up,INK,1);
    label(54,290,rtcOk?"时钟源：VM 实时时钟":"时钟源：系统运行时间",DIM,0);
    label(54,330,"日期与星期来自 CMOS 实时时钟。",DIM,0);

    box(AW-328,78,AW-386,300,16,0xf4f7fd);
    char head[40];n=0;
    {char b[10];int k=9;b[k]=0;unsigned v=y;do{b[--k]='0'+v%10;v/=10;}while(v);n=sapp(head,n,b+k);}
    n=sapp(head,n," 年 ");
    {char b[4];int k=3;b[k]=0;unsigned v=m;do{b[--k]='0'+v%10;v/=10;}while(v);n=sapp(head,n,b+k);}
    n=sapp(head,n," 月");
    int calx=AW-308,calw=AW-386,cstep=(calw-24)/7;
    label(calx,94,head,INK,1);
    for(int i=0;i<7;i++)label(calx+8+i*cstep+(cstep-16)/2,128,wdnames[i],DIM,0);
    unsigned dim=months[m];if(m==2 && is_leap(y))dim=29;
    int first=weekday_of(y,m,1);
    int today=(rtcOk && d==rtc.day && m==rtc.month && y==rtc.year)?(int)d:-1;
    for(int day=1;day<=(int)dim;day++){
        int cell=first+day-1;
        int col=cell%7,row=cell/7;
        int x=calx+col*cstep,yy=158+row*36,cwid=cstep-4;
        if(day==today)box(x,yy,cwid,30,9,BLUE);
        char nb2[4];int k=3;nb2[k]=0;int v=day;do{nb2[--k]='0'+v%10;v/=10;}while(v);
        label(x+(cwid-16)/2,yy+7,nb2+k,day==today?WHITE:INK,0);
    }
}
// ---- Host file transfer (HTTP client -> /Transfer on the system volume) ----
#define TR_HOST "10.0.2.2"
#define TR_PORT 8765
#define TR_CHUNK 65536
#define TR_MAXFILES 24
#define TR_ROWS 7
typedef struct { unsigned id,size; char name[64]; } TrFile;
static TrFile trFiles[TR_MAXFILES];
static int trCount,trBusy,trKind,trHasFile,trErr,trSel=-1;
static unsigned trOff,trTotal,trInode,trCurId;
static char trStore[28],trMsg[96];
static char trHosts[6][48];static int trHostN,trHostIdx,trTried;
static u8 trBuf[TR_CHUNK];
static void tr_add_host(const char *s){
    if(trHostN>=6)return;
    int n=0;
    while(s[n] && n<46){
        char c=s[n];
        if(c=='\r'||c=='\n'||c==' '||c=='\t')break;
        trHosts[trHostN][n]=c;n++;
    }
    if(!n)return;
    trHosts[trHostN][n]=0;
    trHostN++;
}
static void tr_init_hosts(void){
    if(trHostN)return;
    char cfgbuf[512];u32 clen=0;
    if(cc_read_all("/TransferHost.txt",cfgbuf,sizeof(cfgbuf)-1,&clen)>=0){
        int i=0;
        while(i<(int)clen && trHostN<5){
            int e=i;while(e<(int)clen && cfgbuf[e]!='\n' && cfgbuf[e]!='\r')e++;
            char line[48];int n=0;
            for(int k=i;k<e && n<46;k++)line[n++]=cfgbuf[k];
            line[n]=0;
            if(n==0)line[0]=0;
            // Accept dotted-quad addresses only.
            int dots=0,ok=1,seg=0,dig=0;
            for(int k=0;k<n;k++){
                char c=line[k];
                if(c>='0'&&c<='9'){seg=seg*10+(c-'0');dig++;if(seg>255)ok=0;}
                else if(c=='.'&&dig){dots++;seg=0;dig=0;}
                else{ok=0;break;}
            }
            if(ok && dots==3 && dig)tr_add_host(line);
            i=e;while(i<(int)clen && (cfgbuf[i]=='\n'||cfgbuf[i]=='\r'))i++;
        }
    }
    tr_add_host("10.0.2.2");
    if(!trHostN)trHostN=1; // 10.0.2.2 is always added above
}
static void tr_msg(const char *s){
    int n=0;while(s[n] && n<95){trMsg[n]=s[n];n++;}trMsg[n]=0;
}
static void tr_utoa(unsigned v,char *out){
    char t[12];int n=0;
    do{t[n++]=(char)('0'+v%10);v/=10;}while(v);
    int i=0;while(n)out[i++]=t[--n];
    out[i]=0;
}
static void tr_sanitize(const char *in,char *out){
    int n=0;
    while(*in && n<27){
        unsigned char c=(unsigned char)*in++;
        if(c=='/' || c=='\\' || c==':' || c<' ')c='_';
        out[n++]=(char)c;
    }
    // Do not leave a dangling UTF-8 sequence after the 27-byte StatFS limit.
    if(n>0){
        int k=n-1,cont=0;
        while(k>=0 && (((unsigned char)out[k])&0xc0)==0x80 && cont<3){k--;cont++;}
        if(k>=0){
            unsigned char c=(unsigned char)out[k];
            int need=c>=0xf0?4:c>=0xe0?3:c>=0xc0?2:1;
            if(k+need>n)n=k;
        }
    }
    if(!n){out[0]='f';out[1]='i';out[2]='l';out[3]='e';n=4;}
    out[n]=0;
    if(!out[1] && out[0]=='.')out[0]='_';
}
static int tr_ensure_dir(u32 *out){
    u32 ino=0,sz=0;u8 typ=0;
    if(cc_lookup("/Transfer",&ino,&typ,&sz)>=0 && typ==FS_DIR){*out=ino;return 0;}
    cc_req.vol=0;cc_req.parent=0;cc_req.type=FS_DIR;cc_req.result=0;
    const char *s="Transfer";int k=0;while(s[k]){cc_req.name[k]=s[k];k++;}cc_req.name[k]=0;
    if(call(FSMKDIR,(u32)&cc_req) || cc_req.result<0)return -1;
    if(cc_lookup("/Transfer",&ino,&typ,&sz)<0 || typ!=FS_DIR)return -1;
    *out=ino;return 0;
}
static int tr_create_file(u32 dir,const char *name,u32 *out){
    char path[64]="/Transfer/";int k=0;
    while(path[k])k++;
    int j=0;while(name[j] && k<62)path[k++]=name[j++];
    path[k]=0;
    u32 ino=0,sz=0;u8 typ=0;
    if(cc_lookup(path,&ino,&typ,&sz)>=0){
        if(typ!=FS_FILE)return -1;
        cc_req.vol=0;cc_req.inode=ino;cc_req.result=0;
        if(call(FSDELETE,(u32)&cc_req) || cc_req.result<0)return -1;
    }
    cc_req.vol=0;cc_req.parent=dir;cc_req.type=FS_FILE;cc_req.result=0;
    j=0;while(name[j]){cc_req.name[j]=name[j];j++;}cc_req.name[j]=0;
    if(call(FSMKDIR,(u32)&cc_req) || cc_req.result<0)return -1;
    if(cc_lookup(path,&ino,&typ,&sz)<0 || typ!=FS_FILE)return -1;
    *out=ino;return 0;
}
static int tr_write(u32 inode,u32 off,const u8 *data,unsigned n){
    while(n){
        u32 part=n>4096?4096:n;
        cc_req.vol=0;cc_req.inode=inode;cc_req.offset=off;cc_req.size=part;cc_req.result=0;
        for(u32 i=0;i<part;i++)cc_req.data[i]=data[i];
        if(call(FSWRITE,(u32)&cc_req) || cc_req.result<0)return -1;
        off+=part;data+=part;n-=part;
    }
    return 0;
}
static void tr_request(int kind,unsigned id,unsigned off){
    static NetReq nr;
    memset(&nr,0,sizeof nr);
    nr.op=NET_OP_HTTP;
    if(trHostIdx<0 || trHostIdx>=trHostN)trHostIdx=0;
    const char *h=trHosts[trHostIdx];int k=0;while(h[k]){nr.text[k]=h[k];k++;}nr.text[k]=0;
    nr.port=TR_PORT;
    char path[160];int n=0;
    if(kind==1)n=sapp(path,n,"/list");
    else{
        char num[16];
        n=sapp(path,n,"/get?id=");tr_utoa(id,num);n=sapp(path,n,num);
        n=sapp(path,n,"&off=");tr_utoa(off,num);n=sapp(path,n,num);
        n=sapp(path,n,"&len=65536");
    }
    for(int i=0;i<n && i<159;i++)nr.path[i]=path[i];nr.path[n<159?n:159]=0;
    if(call(NETREQ,(u32)&nr)==0){trBusy=1;trKind=kind;}
    else{trBusy=0;trErr=1;tr_msg("网络服务暂时不可用，请稍后重试");}
}
static void tr_parse_list(const u8 *d,unsigned len){
    trCount=0;unsigned p=0;
    while(p<len && trCount<TR_MAXFILES){
        unsigned ls=p;while(p<len && d[p]!='\n')p++;
        unsigned le=p;if(p<len)p++;
        while(le>ls && d[le-1]=='\r')le--;
        unsigned q=ls,id=0,sz=0;
        int ok=0;
        while(q<le && d[q]>='0' && d[q]<='9'){id=id*10+(unsigned)(d[q]-'0');q++;ok=1;}
        if(!ok || q>=le || d[q]!='|')continue;q++;
        ok=0;
        while(q<le && d[q]>='0' && d[q]<='9'){sz=sz*10+(unsigned)(d[q]-'0');q++;ok=1;}
        if(!ok || q>=le || d[q]!='|')continue;q++;
        TrFile*f=&trFiles[trCount];
        f->id=id;f->size=sz;
        int n=0;while(q<le && n<63)f->name[n++]=(char)d[q++];
        f->name[n]=0;
        trCount++;
    }
}
static void tr_chunk(unsigned len){
    if(!trHasFile)return;
    if(!len){trErr=1;tr_msg("下载中断：宿主机没有返回数据");trHasFile=0;return;}
    if(tr_write(trInode,trOff,trBuf,len)<0){
        trErr=1;tr_msg("写入失败：空间不足或权限不足");trHasFile=0;return;
    }
    trOff+=len;
    if(trOff>=trTotal){
        char b[96];int n=0;
        n=sapp(b,n,"已保存 /Transfer/");n=sapp(b,n,trStore);
        n=sapp(b,n," (");char num[16];tr_utoa((trTotal+1023)/1024,num);n=sapp(b,n,num);n=sapp(b,n," KB)");
        b[n]=0;trErr=0;tr_msg(b);trHasFile=0;
        return;
    }
    tr_request(2,trCurId,trOff);
}
static void tr_poll(void){
    if(!trBusy)return;
    static NetReq rep;
    memset(&rep,0,sizeof rep);
    rep.buf=(u32)trBuf;rep.cap=sizeof trBuf;
    if(call(NETPOLL,(u32)&rep)!=1)return;
    trBusy=0;int kind=trKind;trKind=0;
    if(rep.result!=1 || rep.value!=200){
        trErr=1;
        if(kind==1 && rep.result==0 && trTried+1<trHostN){
            // Direct NAT host loopback (10.0.2.2) is unavailable on some
            // VMware builds; automatically try the host LAN address list.
            trTried++;trHostIdx=(trHostIdx+1)%trHostN;
            trErr=0;tr_msg("正在尝试另一条宿主机地址...");
            tr_request(1,0,0);
            return;
        }
        if(rep.result==2)tr_msg("网络错误，请检查连接后重试");
        else if(rep.result==1)tr_msg("宿主机返回错误，请确认传输服务已启动");
        else tr_msg("连接宿主机失败，请先在宿主机运行 start-transfer.ps1");
        trHasFile=0;
        return;
    }
    unsigned len=rep.len;if(len>sizeof trBuf)len=sizeof trBuf;
    if(kind==1){
        tr_parse_list(trBuf,len);
        trSel=-1;trErr=0;
        if(!trCount)tr_msg("宿主机共享文件夹为空，或列表读取失败");
        else{char b[64];int n=sapp(b,0,"已找到 ");char num[16];tr_utoa((unsigned)trCount,num);n=sapp(b,n,num);n=sapp(b,n," 个文件，点击文件名即可保存到 /Transfer");b[n]=0;tr_msg(b);}
    }else if(kind==2)tr_chunk(len);
}
static void tr_start(int idx){
    if(trBusy || idx<0 || idx>=trCount)return;
    TrFile*f=&trFiles[idx];
    tr_sanitize(f->name,trStore);
    u32 dir=0;
    if(tr_ensure_dir(&dir)<0 || tr_create_file(dir,trStore,&trInode)<0){
        trErr=1;tr_msg("无法创建 /Transfer 下的目标文件（权限或空间不足）");return;
    }
    trSel=idx;trOff=0;trTotal=f->size;trCurId=f->id;trErr=0;
    if(!trTotal){
        trHasFile=0;trErr=0;tr_msg("已保存空文件到 /Transfer");return;
    }
    trHasFile=1;
    char b[64];int n=sapp(b,0,"正在接收 /Transfer/");n=sapp(b,n,trStore);b[n]=0;tr_msg(b);
    tr_request(2,trCurId,0);
}
static void transfer_page(void){
    label(40,68,"从宿主机接收文件",INK,1);
    label(40,98,"宿主机运行 tools\\start-transfer.ps1 后点刷新；点击文件名保存到 /Transfer",DIM,0);
    box(40,128,112,34,10,BLUE);
    label(64,138,"刷新列表",WHITE,0);
    char hs[80];int hn=0;
    if(trHostIdx<0 || trHostIdx>=trHostN)trHostIdx=0;
    hn=sapp(hs,hn,trHosts[trHostIdx]);hn=sapp(hs,hn,":8765");hs[hn]=0;
    label(170,138,hs,DIM,0);
    if(!trCount && !trBusy)label(40,196,"暂无文件。请确认宿主机传输服务已启动，再点“刷新列表”。",DIM,0);
    for(int i=0;i<trCount && i<TR_ROWS;i++){
        int y=176+i*30;
        if(i==trSel)box(40,y,AW-80,28,8,0xe6efff);
        char nm[32];int n=0;
        while(trFiles[i].name[n] && n<31){nm[n]=trFiles[i].name[n];n++;}nm[n]=0;
        label(52,y+5,nm,i==trSel?BLUE:INK,0);
        char sz[24];int k=0;unsigned kb=(trFiles[i].size+1023)/1024;
        char num[16];tr_utoa(kb,num);k=sapp(sz,k,num);k=sapp(sz,k," KB");sz[k]=0;
        label(AW-24-twidth(sz,0),y+5,sz,DIM,0);
    }
    if(trCount>TR_ROWS)label(40,388,"列表较长，仅显示前 7 个文件；可在宿主机文件夹中分批放置。",DIM,0);
    if(trHasFile && trTotal){
        int pw=AW-80;
        box(40,396,pw,10,5,0xe5e6e8);
        unsigned unit=trTotal/(unsigned)pw;if(unit<1)unit=1;
        unsigned w=trOff/unit;
        if(trOff>=trTotal)w=(unsigned)pw;
        if(w>(unsigned)pw)w=(unsigned)pw;
        if(w<3)w=3;
        box(40,396,(int)w,10,5,BLUE);
    }
    label(40,AH-40,trMsg,trErr?0xc32943:INK,0);
}
static void tr_click(int x,int y){
    if(y>=128 && y<162 && x>=40 && x<152){
        if(trBusy)return;
        trErr=0;trTried=0;tr_msg("正在连接宿主机文件传输服务...");trCount=0;trSel=-1;
        tr_request(1,0,0);return;
    }
    int row=(y-176)/30;
    if(y>=176 && y<176+TR_ROWS*30 && x>=40 && x<AW-40 && row>=0 && row<TR_ROWS && row<trCount)
        tr_start(row);
}
static CursorZone tcz[CURSOR_ZONE_MAX];
static int tczn;
static void tcz_add(int x,int y,int w,int h,unsigned role){
    if(tczn>=CURSOR_ZONE_MAX)return;
    CursorZone *z=&tcz[tczn++];
    z->x=x;z->y=y;z->w=w;z->h=h;z->role=role;
}
static void tools_cursor_sync(void){
    tczn=0;
    for(int i=0;i<3;i++)tcz_add(18+i*96,0,96,54,CF_LINK);
    if(!view){
        int bw=(AW-116)/4,step=bw+12;
        for(int row=0;row<5;row++)for(int col=0;col<4;col++)
            tcz_add(40+col*step,162+row*52,bw,46,CF_LINK);
    }else if(view==2){
        tcz_add(40,128,112,34,trBusy?CF_UNAVAIL:CF_LINK);
        tcz_add(40,94,AW-80,24,CF_HELP);
        tcz_add(170,136,220,24,CF_LOC);
        for(int i=0;i<trCount && i<TR_ROWS;i++)
            tcz_add(40,176+i*30,AW-80,28,trBusy?CF_UNAVAIL:CF_LINK);
    }else{
        tcz_add(40,320,AW-80,24,CF_HELP);
    }
    cursor_map(tcz,(unsigned)tczn,trBusy?(unsigned)(CF_BUSY+1):0u);
}
static void tabs(void){
    const char *t[]={"计算器","时钟","传输"};
    for(int i=0;i<3;i++){
        label(36+i*96,14,t[i],i==view?BLUE:DIM,1);
        if(i==view)box(32+i*96,50,42,3,1,BLUE);
    }
    box(0,53,AW,1,0,LINE);

}
static void paint(void){
    box(0,0,AW,AH,0,WHITE);
    tabs();
    if(!view)calc_page();else if(view==1)clock_page();else transfer_page();
}
static void click(int x,int y){
    if(y<54 && x>=18 && x<306){view=(x-18)/96;if(view>2)view=2;return;}
    if(view==2){tr_click(x,y);return;}
    int bw=(AW-116)/4,step=bw+12;
    if(!view && y>=162 && y<162+5*52 && x>=40 && x<40+3*step+bw){
        int col=(x-40)/step,row=(y-162)/52;
        if((x-40)%step<bw && (y-162)%52<46)calc_press(btn[row*4+col]);
    }
}
void app(void){
    target(surface,AW,AH);
    tr_init_hosts();
    for(;;){
        if(client_sync(&AW,&AH))target(surface,AW,AH);
        call(QUERY,(u32)&st);
        if(st.uptime-lastRtc>=100 || !rtcOk){
            if(!call(CLOCK,(u32)&rtc))rtcOk=1;
            lastRtc=st.uptime;
        }
        unsigned e;
        while((e=call(EVENT,0))){
            if(e&RESIZED){if(client_sync(&AW,&AH))target(surface,AW,AH);continue;}
            if(e&CLICK)click(e&4095,(e>>12)&4095);
            else if(view<2)calc_key(e&255);
        }
        tr_poll();
        paint();
        call(COMMIT,(u32)surface);
        tools_cursor_sync();
        call(WAIT,0);
    }
}
