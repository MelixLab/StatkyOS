#include "ui.h"
// Terminal 0.5: console window + built-in shell + line-oriented script
// interpreter. Other programs can drive it through the kernel mailbox
// (TERMSUBMIT / TERMREAD) to run command lines and read the output back.
static u32 surface[TW*TH];
static Stats st;
static FsReq dreq, rreq;

#define COLS 100
#define ROWS 20
#define LINES 400
#define LINE_H 20
static char scr[LINES][COLS+1];
static u8 scrKind[LINES];         // 0 output, 1 error, 2 prompt, 3 input echo
static int scrN, scrScroll;
static char input[COLS+1];
static int inputN;
static char cwd[64];
static int cvol, cinode;
static int exitReq;

// Capture buffer for API replies: when capBuf is set, out_line() mirrors
// what the console prints into it.
static char *capBuf;
static int capN, capMax;

static int slen(const char *s){int n=0;while(s[n])n++;return n;}
static int lower(int c){return c>='A'&&c<='Z'?c+32:c;}
static int scmp(const char *a,const char *b){
    while(*a && lower(*a)==lower(*b)){a++;b++;}
    return lower(*a)-lower(*b);
}
static void copyb(void *d,const void *s,unsigned n){
    asm volatile("rep movsb":"+D"(d),"+S"(s),"+c"(n)::"memory");
}
static void cat(char *d,int *n,const char *s){
    while(*s && *n<250)d[(*n)++]=*s++;
    d[*n]=0;
}
static void catn(char *d,int *n,unsigned v){
    char t[12];int k=11;t[k]=0;
    do{t[--k]='0'+v%10;v/=10;}while(v);
    cat(d,n,t+k);
}
static int endsWith(const char *s,const char *t){
    int n=slen(s),m=slen(t);
    if(n<m)return 0;
    for(int i=0;i<m;i++)if(lower(s[n-m+i])!=lower(t[i]))return 0;
    return 1;
}

// ---- console buffer -------------------------------------------------------
static void out_line(const char *s,int kind){
    if(scrN>=LINES){
        for(int i=1;i<LINES;i++){copyb(scr[i-1],scr[i],COLS+1);scrKind[i-1]=scrKind[i];}
        scrN=LINES-1;
    }
    int n=0;
    while(*s && n<COLS)scr[scrN][n++]=*s++;
    scr[scrN][n]=0;
    scrKind[scrN]=(u8)kind;
    scrN++;
    if(capBuf){
        for(int i=0;i<n && capN<capMax-2;i++)capBuf[capN++]=scr[scrN-1][i];
        if(capN<capMax-2)capBuf[capN++]='\n';
    }
}
// Print text, wrapping at the console width. kind: 0 output, 1 error.
static void out(const char *s,int kind){
    char line[COLS+1];int n=0;
    while(*s){
        if(*s=='\n'){
            line[n]=0;
            if(n)out_line(line,kind);
            n=0;s++;continue;
        }
        if(*s=='\r'){s++;continue;}
        if(n>=COLS){line[n]=0;out_line(line,kind);n=0;}
        line[n++]=*s++;
    }
    if(n){line[n]=0;out_line(line,kind);}
}
static void err2(const char *a,const char *b){
    char s[256];int n=0;cat(s,&n,a);cat(s,&n,b);out(s,1);
    dialog("终端",s,MSG_ERROR);
}

