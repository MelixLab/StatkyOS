#include "ui.h"
// Terminal 0.5: console window + built-in shell + line-oriented script
// interpreter. Other programs can drive it through the kernel mailbox
// (TERMSUBMIT / TERMREAD) to run command lines and read the output back.
static u32 surface[WIN_MAX_PIXELS];
static Stats st;
static FsReq dreq, rreq, areq;

#define COLS 80
#define ROWS 20
static int AW=TW,AH=TH,termCols=COLS;
#define LINES 400
#define LINE_H 20
#define CELL_W 10
#define MAXB 200
#define VARS 16
#define MAX_TTABS 4
extern const u8 fontmono[];

// One independent shell session per terminal tab. The existing command/parser
// code addresses the active session through the short aliases below.
typedef struct {
    char scr[LINES][MAXB];
    u8 scrCol[LINES][MAXB];       // 0 = 用 scrKind 的默认色，否则调色板索引
    u8 scrKind[LINES];            // 0 output, 1 error, 2 prompt, 3 input echo, 4 heading
    int scrN, scrScroll;
    char input[MAXB];
    int inputN;
    char cwd[64];
    int cvol, cinode;
    int exitReq;
    char varName[VARS][20];
    char varVal[VARS][48];
    int varCount;
    int echoOn;
    int lastError;
    char script[4000];
    int scriptLen, scriptPc, scriptActive;
} TermTab;
static TermTab termTabs[MAX_TTABS];
static TermTab *T=&termTabs[0];
static int ttN=1, ttActive=0;
#define scr (T->scr)
#define scrCol (T->scrCol)
#define scrKind (T->scrKind)
#define scrN (T->scrN)
#define scrScroll (T->scrScroll)
#define input (T->input)
#define inputN (T->inputN)
#define cwd (T->cwd)
#define cvol (T->cvol)
#define cinode (T->cinode)
#define exitReq (T->exitReq)
#define varName (T->varName)
#define varVal (T->varVal)
#define varCount (T->varCount)
#define echoOn (T->echoOn)
#define lastError (T->lastError)
#define script (T->script)
#define scriptLen (T->scriptLen)
#define scriptPc (T->scriptPc)
#define scriptActive (T->scriptActive)

// Capture buffer for API replies: when capBuf is set, out_line() mirrors
// what the console prints into it.
static char *capBuf;
static int capN, capMax;

static int slen(const char *s){int n=0;while(s[n])n++;return n;}
static int lower(int c){return c>='A'&&c<='Z'?c+32:c;}
static void cathex(char *d,int *n,unsigned v,int digits){
    const char *hx="0123456789abcdef";
    for(int i=digits-1;i>=0;i--){if(*n<250)d[(*n)++]=hx[(v>>(i*4))&15];}
    d[*n]=0;
}
static int parse_word(const char **p,char *out,int max){
    while(**p==' ' || **p=='\t')(*p)++;
    int n=0;
    while(**p && **p!=' ' && **p!='\t' && n<max-1){out[n++]=**p;(*p)++;}
    out[n]=0;
    return n;
}
static const char *role_name(unsigned r){return r==ROLE_SYSTEM?"特殊权限":r==ROLE_ADMIN?"管理员":r==ROLE_USER?"普通用户":"来宾";}
static void acct_zero(AccountReq *r){
    u8 *b=(u8*)r;for(unsigned i=0;i<sizeof *r;i++)b[i]=0;
}
// Set while Terminal serves a TERMSUBMIT mailbox command: account management
// and session changes are refused for non-interactive callers.
static int inApi;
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
// UTF-8 解码：返回码点并写回字节数。终端按 80 列等宽网格排版，中文占 2 列。
static int utf_cp(const char *s,int *len){
    const u8 *p=(const u8*)s;
    if(p[0]<0x80){*len=1;return p[0];}
    if((p[0]&0xE0)==0xC0 && p[1]){*len=2;return ((p[0]&31)<<6)|(p[1]&63);}
    if((p[0]&0xF0)==0xE0 && p[1] && p[2]){*len=3;return ((p[0]&15)<<12)|((p[1]&63)<<6)|(p[2]&63);}
    *len=1;return '?';
}
static int cp_cells(int cp){return cp>=0x2E80?2:1;}
static int dispw(const char *s){
    int w=0;
    while(*s){int l,cp=utf_cp(s,&l);w+=cp_cells(cp);s+=l;}
    return w;
}
static void push_raw(const char *s,int n,int kind,const u8 *cols){
    if(n>MAXB-1)n=MAXB-1;
    if(scrN>=LINES){
        for(int i=1;i<LINES;i++){
            copyb(scr[i-1],scr[i],MAXB);copyb(scrCol[i-1],scrCol[i],MAXB);
            scrKind[i-1]=scrKind[i];
        }
        scrN=LINES-1;
    }
    copyb(scr[scrN],s,n);scr[scrN][n]=0;
    if(cols)copyb(scrCol[scrN],cols,n);else for(int i=0;i<n;i++)scrCol[scrN][i]=0;
    scrKind[scrN]=(u8)kind;
    scrN++;
    if(capBuf){
        for(int i=0;i<n && capN<capMax-2;i++)capBuf[capN++]=scr[scrN-1][i];
        if(capN<capMax-2)capBuf[capN++]='\n';
    }
}
static void out_line(const char *s,int kind){
    int n=slen(s);if(n>MAXB-1)n=MAXB-1;
    push_raw(s,n,kind,0);
}
// Print text, wrapping at the current terminal column width.
static void out(const char *s,int kind){
    char line[MAXB];int n=0,col=0;
    while(*s){
        if(*s=='\n'){
            if(n)out_line(line,kind);
            n=0;col=0;s++;continue;
        }
        if(*s=='\r'){s++;continue;}
        int l,cp=utf_cp(s,&l),w=cp_cells(cp);
        if(col+w>termCols || n+l>=MAXB-1){
            line[n]=0;out_line(line,kind);
            n=0;col=0;
        }
        for(int i=0;i<l;i++)line[n++]=*s++;
        col+=w;
    }
    if(n){line[n]=0;out_line(line,kind);}
}
static void err2(const char *a,const char *b){
    char s[256];int n=0;cat(s,&n,a);cat(s,&n,b);out(s,1);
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
        // FSATTR returns the absolute path for both files and directories
        // (a file cannot be passed to FSTABLE, which lists a directory).
        areq.vol=vol;areq.inode=(u32)node;areq.result=0;
        if(call(FSATTR,(u32)&areq) || areq.result<0)return -1;
        norm_path(outPath,areq.path);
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
static void do_touch(const char *name){
    if(!name || !name[0]){out("用法: touch <文件>",1);lastError=1;return;}
    areq.vol=cvol;areq.parent=(u32)cinode;areq.type=FS_FILE;areq.result=0;
    for(int k=0;k<28;k++)areq.name[k]=0;
    int n=0;while(name[n] && name[n]!=' ' && n<27){areq.name[n]=name[n];n++;}
    call(FSMKDIR,(u32)&areq);
    if(areq.result==-2)return; // already exists
    if(areq.result==-5){out("权限不足：无权在该目录创建文件。",1);lastError=1;return;}
    if(areq.result<0){err2("无法创建: ",name);lastError=1;}
}
static void append_perms(char *b,int *n,unsigned bits){
    int first=1;
    if(bits&FM_READ){cat(b,n,first?"读":"/读");first=0;}
    if(bits&FM_WRITE){cat(b,n,first?"写":"/写");first=0;}
    if(bits&FM_DELETE){cat(b,n,first?"删除":"/删除");first=0;}
    if(bits&FM_EXEC){cat(b,n,first?"运行":"/运行");first=0;}
    if(first)cat(b,n,"无");
}
static void do_stat(const char *name){
    if(!name || !name[0]){out("用法: stat <文件或目录>",1);lastError=1;return;}
    int node;char np[64];
    if(resolve_at(cvol,name,cwd,&node,np)<0){err2("找不到: ",name);lastError=1;return;}
    areq.vol=cvol;areq.inode=(u32)node;areq.result=0;
    if(call(FSATTR,(u32)&areq) || areq.result<0){out("无法读取属性。",1);lastError=1;return;}
    char b[220];int n=0;
    cat(b,&n,"  名称: ");cat(b,&n,areq.name);
    cat(b,&n,areq.type==FS_DIR?"  [文件夹]":"  [文件]");out(b,0);
    n=0;cat(b,&n,"  位置: ");cat(b,&n,areq.path);out(b,0);
    n=0;cat(b,&n,"  大小: ");catn(b,&n,areq.size);cat(b,&n," 字节   占用: ");
    catn(b,&n,areq.blocks*512);cat(b,&n," 字节");out(b,0);
    n=0;cat(b,&n,"  所有者: ");cat(b,&n,areq.ownerName);cat(b,&n,"（");
    cat(b,&n,role_name(areq.ownerRole));cat(b,&n,"）  UID ");catn(b,&n,areq.ownerUid);out(b,0);
    n=0;cat(b,&n,"  权限: 所有者[");append_perms(b,&n,areq.mode&15);
    cat(b,&n,"]  其他用户[");append_perms(b,&n,(areq.mode>>4)&15);cat(b,&n,"]");
    if(areq.flags&IF_PROTECTED)cat(b,&n,"  [受系统保护]");
    out(b,0);
}
static void do_takeown(const char *name){
    if(!name || !name[0]){out("用法: takeown <文件或目录>",1);lastError=1;return;}
    int node;char np[64];
    if(resolve_at(cvol,name,cwd,&node,np)<0){err2("找不到: ",name);lastError=1;return;}
    areq.vol=cvol;areq.inode=(u32)node;areq.result=0;
    if(call(FSTAKEOVER,(u32)&areq) || areq.result<0){
        out(areq.result==-5?"取得所有权失败：需要管理员或特殊权限。":"取得所有权失败。",1);
        lastError=1;return;
    }
    out("已取得所有权，现在可以修改权限或删除该对象。",0);
}
static void do_chmod(const char *rest){
    const char *q=rest;
    char name[64],own[8],oth[8];
    if(!parse_word(&q,name,sizeof name) || !parse_word(&q,own,sizeof own) || !parse_word(&q,oth,sizeof oth)){
        out("用法: chmod <文件> <所有者权限> <其他用户权限>  (1=读 2=写 4=删除，如 7 1)",1);
        lastError=1;return;
    }
    int o=0,t=0;
    for(int k=0;own[k];k++){if(own[k]<'0'||own[k]>'7'){out("权限值应为 0-7 的数字。",1);lastError=1;return;}o=o*8+(own[k]-'0');}
    for(int k=0;oth[k];k++){if(oth[k]<'0'||oth[k]>'7'){out("权限值应为 0-7 的数字。",1);lastError=1;return;}t=t*8+(oth[k]-'0');}
    int node;char np[64];
    if(resolve_at(cvol,name,cwd,&node,np)<0){err2("找不到: ",name);lastError=1;return;}
    areq.vol=cvol;areq.inode=(u32)node;areq.mode=(u32)(o|(t<<4));areq.result=0;
    call(FSCHMOD,(u32)&areq);
    if(areq.result==-5){out("修改权限失败：需要是文件所有者或拥有特殊权限。",1);lastError=1;return;}
    if(areq.result<0){out("修改权限失败。",1);lastError=1;return;}
    out("权限已更新。",0);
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
        if(echoOn)out(line,3);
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

static void help_head(const char *s){out(s,4);}
static void help_add(char *b,int *n,u8 *cols,const char *s,int color){
    while(*s && *n<MAXB-2){b[*n]=*s++;cols[*n]=(u8)color;(*n)++;}
}
static void help_row(const char *cmd,const char *desc){
    char b[MAXB];u8 c[MAXB];int n=0,col=0;
    help_add(b,&n,c,cmd,5);
    col=dispw(cmd);
    if(col<32){while(col<32 && n<MAXB-2){b[n]=' ';c[n]=0;n++;col++;}}
    else{help_add(b,&n,c,"  ",0);col+=2;}
    int avail=termCols-32;
    int lineCol=0;
    const char *s=desc;
    while(*s){
        int l,cp=utf_cp(s,&l),cw=cp_cells(cp);
        if(lineCol+cw>avail && lineCol>0){
            push_raw(b,n,0,c);
            n=0;lineCol=0;
            while(lineCol<32 && n<MAXB-2){b[n]=' ';c[n]=0;n++;lineCol++;}
        }
        for(int i=0;i<l && n<MAXB-2;i++){b[n]=s[i];c[n]=0;n++;}
        s+=l;lineCol+=cw;
    }
    push_raw(b,n,0,c);
}
static void do_help(void){
    help_head("=== Statky 终端指令帮助（不区分大小写）===");
    help_head("[系统与窗口]");
    help_row("/help, help","显示本帮助：全部指令与中文说明");
    help_row("ver","查看系统与终端版本");
    help_row("date","显示当前日期和时间");
    help_row("cls","清空屏幕");
    help_row("dns <host>","Resolve a DNS A record via NetSvc");
    help_row("store","打开软件商店");
    help_row("gpu","查看显卡、显存与 3D 合成状态");
    help_row("tasklist","列出正在运行的应用和内存占用");
    help_row("exit","关闭终端");
    help_row("pause","脚本暂停，等待按键继续");
    help_head("[文件与目录]");
    help_row("dir [路径], ls","列出目录内容");
    help_row("cd <路径>","切换目录，支持 .. 返回上级");
    help_row("type <文件>, cat","显示文本文件内容");
    help_row("mkdir <目录>, md","新建文件夹");
    help_row("touch <文件>","新建空文件");
    help_row("del <路径>, rm","删除文件或空目录");
    help_row("stat <路径>","查看大小、所有者与权限");
    help_row("chmod <路径> <所有者> <其他>","修改权限位：1 读  2 写  4 删除（可相加）");
    help_row("takeown <路径>","管理员/特殊权限取得所有权");
    help_head("[账户与权限]");
    help_row("whoami","显示当前账户与角色");
    help_row("users","列出全部账户与角色");
    help_row("login <账户> [密码]","切换登录账户");
    help_row("logout","注销并切到只读来宾账户");
    help_row("useradd <账户> <密码> [角色]","新建账户（需管理员）");
    help_row("角色","user 普通用户 / admin 管理员 / system 特殊权限 / guest 来宾");
    help_row("userdel <账户>","删除账户（需管理员）");
    help_row("passwd <新密码>","修改自己的密码");
    help_row("passwd <旧密码> <新密码>","校验旧密码后修改");
    help_row("passwd <账户> <新密码>","管理员重置他人密码");
    help_head("[磁盘、程序与脚本]");
    help_row("c:, d:","切换到系统盘或 个人盘根目录");
    help_row("run <程序>, start","启动应用，可省略 .exe 后缀（如 run bench）");
    help_row("程序名.exe","直接运行当前目录或 /System/Apps 下的程序");
    help_row("msgbox <文本>","弹出消息框；可加 /error 显示错误样式");
    help_row("脚本.cmd/.sh/.bat","直接运行脚本");
    help_row("echo 文本","输出文本；echo off/on 开关回显");
    help_row("set 名称=值","设置变量，用 %名称% 引用");
    help_row("if ...","if exist 文件 指令 / if 值1==值2 指令，支持 not");
    help_row("for %%x in (列表) do 指令","逐项循环执行");
    help_row("goto 标签","跳转到 :标签（仅脚本）");
    help_row("rem 文本","注释，不执行");
    help_row("@指令","脚本中静默该行命令");
    out("示例：/help   dir D:\\   login Guest   滚轮上翻可查看历史",8);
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

    char tok[64];int tn=0;
    const char *p=cmd;
    while(*p && *p!=' ' && *p!='\t' && tn<63)tok[tn++]=*p++;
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
    if(!scmp(tok,"help") || !scmp(tok,"/help")){do_help();return 0;}
    if(!scmp(tok,"msgbox") || !scmp(tok,"dialog")){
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
    if(!scmp(tok,"cls") || !scmp(tok,"clear")){scrN=0;scrScroll=0;return 0;}
    if(!scmp(tok,"ver") || !scmp(tok,"version")){out("Statky OS 0.6  [版本 0.6.0]   终端 0.6  (x86-64 内核 / 多账户权限)",0);return 0;}
    if(!scmp(tok,"whoami")){
        AccountInfo info;
        for(unsigned k=0;k<sizeof info;k++)((u8*)&info)[k]=0;
        int role=call(WHOAMI,(u32)&info);
        char b[80];int n=0;
        cat(b,&n,info.name);
        cat(b,&n,"  [");cat(b,&n,role_name(role>=0?(unsigned)role:0));cat(b,&n,"]");
        out(b,0);
        return 0;
    }
    if(!scmp(tok,"users")){
        static AccountList list;
        call(USERS,(u32)&list);
        char b[120];
        for(int i=0;i<MAXACCT;i++){
            AccountInfo *a=&list.item[i];
            if(!a->name[0])continue;
            int n=0;
            cat(b,&n,"  ");cat(b,&n,a->name);
            for(int k=slen(a->name);k<18;k++)cat(b,&n," ");
            cat(b,&n,role_name(a->role));
            if(a->flags&ACCT_BUILTIN)cat(b,&n,"  [内置]");
            if(a->flags&ACCT_DISABLED)cat(b,&n,"  [已禁用]");
            out(b,0);
        }
        return 0;
    }
    if(!scmp(tok,"gpu")){
        call(QUERY,(u32)&st);
        char b[140];int n=0;
        cat(b,&n,"GPU: ");cat(b,&n,st.gpuName[0]?st.gpuName:"未检测到");
        out(b,0);
        n=0;cat(b,&n,"  供应商: ");cathex(b,&n,st.gpuVendor,4);
        cat(b,&n,"  设备: ");cathex(b,&n,st.gpuDevice,4);
        cat(b,&n,"  显存: ");catn(b,&n,st.gpuVramKB);cat(b,&n," KiB");
        out(b,0);
        n=0;cat(b,&n,"  2D 加速: ");cat(b,&n,st.gpuAccel?"可用 (FIFO 更新)":"软件帧缓冲");
        cat(b,&n,"  当前模式: ");catn(b,&n,st.screenW);cat(b,&n,"x");catn(b,&n,st.screenH);
        out(b,0);
        n=0;cat(b,&n,"  3D 引擎 (SVGA3D): ");
        if(st.gpu3dCap&1){
            cat(b,&n,"硬件支持");
            cat(b,&n,(st.gpu3dCap&2)?"（SVGA_CAP_3D + GB Objects）":"（仅 SVGA_CAP_3D）");
            cat(b,&n,(st.gpu3dCap&4)?"，已启用":"，驱动未启用");
        }else cat(b,&n,"不可用");
        out(b,0);
        n=0;cat(b,&n,"  合成后端: ");
        cat(b,&n,(st.gpu3dCap&4)?"GPU 3D（SVGA3D GB 表面 + 屏幕目标）":"软件合成（2D FIFO）");
        out(b,0);
        return 0;
    }
    if(!scmp(tok,"login")){
        if(inApi){out("login 只能在交互式终端中使用。",1);lastError=1;return 1;}
        char nm[16],pw[ACCT_MAX_PASS];
        nm[0]=pw[0]=0;
        const char *q=rest;
        if(!parse_word(&q,nm,sizeof nm)){out("用法: login <账户> [密码]",1);lastError=1;return 1;}
        parse_word(&q,pw,sizeof pw);
        AccountReq r;acct_zero(&r);
        for(int k=0;k<15 && nm[k];k++)r.name[k]=nm[k];
        for(int k=0;k<ACCT_MAX_PASS-1 && pw[k];k++)r.password[k]=pw[k];
        call(AUTH,(u32)&r);
        if(r.result<0){
            out(r.result==-3?"登录失败次数过多，请稍后再试。":"用户名或密码错误。",1);
            lastError=1;return 1;
        }
        call(QUERY,(u32)&st);
        {char b[80];int n=0;cat(b,&n,"登录成功: ");cat(b,&n,r.name);cat(b,&n," (");cat(b,&n,role_name((unsigned)r.result));cat(b,&n,")");out(b,0);}
        return 0;
    }
    if(!scmp(tok,"logout")){
        if(inApi){out("logout 只能在交互式终端中使用。",1);lastError=1;return 1;}
        // Drop to the unprivileged Guest account: no password, no write access.
        AccountReq r;acct_zero(&r);
        for(int k=0;k<5;k++)r.name[k]="Guest"[k];
        call(AUTH,(u32)&r);
        if(r.result<0){out("无法注销到来宾账户。",1);lastError=1;return 1;}
        call(QUERY,(u32)&st);
        out("已注销到来宾 (Guest) 账户，系统盘与个人盘均为只读。",0);
        return 0;
    }
    if(!scmp(tok,"useradd")){
        if(inApi){out("useradd 只能在交互式终端中使用。",1);lastError=1;return 1;}
        char nm[16],pw[ACCT_MAX_PASS],rl[16];
        nm[0]=pw[0]=rl[0]=0;
        const char *q=rest;
        if(!parse_word(&q,nm,sizeof nm)){out("用法: useradd <账户> <密码> [system|admin|user|guest]",1);lastError=1;return 1;}
        parse_word(&q,pw,sizeof pw);
        parse_word(&q,rl,sizeof rl);
        AccountReq r;acct_zero(&r);
        for(int k=0;k<15 && nm[k];k++)r.name[k]=nm[k];
        for(int k=0;k<ACCT_MAX_PASS-1 && pw[k];k++)r.password[k]=pw[k];
        r.role=ROLE_USER;
        if(!scmp(rl,"system") || !scmp(rl,"special"))r.role=ROLE_SYSTEM;
        else if(!scmp(rl,"admin"))r.role=ROLE_ADMIN;
        else if(!scmp(rl,"guest"))r.role=ROLE_GUEST;
        call(USERADD,(u32)&r);
        if(r.result<0){
            out(r.result==-2?"账户表已满，无法再创建。":"创建失败：需要管理员权限，或名称重复 / 无效。",1);
            lastError=1;return 1;
        }
        {char b[80];int n=0;cat(b,&n,"已创建账户: ");cat(b,&n,nm);cat(b,&n," (");cat(b,&n,role_name(r.role));cat(b,&n,")");out(b,0);}
        return 0;
    }
    if(!scmp(tok,"userdel")){
        if(inApi){out("userdel 只能在交互式终端中使用。",1);lastError=1;return 1;}
        char nm[16];nm[0]=0;
        const char *q=rest;
        if(!parse_word(&q,nm,sizeof nm)){out("用法: userdel <账户>",1);lastError=1;return 1;}
        AccountReq r;acct_zero(&r);
        for(int k=0;k<15 && nm[k];k++)r.name[k]=nm[k];
        call(USERDEL,(u32)&r);
        if(r.result<0){
            out("删除失败：需要管理员权限，且不能删除内置账户、当前登录账户或最后一个管理员。",1);
            lastError=1;return 1;
        }
        out("账户已删除。",0);
        return 0;
    }
    if(!scmp(tok,"passwd")){
        if(inApi){out("passwd 只能在交互式终端中使用。",1);lastError=1;return 1;}
        char a1[ACCT_MAX_PASS],a2[ACCT_MAX_PASS];
        a1[0]=a2[0]=0;
        const char *q=rest;
        if(!parse_word(&q,a1,sizeof a1)){out("用法: passwd <新密码>  |  passwd <旧密码> <新密码>  |  passwd <账户> <新密码>",1);lastError=1;return 1;}
        parse_word(&q,a2,sizeof a2);
        AccountReq r;acct_zero(&r);
        r.role=ROLE_ADMIN;
        if(!a2[0]){
            for(int k=0;k<ACCT_MAX_PASS-1 && a1[k];k++)r.password[k]=a1[k];
        }else{
            static AccountList list;
            call(USERS,(u32)&list);
            int isAcct=0;
            for(int i=0;i<MAXACCT;i++)if(list.item[i].name[0] && scmp(list.item[i].name,a1)==0){isAcct=1;break;}
            if(isAcct){
                for(int k=0;k<15 && a1[k];k++)r.name[k]=a1[k];
                for(int k=0;k<ACCT_MAX_PASS-1 && a2[k];k++)r.password[k]=a2[k];
            }else{
                for(int k=0;k<ACCT_MAX_PASS-1 && a1[k];k++)r.old[k]=a1[k];
                for(int k=0;k<ACCT_MAX_PASS-1 && a2[k];k++)r.password[k]=a2[k];
            }
        }
        call(PASSWD,(u32)&r);
        if(r.result<0){out("修改失败：需要管理员权限，或旧密码不正确。",1);lastError=1;return 1;}
        out("密码已更新。",0);
        return 0;
    }
    if(!scmp(tok,"dns")){
        NetReq q={0};
        if(!*rest || slen(rest)>=28){out("dns <host> (1-27 characters)",1);return lastError=1;}
        q.op=NET_OP_DNS;copyb(q.text,rest,slen(rest)+1);
        if(call(NETREQ,(u32)&q)){out("Network service unavailable",1);return lastError=1;}
        for(int i=0;i<600;i++){
            int status=(int)call(NETPOLL,(u32)&q);
            if(status<0)break;
            if(status==1){
                if(q.result!=1){out("DNS lookup failed",1);return lastError=1;}
                char address[32];int n=0;
                for(int shift=24;shift>=0;shift-=8){
                    if(n)cat(address,&n,".");
                    catn(address,&n,(q.value>>shift)&255);
                }
                out(address,0);return lastError=0;
            }
            call(WAIT,0);
        }
        out("DNS timeout",1);return lastError=1;
    }
    if(!scmp(tok,"store")){return run_program("/System/Apps/Store.stx","")?0:1;}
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
    if(!scmp(tok,"touch")){do_touch(rest);return lastError;}
    if(!scmp(tok,"stat")){do_stat(rest);return lastError;}
    if(!scmp(tok,"takeown")){do_takeown(rest);return lastError;}
    if(!scmp(tok,"chmod")){do_chmod(rest);return lastError;}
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
    if(endsWith(tok,".stx") || endsWith(tok,".elf") || endsWith(tok,".exe")){run_program(tok,rest);return lastError;}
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
// Classic terminal: 80x20 monospace cell grid, dark title/tab strip and
// colored prompt. Text is drawn from the Consolas+Noto mono atlas, one glyph
// per fixed 10x20 cell (ASCII 1 cell, CJK 2 cells), never proportional layout.
static void disp_path(char *out,const char *p){
    int n=0;
    while(*p && n<100){
        if(*p=='/' && p[1]==0){p++;continue;}
        out[n++]=(*p=='/')?'\\':*p;p++;
    }
    out[n]=0;
}
static void build_prompt_parts(char *user,int *un,char *rest,int *rn){
    *un=0;*rn=0;
    if(st.sessionName[0]){cat(user,un,st.sessionName);cat(user,un,"@");}
    char dp[100];disp_path(dp,cwd);
    char full[256];int fn=0;
    cat(full,&fn,cvol?"D:":"C:");cat(full,&fn,dp);
    if(dispw(user)+dispw(full)+2>42){cat(rest,rn,"...> ");}
    else{cat(rest,rn,full);cat(rest,rn,"> ");}
}
static void prompt_text(char *p,int *n){
    char u[80],q[120];int un=0,rn=0;
    build_prompt_parts(u,&un,q,&rn);
    *n=0;cat(p,n,u);cat(p,n,q);
}
static int last_gt(const char *s){
    int g=-1;
    for(int i=0;s[i];i++)if(s[i]=='>')g=i;
    return g;
}
// ---- monospace glyph renderer (build/fontmono.bin) ------------------------
static int mono_index(int cp){
    int lo=0,hi=*(const int*)fontmono;
    const u16 *keys=(const u16*)(fontmono+4);
    while(lo<hi){
        int mid=(lo+hi)/2;
        if(keys[mid]==cp)return mid;
        if(keys[mid]<cp)lo=mid+1;else hi=mid;
    }
    return -1;
}
static void mono_glyph(int x,int y,int cp,u32 color,int clipW){
    int idx=mono_index(cp);
    if(idx<0){
        if(cp>=128 && cjk_find((unsigned)cp)>=0)cjk_draw(x+2,y+2,(unsigned)cp,1,color);
        return;
    }
    int count=*(const int*)fontmono;
    const u8 *p=fontmono+4+count*2+idx*(1+18*22/2);
    p++; // skip advance
    for(int j=0;j<22;j++){
        for(int i=0;i<18;i+=2){
            int a=*p++;
            int hi=(a>>4)*17,lo=(a&15)*17;
            if(hi && i<clipW)blend(x+i,y+j,color,hi);
            if(lo && i+1<clipW)blend(x+i+1,y+j,color,lo);
        }
    }
}
static int mono_text(int x,int y,const char *s,u32 color){
    while(*s){
        int l,cp=utf_cp(s,&l);
        int cw=cp_cells(cp)*CELL_W;
        if(cp!=' ')mono_glyph(x,y-1,cp,color,cw);
        x+=cw;s+=l;
    }
    return x;
}
static u32 palette(int k){
    switch(k){
        case 1:return 0xff6b6b; // error red
        case 3:return 0xf2f2f2; // echo white
        case 4:return 0x56d4dd; // heading cyan
        case 5:return 0xffd479; // command yellow
        case 6:return 0x3fb950; // prompt user green
        case 7:return 0x58a6ff; // path blue
        case 8:return 0x8b949e; // dim
        default:return 0xcccccc; // output light gray
    }
}
static void draw_line(int x,int y,const char *s,const u8 *cols,int kind){
    const char *start=s;
    int cx=x;
    while(*s){
        int l,cp=utf_cp(s,&l);
        int cw=cp_cells(cp)*CELL_W;
        if(cp!=' '){
            int c=cols?cols[s-start]:0;
            mono_glyph(cx,y-1,cp,palette(c?c:kind),cw);
        }
        cx+=cw;s+=l;
    }
}
static void push_echo(const char *cmd){
    char u[80],q[120],b[MAXB];u8 c[MAXB];int un=0,rn=0,n=0;
    build_prompt_parts(u,&un,q,&rn);
    help_add(b,&n,c,u,6);
    int g=last_gt(q);
    if(g<0){help_add(b,&n,c,q,7);}
    else{
        char pre[120];int k=0;
        for(int i=0;i<g && k<119;i++)pre[k++]=q[i];
        pre[k]=0;
        help_add(b,&n,c,pre,7);
        help_add(b,&n,c,q+g,3);
    }
    help_add(b,&n,c,cmd,3);
    push_raw(b,n,0,c);
}
static int draw_prompt(int x,int y){
    char u[80],q[120];int un=0,rn=0;
    build_prompt_parts(u,&un,q,&rn);
    x=mono_text(x,y,u,0x3fb950);
    int g=last_gt(q);
    if(g<0){return mono_text(x,y,q,0x58a6ff);}
    char pre[120];int k=0;
    for(int i=0;i<g && k<119;i++)pre[k++]=q[i];
    pre[k]=0;
    x=mono_text(x,y,pre,0x58a6ff);
    return mono_text(x,y,q+g,0xd0d0d0);
}
static void prompt_line(void){}
static void submit(void){
    input[inputN]=0;
    char cmd[MAXB];copyb(cmd,input,inputN+1);
    inputN=0;input[0]=0;
    if(!cmd[0]){prompt_line();return;}
    push_echo(cmd);
    runLine(cmd);
    if(exitReq){exitReq=0;out("会话继续运行。",0);}
    prompt_line();
}
#define TABH UI_TITLE_H
#define PADX 16
#define PADY 10
#define TT_W 136
#define TT_GAP 4
#define TT_X0 6
#define TTMENU_W 190
#define TTMENU_H 82
#define TTMENU_ITEM 36
static int tabMenu;
static int tt_left(int i){return TT_X0+i*(TT_W+TT_GAP);}
static void tab_menu_rect(int *x,int *y){
    int mx=tt_left(ttN)+32;
    if(mx+TTMENU_W>AW-6)mx=AW-TTMENU_W-6;
    if(mx<6)mx=6;
    *x=mx;*y=TABH+6;
}
static void tab_sess_init(TermTab *nt){
    u8 *b=(u8*)nt;for(unsigned i=0;i<sizeof *nt;i++)b[i]=0;
    T=nt;cwd[0]='/';cwd[1]=0;
}
static void tab_banner(void){
    out("Statky 终端 0.6",0);
    out("版权所有 (C) Statky OS。保留所有权利。",0);
    out_line("",0);
    prompt_line();
}
static void tab_new(void){
    if(ttN>=MAX_TTABS)return;
    int idx=ttN++;
    tab_sess_init(&termTabs[idx]);
    ttActive=idx;T=&termTabs[idx];tabMenu=0;
    tab_banner();
}
static void tab_close(int idx){
    if(ttN<=1 || idx<0 || idx>=ttN)return;
    for(int i=idx;i<ttN-1;i++)termTabs[i]=termTabs[i+1];
    ttN--;
    if(ttActive>idx)ttActive--;
    if(ttActive>=ttN)ttActive=ttN-1;
    T=&termTabs[ttActive];
    tabMenu=0;
}
static void term_click(int x,int y){
    if(tabMenu){
        int mx,my;tab_menu_rect(&mx,&my);
        if(x>=mx && x<mx+TTMENU_W && y>=my && y<my+TTMENU_H){
            int k=(y-(my+5))/TTMENU_ITEM;
            if(k==0)tab_new();
            else if(k==1 && ttN>1)tab_close(ttActive);
            tabMenu=0;return;
        }
        tabMenu=0;return;
    }
    if(y>=0 && y<TABH){
        for(int i=0;i<ttN;i++){
            int tx=tt_left(i);
            if(x>=tx && x<tx+TT_W){
                if(ttN>1 && x>=tx+TT_W-28){tab_close(i);return;}
                ttActive=i;T=&termTabs[ttActive];tabMenu=0;return;
            }
        }
        int px=tt_left(ttN);
        if(x>=px && x<px+28){tab_new();return;}
        if(x>=px+32 && x<px+60){tabMenu=!tabMenu;return;}
    }
}
static int hist_rows(void){
    int top=TABH+PADY;
    int maxLines=(AH-top-8)/LINE_H;if(maxLines<2)maxLines=2;
    return maxLines-1;
}
static void paint_term_icon(int x,int y,u32 fg,u32 bg){
    // Rounded terminal prompt: a crisp framed ">_" glyph that stays legible
    // against both the active and inactive tab surfaces.
    box(x,y,20,20,5,fg);
    box(x+1,y+1,18,18,4,bg);
    for(int j=0;j<12;j++)dot(x+5+j/2,y+5+j,fg);
    for(int j=0;j<12;j++)dot(x+5+j/2,y+15-j,fg);
    box(x+11,y+13,5,2,1,fg);
}
static void paint_tab_button(int x,int menu,u32 fg){
    // Borderless flat icons: no hover/background plate, just the glyph centred
    // on the tab strip's optical midline (TABH/2).
    int cy=TABH/2;
    if(menu){
        int on=tabMenu?0xf2f2f2:fg;
        box(x+8,cy-5,12,2,1,on);
        box(x+8,cy,12,2,1,on);
        box(x+8,cy+5,12,2,1,on);
    }else{
        int on=0xe6e6e6;
        box(x+8,cy,12,2,1,on);
        box(x+13,cy-5,2,12,1,on);
    }
}
static void paint_tabs(void){
    box(0,0,AW,TABH,0,0x161616);
    for(int i=0;i<ttN;i++){
        int tx=tt_left(i),act=i==ttActive;
        int ty=6,th=TABH-ty;
        if(act){
            box(tx,ty,TT_W,th,8,0x252526);
            box(tx,TABH-10,TT_W,10,0,0x252526);
        }
        u32 fg=act?0xf2f2f2:0x9aa0a6;
        u32 bg=act?0x252526:0x161616;
        paint_term_icon(tx+10,(TABH-20)/2,fg,bg);
        char tb[24];int bn=0;cat(tb,&bn,"终端 ");catn(tb,&bn,i+1);
        label(tx+38,16,tb,fg,0);
        if(ttN>1){
            int cx=tx+TT_W-18,cy=TABH/2;
            for(int j=-3;j<=3;j++){dot(cx+j,cy+j,0x9aa0a6);dot(cx+j,cy-j,0x9aa0a6);}
        }
    }
    int px=tt_left(ttN);
    paint_tab_button(px,0,0xd4d4d4);
    paint_tab_button(px+32,1,0xd4d4d4);
    box(0,TABH,AW,1,0,0x2b2b2b);
    // Same caption glyph geometry as the standard DWM title bar.
    caption_controls(AW,TABH/2,0xd4d4d4);
}
static void paint_tab_menu(void){
    if(!tabMenu)return;
    int mx,my;tab_menu_rect(&mx,&my);
    box(mx-1,my-1,TTMENU_W+2,TTMENU_H+2,11,0x3a3a3a);
    box(mx,my,TTMENU_W,TTMENU_H,10,0x2b2b2b);
    for(int k=0;k<2;k++){
        int iy=my+5+k*TTMENU_ITEM;
        int dis=(k==1 && ttN<=1);
        if(k==0){
            box(mx+14,iy+14,12,2,1,0xc8c8c8);
            box(mx+19,iy+9,2,12,1,0xc8c8c8);
        }else{
            for(int j=0;j<7;j++){
                dot(mx+15+j,iy+15+j,dis?0x6e6e6e:0xc8c8c8);
                dot(mx+21-j,iy+15+j,dis?0x6e6e6e:0xc8c8c8);
            }
        }
        label(mx+36,iy+7,k==0?"新建标签页":"关闭当前标签页",dis?0x6e6e6e:0xf2f2f2,0);
    }
}
static void paint(void){
    box(0,0,AW,AH,0,0x0c0c0c);
    paint_tabs();

    // Console: fills the current client width; rows follow the window height.
    int top=TABH+PADY;
    int maxLines=(AH-top-8)/LINE_H;if(maxLines<2)maxLines=2;
    int histVis=maxLines-1;
    int last=scrN-1-scrScroll;if(last>=scrN)last=scrN-1;
    int first=last-histVis+1;if(first<0)first=0;
    int y=top;
    for(int i=first;i<=last && y+LINE_H<=AH-6;i++){
        draw_line(PADX,y,scr[i],scrCol[i],scrKind[i]);
        y+=LINE_H;
    }
    int ex=draw_prompt(PADX,y);
    ex=mono_text(ex,y,input,0xf2f2f2);
    if((st.uptime/25)%2==0)box(ex,y+2,8,18,0,0xf2f2f2);
    if(scrN>histVis){
        int trackH=AH-top-6;
        int thumbH=trackH*(histVis+1)/(scrN+1);if(thumbH<24)thumbH=24;
        if(thumbH>trackH)thumbH=trackH;
        int maxScroll=scrN-histVis;if(maxScroll<1)maxScroll=1;
        int ty=top+(trackH-thumbH)*(maxScroll-scrScroll)/maxScroll;
        box(AW-10,top,5,trackH,2,0x1f1f1f);
        box(AW-10,ty,5,thumbH,2,0x5a6572);
    }
    paint_tab_menu();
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
    inApi=1;
    runLine(apiCmd);
    inApi=0;
    capBuf=0;
    apiOut[capN]=0;
    call(TERMPUT,(u32)apiOut);
    call(TERMDONE,0);
}

static void term_cursor_sync(void){
    CursorZone z[12];int n=0;
    if(tabMenu){
        int mx,my;tab_menu_rect(&mx,&my);
        for(int k=0;k<2;k++){
            z[n].x=mx+4;z[n].y=my+4+k*TTMENU_ITEM;z[n].w=TTMENU_W-8;z[n].h=TTMENU_ITEM-2;z[n].role=CF_LINK;n++;
        }
    }
    for(int i=0;i<ttN && n<11;i++){
        z[n].x=tt_left(i);z[n].y=0;z[n].w=TT_W;z[n].h=TABH;z[n].role=CF_LINK;n++;
    }
    int px=tt_left(ttN);
    if(n<11){z[n].x=px;z[n].y=TABH/2-13;z[n].w=28;z[n].h=26;z[n].role=CF_LINK;n++;}
    if(n<11){z[n].x=px+32;z[n].y=TABH/2-13;z[n].w=28;z[n].h=26;z[n].role=CF_LINK;n++;}
    if(n<12){z[n].x=0;z[n].y=TABH;z[n].w=AW;z[n].h=AH-TABH;z[n].role=CF_TEXT;n++;}
    cursor_map(z,n,0);
}
static void term_layout(void){
    target(surface,AW,AH);
    termCols=(AW-2*PADX-8)/CELL_W;
    if(termCols<8)termCols=8;
}
void app(void){
    term_layout();
    static WinStyle style={STYLE_FUSED,0x202020,0};
    call(STYLE,(u32)&style);
    call(QUERY,(u32)&st);
    ttN=1;ttActive=0;T=&termTabs[0];tabMenu=0;
    tab_sess_init(T);
    tab_banner();
    unsigned lastDrag=0;
    for(;;){
        if(client_sync(&AW,&AH))term_layout();
        call(QUERY,(u32)&st);
        unsigned e;
        while((e=call(EVENT,0))){
            if(e&RESIZED){if(client_sync(&AW,&AH))term_layout();continue;}
            if(e&WHEEL){
                int hr=hist_rows();
                if(e&WHEEL_UP){if(scrScroll<scrN-hr)scrScroll++;}
                else{if(scrScroll>0)scrScroll--;}
                continue;
            }
            if(e&CLICK){term_click((int)(e&4095),(int)((e>>12)&4095));continue;}
            // Plain key codes arrive as POST events (slot 10 uses no flags).
            int c=(int)(e&0xffff);
            if(c==10 || c==13){submit();continue;}
            if(c==8 || c==127){if(inputN>0){do{inputN--;}while(inputN>0 && (((u8)input[inputN]&0xC0)==0x80));}input[inputN]=0;continue;}
            if(c==27){if(tabMenu)tabMenu=0;continue;}
            if(c>=32 && c<=255 && inputN<MAXB-2){
                char pb[180];int pn=0;prompt_text(pb,&pn);
                if(dispw(pb)+dispw(input)+1<=termCols){input[inputN++]=(char)c;input[inputN]=0;}
            }
        }
        ConsoleChunk chunk;
        while((int)call(CONSOLE_READ,(u32)&chunk)>0)out(chunk.text,0);
        api_serve();
        paint();
        call(COMMIT,(u32)surface);
        term_cursor_sync();
        unsigned drag=(unsigned)(tt_left(ttN)+68);
        if(drag!=lastDrag){lastDrag=drag;style.dragFrom=drag;call(STYLE,(u32)&style);}
        call(WAIT,0);
    }
}