// ---- filesystem helpers ---------------------------------------------------
static void norm_path(char *out,const char *p){
    int n=0;
    if(!p[0])p="/";
    for(;p[n] && n<63;n++)out[n]=p[n];
    out[n]=0;
    if(n>1 && out[n-1]=='/')out[n-1]=0;
}
static int parent_of(int vol,int inode);
// Resolve a path (absolute, or relative to basePath) on vol.
static int resolve_at(int vol,const char *want,const char *basePath,int *outInode,char *outPath){
    int node=0;
    char work[128];
    if(want[0]!='/' && basePath && basePath[0]){
        int wn=0;
        norm_path(work,basePath);
        wn=slen(work);
        if(wn==1 && work[0]=='/')wn=0;
        if(wn+(int)slen(want)+2>128)return -1;
        {
            work[wn++]='/';
            while(*want && wn<127)work[wn++]=*want++;
            work[wn]=0;
            want=work;
        }
    }
    const char *p=want;
    while(*p=='/')p++;
    while(*p){
        char comp[28];int cn=0;
        while(*p && *p!='/' && cn<27)comp[cn++]=*p++;
        if(*p && *p!='/')return -1;
        comp[cn]=0;
        while(*p=='/')p++;
        if(scmp(comp,".")==0)continue;
        if(scmp(comp,"..")==0){
            node=parent_of(vol,node);
            continue;
        }
        dreq.vol=vol;dreq.parent=node;dreq.count=0;dreq.result=0;
        if(call(FSTABLE,(u32)&dreq) || dreq.result<0)return -1;
        int found=-1;
        for(int i=0;i<(int)dreq.count;i++)
            if(scmp(dreq.entries[i].name,comp)==0){found=(int)dreq.entries[i].inode;break;}
        if(found<0)return -1;
        node=found;
    }
    if(outInode)*outInode=node;
    if(outPath){
        dreq.vol=vol;dreq.parent=node;dreq.count=0;dreq.result=0;
        if(call(FSTABLE,(u32)&dreq) || dreq.result<0)return -1;
        norm_path(outPath,dreq.path);
    }
    return 0;
}
static int parent_of(int vol,int inode){
    if(inode==0)return 0;
    dreq.vol=vol;dreq.parent=inode;dreq.count=0;dreq.result=0;
    if(call(FSTABLE,(u32)&dreq) || dreq.result<0)return 0;
    int cut=slen(dreq.path);
    while(cut>1 && dreq.path[cut-1]!='/')cut--;
    if(cut>1)cut--;
    char up[64];int un=0;
    for(int i=0;i<cut && un<63;i++)up[un++]=dreq.path[i];
    up[un]=0;
    if(!un){up[0]='/';up[1]=0;}
    int nd=0;
    if(resolve_at(vol,up,0,&nd,0)<0)return 0;
    return nd;
}
static int read_file(int vol,int inode,char *buf,int max){
    rreq.vol=vol;rreq.inode=inode;rreq.size=0;rreq.result=0;
    if(call(FSREAD,(u32)&rreq) || rreq.result<0)return -1;
    int n=rreq.result;if(n>max-1)n=max-1;
    copyb(buf,rreq.data,n);buf[n]=0;
    return n;
}

// ---- shell variables ------------------------------------------------------
#define VARS 16
static char varName[VARS][20];
static char varVal[VARS][48];
static int varCount;
static int echoOn;
static int lastError;

static const char *var_get(const char *name,int nlen){
    for(int i=0;i<varCount;i++){
        int k=0;
        while(k<nlen && varName[i][k] && lower(varName[i][k])==lower(name[k]))k++;
        if(k==nlen && !varName[i][k] && !name[k])return varVal[i];
    }
    return 0;
}
static void var_set(const char *name,int nlen,const char *val){
    if(nlen<1 || nlen>19)return;
    for(int i=0;i<varCount;i++){
        int k=0;
        while(k<nlen && varName[i][k] && lower(varName[i][k])==lower(name[k]))k++;
        if(k==nlen && !varName[i][k]){
            int j=0;while(val[j] && j<47){varVal[i][j]=val[j];j++;}varVal[i][j]=0;
            return;
        }
    }
    if(varCount>=VARS)return;
    for(int k=0;k<nlen;k++)varName[varCount][k]=name[k];
    varName[varCount][nlen]=0;
    int j=0;while(val[j] && j<47){varVal[varCount][j]=val[j];j++;}varVal[varCount][j]=0;
    varCount++;
}
// Expand %VAR% references in src into dst.
static void expand(char *dst,const char *src){
    int n=0;
    while(*src && n<230){
        if(*src=='%'){
            const char *e=src+1;int vl=0;
            while(*e && *e!='%' && vl<19){e++;vl++;}
            if(*e=='%' && vl>0){
                const char *v=var_get(src+1,vl);
                if(v){int j=0;while(v[j] && n<230)dst[n++]=v[j++];}
                src=e+1;continue;
            }
        }
        dst[n++]=*src++;
    }
    dst[n]=0;
}

// ---- commands -------------------------------------------------------------
static void do_dir(const char *where){
    int node=cinode;
    char dir[64];
    if(where && where[0]){
        if(resolve_at(cvol,where,cwd,&node,dir)<0){err2("找不到路径: ",where);lastError=1;return;}
    }else{
        norm_path(dir,cwd);
    }
    dreq.vol=cvol;dreq.parent=(u32)node;dreq.count=0;dreq.result=0;
    if(call(FSTABLE,(u32)&dreq) || dreq.result<0){out("目录不可用。",1);lastError=1;return;}
    char line[200];int n=0;
    cat(line,&n," 目录: ");
    norm_path(dir,dreq.path);
    cat(line,&n,dir);
    cat(line,&n,"    (");
    catn(line,&n,dreq.count);
    cat(line,&n," 项)");
    out(line,0);
    for(int i=0;i<(int)dreq.count && i<256;i++){
        FsEntry *e=&dreq.entries[i];
        n=0;
        cat(line,&n,e->type==FS_DIR?"  <DIR>  ":"         ");
        cat(line,&n,e->name);
        if(e->type!=FS_DIR){
            int used=slen(e->name)+16;
            for(int k=used;k<46;k++)cat(line,&n," ");
            catn(line,&n,e->size);
            cat(line,&n," 字节");
        }
        out(line,0);
    }
}
static void do_cd(const char *where){
    if(!where || !where[0]){out(cwd,0);return;}
    int node;char np[64];
    if(resolve_at(cvol,where,cwd,&node,np)<0){err2("找不到路径: ",where);lastError=1;return;}
    dreq.vol=cvol;dreq.parent=(u32)node;dreq.count=0;dreq.result=0;
    if(call(FSTABLE,(u32)&dreq) || dreq.result<0){err2("不是目录: ",where);lastError=1;return;}
    cinode=node;norm_path(cwd,dreq.path);
}
static void do_type(const char *name){
    int node;char np[64];
    if(resolve_at(cvol,name,cwd,&node,np)<0){err2("找不到文件: ",name);lastError=1;return;}
    static char buf[3910];
    int n=read_file(cvol,node,buf,sizeof buf);
    if(n<0){err2("无法读取: ",name);lastError=1;return;}
    if(!n){out("(空文件)",0);return;}
    out(buf,0);
}
static void do_del(const char *name){
    int node;char np[64];
    if(resolve_at(cvol,name,cwd,&node,np)<0){err2("找不到文件: ",name);lastError=1;return;}
    dreq.vol=cvol;dreq.parent=(u32)node;dreq.count=0;dreq.result=0;
    if(call(FSTABLE,(u32)&dreq)==0 && dreq.result>=0 && dreq.count>0){err2("目录不为空: ",name);lastError=1;return;}
    rreq.vol=cvol;rreq.inode=(u32)node;rreq.result=0;
    if(call(FSDELETE,(u32)&rreq) || rreq.result<0){err2("删除失败: ",name);lastError=1;return;}
}
static void do_mkdir(const char *name){
    dreq.vol=cvol;dreq.parent=(u32)cinode;dreq.result=0;dreq.type=FS_DIR;
    for(int k=0;k<28;k++)dreq.name[k]=0;
    int n=0;while(name[n] && n<27){dreq.name[n]=name[n];n++;}
    call(FSMKDIR,(u32)&dreq);
    if(dreq.result<0){err2("新建目录失败: ",name);lastError=1;}
}
static int run_program(const char *name,const char *args){
    int vol=cvol,node,bare=1;
    const char *base=cwd;
    if(data_slot(name)){vol=data_slot(name);name+=vol==1?5:6;base="/";bare=0;}
    else if(name[0]=='/'){vol=0;base="/";bare=0;}
    else if(name[0] && name[1]==':'){
        if(lower(name[0])!='c' && lower(name[0])!='d')goto missing;
        vol=lower(name[0])=='d';name+=2;base="/";bare=0;
    }
    char path[128];int n=0;
    for(;name[n];n++){
        if(n>=127)goto missing;
        path[n]=name[n]=='\\'?'/':name[n];
        if(path[n]=='/')bare=0;
    }
    path[n]=0;
    if(!n)goto missing;
    if(resolve_at(vol,path,base,&node,0)<0){
        if(!bare || (resolve_at(0,path,"/System/Apps",&node,0)<0 &&
                     resolve_at(0,path,"/Linux/bin",&node,0)<0))goto missing;
        vol=0;
    }
    SpawnArgs req={{vol,node},{0}};
    if(slen(args)>=160){out("参数过长",1);return lastError=1;}
    copyb(req.args,args,slen(args)+1);
    if((int)call(SPAWN_ARGS,(u32)&req)<0){out("启动失败",1);lastError=1;return 0;}
    return 1;
missing:
    err2("找不到应用: ",name);lastError=1;return 0;
}

// ---- script interpreter ---------------------------------------------------
static char script[4000];
static int scriptLen, scriptPc, scriptActive;
static int runLine(const char *line);

// Fetch the next script line (trimmed). Returns 0 at end of script.
static int script_next(char *outLine){
    if(scriptPc>=scriptLen)return 0;
    int n=0;
    while(scriptPc<scriptLen && script[scriptPc]!='\n'){
        char c=script[scriptPc++];
        if(c=='\r')continue;
        if(n<220)outLine[n++]=c;
    }
    if(scriptPc<scriptLen && script[scriptPc]=='\n')scriptPc++;
    outLine[n]=0;
    int lead=0;while(outLine[lead]==' ' || outLine[lead]=='\t')lead++;
    if(lead)for(int i=0;i+lead<=n;i++)outLine[i]=outLine[i+lead];
    int e=slen(outLine);
    while(e>0 && (outLine[e-1]==' ' || outLine[e-1]=='\t'))outLine[--e]=0;
    return 1;
}
static int find_label(const char *name){
    int pc=0;
    while(pc<scriptLen){
        int start=pc,n=0;char buf[220];
        while(pc<scriptLen && script[pc]!='\n'){
            char c=script[pc++];
            if(c!='\r' && n<220)buf[n++]=c;
        }
        if(pc<scriptLen && script[pc]=='\n')pc++;
        buf[n]=0;
        int lead=0;while(lead<n && (buf[lead]==' ' || buf[lead]=='\t'))lead++;
        if(lead<n && buf[lead]==':'){
            char lab[28];int k=0;
            while(buf[lead+1+k] && buf[lead+1+k]!=' ' && k<27){lab[k]=buf[lead+1+k];k++;}
            lab[k]=0;
            if(scmp(lab,name)==0)return start;
        }
    }
    return -1;
}
static void run_script(const char *name){
    int node;char np[64];
    if(resolve_at(cvol,name,cwd,&node,np)<0){err2("找不到脚本: ",name);lastError=1;return;}
    int n=read_file(cvol,node,script,sizeof script);
    if(n<0){err2("无法读取脚本: ",name);lastError=1;return;}
    scriptLen=n;scriptPc=0;scriptActive=1;
    out("[脚本] ",0);
    out(name,0);
    int guard=0;
    while(guard++<500){
        char line[240];
        if(!script_next(line))break;
        if(!line[0])continue;
        if(line[0]==':')continue;             // label
        if(line[0]=='@'){                    // @ line: strip the at sign
            for(int i=0;i+1<=slen(line);i++)line[i]=line[i+1];
        }
        runLine(line);
        if(exitReq)break;
    }
    scriptActive=0;
    exitReq=0;
}
static void do_if(char *cond){
    // if not exist <file> cmd   |   if a==b cmd   |   if \"a\"==\"b\" cmd
    int neg=0;
    while(*cond==' ')cond++;
    if(slen(cond)>4 && lower(cond[0])=='n' && lower(cond[1])=='o' && lower(cond[2])=='t' && cond[3]==' '){
        neg=1;cond+=4;
        while(*cond==' ')cond++;
    }
    int truth=0;
    if(slen(cond)>5 && lower(cond[0])=='e' && lower(cond[1])=='x' && lower(cond[2])=='i' && lower(cond[3])=='s' && lower(cond[4])=='t' && cond[5]==' '){
        char *fn=cond+6;
        while(*fn==' ')fn++;
        char nm[40];int k=0;
        while(*fn && *fn!=' ' && k<39)nm[k++]=*fn++;
        nm[k]=0;
        int node;char np[64];
        truth=resolve_at(cvol,nm,cwd,&node,np)==0;
        cond=fn;
    }else{
        char *p=cond;
        char a[80];int an=0;
        if(*p=='\"'){p++;while(*p && *p!='\"' && an<79)a[an++]=*p++;}
        else while(*p && *p!='=' && an<79)a[an++]=*p++;
        a[an]=0;
        if(*p=='\"')p++;
        if(*p=='=' && p[1]=='=')p+=2;
        while(*p==' ')p++;
        char b[80];int bn=0;
        if(*p=='\"'){p++;while(*p && *p!='\"' && bn<79)b[bn++]=*p++;}
        else while(*p && *p!=' ' && bn<79)b[bn++]=*p++;
        b[bn]=0;
        truth=scmp(a,b)==0;
        while(*p==' ')p++;
        cond=p;
    }
    if(neg)truth=!truth;
    if(truth && *cond)runLine(cond);
}
static void do_for(char *rest){
    // for %%x in (a b c) do cmd
    char *p=rest;
    while(*p==' ')p++;
    if(p[0]!='%' || p[1]!='%'){out("for 语法错误",1);lastError=1;return;}
    char var=p[2];
    p+=3;
    while(*p==' ')p++;
    if(lower(p[0])!='i' || lower(p[1])!='n' || p[2]!=' '){out("for 语法错误",1);lastError=1;return;}
    p+=4;
    while(*p==' ')p++;
    if(*p!='('){out("for 缺少 (",1);lastError=1;return;}
    p++;
    char *q=p;
    while(*q && *q!=')')q++;
    if(*q!=')'){out("for 缺少 )",1);lastError=1;return;}
    *q++=0;
    while(*q==' ')q++;
    if(lower(q[0])!='d' || lower(q[1])!='o'){out("for 缺少 do",1);lastError=1;return;}
    q+=2;while(*q==' ')q++;
    char items[240];copyb(items,p,slen(p)+1);
    char *it=items;
    while(*it){
        while(*it==' ')it++;
        if(!*it)break;
        char item[60];int k=0;
        while(*it && *it!=' ' && k<59)item[k++]=*it++;
        item[k]=0;
        char line[240];int ln=0;
        for(char *s=q;*s && ln<238;s++){
            if(s[0]=='%' && s[1]=='%' && lower(s[2])==lower(var)){
                cat(line,&ln,item);s+=2;
            }else line[ln++]=*s;
        }
        line[ln]=0;
        runLine(line);
        if(exitReq)break;
    }
}

static int runLine(const char *raw){
    char expanded[240];
    expand(expanded,raw);
    char line[240];int ln=0;
    for(const char *p=expanded;*p && ln<238;p++)line[ln++]=*p;
    line[ln]=0;
    int s=0;while(line[s]==' ' || line[s]=='\t')s++;
    int e=slen(line);while(e>s && (line[e-1]==' ' || line[e-1]=='\t'))e--;
    line[e]=0;
    if(!line[s])return 0;
    char *cmd=line+s;
    if(cmd[0]=='@'){cmd++;while(*cmd==' ')cmd++;}

    char tok[TERM_CMD+1];int tn=0;
    const char *p=cmd;
    while(*p && *p!=' ' && *p!='\t' && tn<TERM_CMD)tok[tn++]=*p++;
    tok[tn]=0;
    while(*p==' ' || *p=='\t')p++;
    char *rest=(char*)p;

    lastError=0;
    // Drive switch: "c:" / "d:" moves the shell to that volume's root.
    if(tok[1]==':' && !tok[2] && (lower(tok[0])=='c' || lower(tok[0])=='d')){
        int v=lower(tok[0])=='d'?1:0;
        dreq.vol=v;dreq.parent=0;dreq.count=0;dreq.result=0;
        if(call(FSTABLE,(u32)&dreq) || dreq.result<0){err2("找不到驱动器: ",tok);lastError=1;return 1;}
        cvol=v;cinode=0;cwd[0]='/';cwd[1]=0;
        return 0;
    }
    if(!scmp(tok,"dialog")){
        unsigned kind=MSG_INFO;
        char flag[8];int k=0;
        while(rest[k] && rest[k]!=' ' && rest[k]!=9 && k<7){flag[k]=rest[k];k++;}
        flag[k]=0;
        if(!scmp(flag,"/error") || !scmp(flag,"/info")){
            if(!scmp(flag,"/error"))kind=MSG_ERROR;
            rest+=k;while(*rest==' ' || *rest==9)rest++;
        }
        int len=slen(rest);
        if(len>=2 && rest[0]=='"' && rest[len-1]=='"'){rest[len-1]=0;rest++;}
        if(!*rest){out("用法: dialog [/error | /info] 消息内容",1);return lastError=1;}
        int result=dialog("终端",rest,kind);
        if(result)out(result==-2?"弹窗队列已满":"消息内容无效",1);
        return lastError=result!=0;
    }
    if(!scmp(tok,"disks")){
        static DiskList drives;
        if(call(DISK_LIST,(u32)&drives))return lastError=1;
        for(unsigned i=0;i<drives.count;i++){
            DiskEntry *d=&drives.entries[i];char line[256],size[24];
            disk_capacity(size,d->mib);
            int n=0;cat(line,&n,d->mounted?(d->slot?volume_prefix(d->slot):"/"):d->slot>=128?"BIOS only":"unmounted");
            cat(line,&n,"   ");cat(line,&n,size);cat(line,&n,"   ");
            cat(line,&n,d->model);out(line,0);
        }
        return lastError=0;
    }
    if(!scmp(tok,"help")){
        out("内置命令: help clear version date ls cd cat rm mkdir echo set if for goto rem exit",0);
        out("系统工具: disks | ps  |  run <应用>  |  linux <命令> [参数]  |  .sh 脚本",0);
        out("弹窗: dialog Hello  |  dialog /error File not found",0);
        out("示例: linux uname -a     linux ls /     cd /home",0);
        out("      run bench          dialog Hello",0);
        return 0;
    }
    if(!scmp(tok,"clear")){scrN=0;scrScroll=0;return 0;}
    if(!scmp(tok,"version")){out("Statky OS 0.5  [版本 0.5.1]   终端 0.5",0);return 0;}
    if(!scmp(tok,"date")){
        Clock c;
        if(call(CLOCK,(u32)&c)==0){
            char b[80];int n=0;cat(b,&n,"当前时间  ");
            char t[12];int k=0;
            t[k++]='0'+c.year/1000%10;t[k++]='0'+c.year/100%10;t[k++]='0'+c.year/10%10;t[k++]='0'+c.year%10;t[k++]='-';
            t[k++]='0'+c.month/10;t[k++]='0'+c.month%10;t[k++]='-';
            t[k++]='0'+c.day/10;t[k++]='0'+c.day%10;t[k++]=' ';t[k]=0;
            cat(b,&n,t);
            k=0;t[k++]='0'+c.hour/10;t[k++]='0'+c.hour%10;t[k++]=':';
            t[k++]='0'+c.minute/10;t[k++]='0'+c.minute%10;t[k]=0;
            cat(b,&n,t);
            out(b,0);
        }else out("时钟不可用。",1);
        return 0;
    }
    if(!scmp(tok,"dir") || !scmp(tok,"ls") || !scmp(tok,"cat") || !scmp(tok,"type") || !scmp(tok,"del") || !scmp(tok,"rm")){
        int old=cvol;
        if(data_slot(rest)){cvol=data_slot(rest);rest+=cvol==1?5:6;if(!*rest)rest="/";}
        else if(*rest=='/')cvol=0;
        if(!scmp(tok,"ls") || !scmp(tok,"dir"))do_dir(rest);
        else if(!scmp(tok,"cat") || !scmp(tok,"type"))do_type(rest);
        else do_del(rest);
        cvol=old;return lastError;
    }
    if(!scmp(tok,"cd")){
        int old=cvol;
        if(data_slot(rest)){cvol=data_slot(rest);rest+=cvol==1?5:6;if(!*rest)rest="/";}
        else if(*rest=='/')cvol=0;
        else if(cvol && !cwd[1] && !scmp(rest,"..")){cvol=0;rest="/";}
        do_cd(rest);if(lastError)cvol=old;
        return lastError;
    }
    if(!scmp(tok,"mkdir") || !scmp(tok,"md")){do_mkdir(rest);return lastError;}
    if(!scmp(tok,"echo")){
        if(lower(rest[0])=='o' && lower(rest[1])=='f' && lower(rest[2])=='f' && (!rest[3] || rest[3]==' ')){echoOn=0;return 0;}
        if(lower(rest[0])=='o' && lower(rest[1])=='n' && (!rest[2] || rest[2]==' ')){echoOn=1;return 0;}
        out(rest,0);
        return 0;
    }
    if(!scmp(tok,"set")){
        char *eq=rest;
        while(*eq && *eq!='=')eq++;
        if(!*eq){out("set 语法: set 名称=值",1);lastError=1;return 1;}
        var_set(rest,(int)(eq-rest),eq+1);
        return 0;
    }
    if(!scmp(tok,"if")){do_if(rest);return lastError;}
    if(!scmp(tok,"for")){do_for(rest);return lastError;}
    if(!scmp(tok,"goto")){
        if(!scriptActive){out("goto 只能在脚本中使用",1);lastError=1;return 1;}
        int target=find_label(rest);
        if(target<0){err2("找不到标签: ",rest);lastError=1;return 1;}
        scriptPc=target;
        return 0;
    }
    if(!scmp(tok,"rem"))return 0;
    if(!scmp(tok,"pause"))return 0;
    if(!scmp(tok,"exit")){exitReq=1;return 0;}
    if(!scmp(tok,"ps")){
        call(QUERY,(u32)&st);
        static AppList apps;
        call(APPINFO,(u32)&apps);
        char b[120];int n=0;
        cat(b,&n,"PID  名称                内存");
        out(b,0);
        for(int i=0;i<TASK_SLOTS;i++){
            if(i==9 || !st.proc[i].alive)continue;
            n=0;
            const char *name=apps.slot[i].name;
            catn(b,&n,st.proc[i].instance);
            cat(b,&n,"  ");cat(b,&n,name);
            int pad=20-slen(name);
            for(int k=0;k<pad;k++)cat(b,&n," ");
            catn(b,&n,st.proc[i].privateKB);
            cat(b,&n," KiB");
            out(b,0);
        }
        return 0;
    }
    if(!scmp(tok,"run") || !scmp(tok,"linux")){
        char app[132];int n=0,elf=!scmp(tok,"linux");
        if(elf){
            int k=0;while(rest[k] && rest[k]!=' ')k++;
            if(*rest!='/' && *rest!='.' && *rest!='"' && (k<4 || rest[k-4]!='.' || lower(rest[k-3])!='e' || lower(rest[k-2])!='l' || lower(rest[k-1])!='f')){
                run_program("/Linux/bin/statbox.elf",rest);return lastError;
            }
        }
        int quoted=*rest=='"';if(quoted)rest++;
        while(*rest && (quoted?*rest!='"':*rest!=' ') && n<127)app[n++]=*rest++;
        if(!n || (quoted && *rest!='"') || (n==127 && *rest)){out("请指定应用路径",1);return lastError=1;}
        if(quoted)rest++;
        while(*rest==' ')rest++;
        app[n]=0;
        if(!elf && !endsWith(app,".stx") && !endsWith(app,".elf") && !endsWith(app,".exe"))
            copyb(app+n,elf?".elf":".stx",5);
        run_program(app,rest);
        return lastError;
    }
    if(endsWith(tok,".cmd") || endsWith(tok,".sh") || endsWith(tok,".bat")){run_script(tok);return lastError;}
    if(endsWith(tok,".stx") || endsWith(tok,".elf")){run_program(tok,rest);return lastError;}
    {
        char cand[256];int n=0;cat(cand,&n,tok);cat(cand,&n,".cmd");
        int node;char np[64];
        if(resolve_at(cvol,cand,cwd,&node,np)==0){run_script(cand);return lastError;}
    }
    err2("未知命令: ",tok);
    lastError=1;
    return 1;
}

// ---- window ---------------------------------------------------------------
static void prompt_text(char *p,int *n){
    cat(p,n,volume_prefix(cvol));
    if(!cvol || cwd[1])cat(p,n,slen(cwd)>36?"/...":cwd);
    cat(p,n," $ ");
}
// The prompt is not stored in the scrollback: paint() draws it, together with
// the text being typed, right after the last output line.
static void prompt_line(void){} 
static void submit(void){
    input[inputN]=0;
    char cmd[COLS+1];copyb(cmd,input,inputN+1);
    inputN=0;input[0]=0;
    if(!cmd[0]){prompt_line();return;}
    // Echo the typed line into the scrollback, like a real terminal.
    char full[256];int fn=0;
    prompt_text(full,&fn);
    cat(full,&fn,cmd);
    out_line(full,3);
    runLine(cmd);
    if(exitReq){exitReq=0;out("会话继续运行。",0);}
    prompt_line();
}
#define TABH 38
static void paint(void){
    box(0,0,TW,TH,0,0x0c0c0c);
    // Tab strip.
    box(0,0,TW,TABH,0,0x202020);
    int tx=0,tw=236;
    box(tx,0,tw,TABH,0,0x2d2d2d);
    box(tx,0,tw,1,0,0x3a3a3a);
    lib_icon(tx+14,11,IL_TERMINAL,18,0xd4d4d4);
    label(tx+40,10,"Statky 终端",0xf2f2f2,0);
    int cx=tx+tw-22,cy=TABH/2;
    for(int j=-4;j<=4;j++){dot(cx+j,cy+j,0xb0b0b0);dot(cx+j,cy-j,0xb0b0b0);}
    box(tx+tw-1,0,1,TABH,0,0x1a1a1a);
    // Window controls on the right of the strip (dwm maps clicks here to
    // minimise / close): minimise then close.
    box(TW-86,TABH/2-1,12,2,0,0xd4d4d4);
    {int qx=TW-23,qy=TABH/2;for(int j=-5;j<=5;j++){dot(qx+j,qy+j,0xd4d4d4);dot(qx+j,qy-j,0xd4d4d4);}}

    // Console: output flows from the top, and the prompt with the text being
    // typed follows the last output line, right where the typing happens.
    int top=TABH+10;
    int maxLines=(TH-top-8)/LINE_H;if(maxLines<2)maxLines=2;
    int histVis=maxLines-1;
    int last=scrN-1-scrScroll;if(last>=scrN)last=scrN-1;
    int first=last-histVis+1;if(first<0)first=0;
    int y=top;
    for(int i=first;i<=last && y+LINE_H<=TH-6;i++){
        int kind=scrKind[i];
        u32 col=kind==1?0xf4877a:(kind==2?0xd4d4d4:(kind==3?0xffffff:0xcccccc));
        if(scr[i][0])label(14,y+1,scr[i],col,0);
        y+=LINE_H;
    }
    char p[120];int pn=0;
    prompt_text(p,&pn);
    int startx=label(14,y+1,p,0xd4d4d4,0);
    int ex=label(startx,y+1,input,0xffffff,0);
    if((st.uptime/25)%2==0)box(ex+1,y+3,9,17,0,0xf2f2f2);
    if(scrN>maxLines){
        int trackH=TH-top-6;
        int thumbH=trackH*maxLines/scrN;if(thumbH<24)thumbH=24;
        int maxScroll=scrN-maxLines;if(maxScroll<1)maxScroll=1;
        int ty=top+(trackH-thumbH)*(maxScroll-scrScroll)/maxScroll;
        box(TW-8,top,4,trackH,2,0x1f1f1f);
        box(TW-8,ty,4,thumbH,2,0x5a6572);
    }
}

// ---- inter-program API: serve TERMSUBMIT / TERMGET / TERMREAD -------------
static char apiCmd[TERM_CMD+1];
static char apiOut[TERM_TEXT];
static void api_serve(void){
    apiCmd[0]=0;
    int len=call(TERMGET,(u32)apiCmd);
    if(len<=0)return;
    apiCmd[len]=0;
    capBuf=apiOut;capN=0;capMax=TERM_TEXT-1;
    lastError=0;
    runLine(apiCmd);
    capBuf=0;
    apiOut[capN]=0;
    call(TERMPUT,(u32)apiOut);
    call(TERMDONE,0);
}

void app(void){
    target(surface,TW,TH);
    static WinStyle style={STYLE_FUSED,0x202020};
    call(STYLE,(u32)&style);
    cvol=0;cinode=0;cwd[0]='/';cwd[1]=0;inputN=0;scrN=0;scrScroll=0;
    call(QUERY,(u32)&st);
    out("Statky 终端 0.5",0);
    out("输入 help 查看命令。",0);
    out_line("",0);
    prompt_line();
    for(;;){
        call(QUERY,(u32)&st);
        unsigned e;
        while((e=call(EVENT,0))){
            if(e&WHEEL){
                if(e&WHEEL_UP){if(scrScroll<scrN-ROWS)scrScroll++;}
                else{if(scrScroll>0)scrScroll--;}
                continue;
            }
            if(e&CLICK)continue;
            // Plain key codes arrive as POST events (slot 10 uses no flags).
            int c=(int)(e&0xffff);
            if(c==10 || c==13){submit();continue;}
            if(c==8 || c==127){if(inputN>0)inputN--;input[inputN]=0;continue;}
            if(c==27)continue;
            if(c>=32 && c<127 && inputN<COLS-1){input[inputN++]=(char)c;input[inputN]=0;}
        }
        ConsoleChunk chunk;
        while((int)call(CONSOLE_READ,(u32)&chunk)>0)out(chunk.text,0);
        api_serve();
        paint();
        call(COMMIT,(u32)surface);
        call(WAIT,0);
    }
}
