#include "ui.h"
#include "cursorcfg.h"
#include "filedlg.h"
// Settings 0.6. Sidebar + title bar are one chrome surface; content pages live
// on a rounded panel, each with its own heading row and back arrow.
static Stats st;
static u32 surface[WIN_MAX_PIXELS];
static int nav,page;
static int AW=SW,AH=SH,OW=492;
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
static const unsigned modes[4][2]={{800,600},{1024,768},{1152,720},{1280,720}};
static const char *ratios[4]={"4:3","4:3","16:10","16:9"};
static int mode_ok(int j){int lim=st.gpuMaxW&&st.gpuMaxH;return !lim||(modes[j][0]<=st.gpuMaxW&&modes[j][1]<=st.gpuMaxH);}
#define CHROME 0xf3f5fa
#define BG     0xfbfcfe
#define CARD   0xffffff
#define EDGE   0xdde4ef
#define TRACK  0xdfe5ee
#define OX     206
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
        int gi=glyph(&s);
        if(last_glyph_cp>=128 && cjk_find((unsigned)last_glyph_cp)>=0){x+=cjk_adv(size);continue;}
        const u8 *p=start+gi*(1+w*h/2);
        x+=*p;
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
static char ptrPath[64]="default";
static int ptrSize=48;
static char ptrThemes[12][28];
static int ptrThemeN,ptrMsgTone,ptrPage,ptrTest,ptrBusy;
static char ptrMsg[96];
static const char *const ptrRoleNames[CF_ROLES]={
    "箭头","帮助","后台工作","忙碌","十字","文本","手写","禁止",
    "垂直调整","水平调整","对角调整 1","对角调整 2","移动","交替选择",
    "链接选择","位置选择","用户账户"
};
static void paint(void);
static void settings_cursor_sync(void);
static void ptr_name(char *out,int max){
    if(!ptrPath[0] || cc_ieq(ptrPath,"default")){
        int n=0;const char *s="默认指针（内置箭头）";while(s[n] && n<max-1){out[n]=s[n];n++;}out[n]=0;
        return;
    }
    char leaf[40];cc_leaf(ptrPath,leaf,sizeof leaf);
    if(cc_ieq(leaf,"PandaTomato")){
        int n=0;const char *s="胖达tomato（动态指针）";while(s[n] && n<max-1){out[n]=s[n];n++;}out[n]=0;
        return;
    }
    int n=0;while(leaf[n] && n<max-1){out[n]=leaf[n];n++;}out[n]=0;
}
static void ptr_refresh(void){
    if(cc_read_config(ptrPath,sizeof ptrPath,&ptrSize)<0){put(ptrPath,0,"default");ptrSize=48;}
    if(!ptrPath[0])put(ptrPath,0,"default");
    ptrThemeN=0;
    u32 din=0,ds=0;u8 dt=0;
    if(cc_lookup("/System/Cursors",&din,&dt,&ds)>=0 && dt==FS_DIR){
        cc_req.vol=0;cc_req.parent=din;cc_req.count=0;cc_req.result=0;
        if(!call(FSTABLE,(u32)&cc_req) && cc_req.result>=0){
            for(unsigned i=0;i<cc_req.count && ptrThemeN<12;i++){
                FsEntry *e=&cc_req.entries[i];
                if(e->type!=FS_DIR || cc_ieq(e->name,"here"))continue;
                int k=0;while(e->name[k] && k<27){ptrThemes[ptrThemeN][k]=e->name[k];k++;}
                ptrThemes[ptrThemeN][k]=0;ptrThemeN++;
            }
        }
    }
    int pages=(1+ptrThemeN+4)/5;if(pages<1)pages=1;
    if(ptrPage>=pages)ptrPage=pages-1;if(ptrPage<0)ptrPage=0;
}
static int ptr_apply(const char *path){
    int n=0;
    if(!path || !path[0] || cc_ieq(path,"default")){
        const char *ds="default";while(ds[n]){ptrPath[n]=ds[n];n++;}ptrPath[n]=0;
    }else{while(path[n] && n<63){ptrPath[n]=path[n];n++;}ptrPath[n]=0;}
    int rc=cc_write_config(ptrPath,ptrSize);
    if(rc<0){
        int k=put(ptrMsg,0,"保存失败，代码 ");putnum(ptrMsg,k,(unsigned)(-rc),"");
        ptrMsgTone=1;
    }else{
        put(ptrMsg,0,"已应用指针主题，桌面立即生效。");ptrMsgTone=0;
    }
    ptr_refresh();
    return rc;
}
static void cursor_page(void){
    heading("鼠标指针",0);
    int tbx=OX+OW-124,tby=20,tbw=124,tbh=28;
    box(tbx,tby,tbw,tbh,8,0xeaf2ff);
    box(tbx+1,tby+1,tbw-2,tbh-2,7,0xf5f9ff);
    {
        const char *bt="指针角色测试";
        label(tbx+(tbw-mtext(bt,0))/2,tby+7,bt,BLUE,0);
    }
    panel(OX,46,OW,62);
    lib_icon(OX+18,46+18+OY,IL_MOUSE,28,INK);
    lab(OX+58,54,"当前指针主题",DIM,0);
    char name[48];ptr_name(name,sizeof name);
    lab(OX+58,75,name,INK,1);
    char szs[16];int sn=putnum(szs,0,(unsigned)ptrSize," px");
    lab(OX+OW-20-mtext(szs,0),62,szs,BLUE,0);
    (void)sn;
    lab(OX+4,120,"指针主题",DIM,0);
    int total=1+ptrThemeN,pages=(total+4)/5;if(pages<1)pages=1;
    if(ptrPage>=pages)ptrPage=pages-1;if(ptrPage<0)ptrPage=0;
    if(pages>1){
        char pg[16];int pn=putnum(pg,0,(unsigned)(ptrPage+1)," / ");putnum(pg,pn,(unsigned)pages,"");
        lab(OX+OW-224,124,pg,DIM,0);
        box(OX+OW-162,116+OY,70,26,8,0xeef2f8);
        lab(OX+OW-152,122,"上一页",ptrPage>0?INK:0xaab3c2,0);
        box(OX+OW-86,116+OY,70,26,8,0xeef2f8);
        lab(OX+OW-76,122,"下一页",ptrPage+1<pages?INK:0xaab3c2,0);
    }
    int base=ptrPage*5,rows=total-base;if(rows>5)rows=5;if(rows<0)rows=0;
    for(int i=0;i<rows;i++){
        int idx=base+i,y=140+i*36;
        char rn[48];
        int sel;
        if(idx==0){put(rn,0,"默认指针（内置箭头）");sel=(!ptrPath[0]||cc_ieq(ptrPath,"default"));}
        else{
            char leaf[40];char tp[64];
            const char *tn=ptrThemes[idx-1];
            if(cc_ieq(tn,"PandaTomato"))put(rn,0,"胖达tomato（动态指针）");
            else put(rn,0,tn);
            put(tp,0,"/System/Cursors/");put(tp,slen(tp),tn);
            cc_leaf(ptrPath,leaf,sizeof leaf);
            sel=cc_ieq(leaf,tn) || cc_ieq(ptrPath,tp);
        }
        box(OX,y+OY,OW,32,9,sel?BLUE:EDGE);
        box(OX+1,y+OY+1,OW-2,30,8,sel?0xeaf2ff:CARD);
        lab(OX+16,y+7,rn,sel?BLUE:INK,0);
        if(sel)lab(OX+OW-18-mtext("当前",0),y+7,"当前",BLUE,0);
    }
    // Windows cursor packages ship an .inf that maps all 17 cursor roles.
    int by=326;
    box(OX,by+OY,OW,36,9,0xeaf2ff);
    box(OX+1,by+OY+1,OW-2,34,8,0xf5f9ff);
    {
        const char *bt="安装 Windows 指针包（.inf）";
        int bw=mtext(bt,0);
        lab(OX+(OW-bw)/2,by+9,bt,BLUE,0);
    }
    lab(OX+4,378,"指针大小",DIM,0);
    {
        const int vals[3]={32,48,64};
        const char *labels[3]={"小 32","中 48","大 64"};
        int bw=68,bx0=OX+OW-3*bw-2*5;
        for(int k=0;k<3;k++){
            int bx=bx0+k*(bw+5),on=ptrSize==vals[k];
            box(bx,370+OY,bw,30,8,on?BLUE:0xeef2f8);
            int tw=mtext(labels[k],0);
            lab(bx+(bw-tw)/2,377,labels[k],on?WHITE:INK,0);
        }
    }
    if(ptrMsg[0])lab(OX+4,404,ptrMsg,ptrMsgTone?0xc32943:0x0f7b0f,0);
    else lab(OX+4,404,"选择 右键安装.inf / install.inf，安装全部 17 个指针角色。",DIM,0);
}
static void ptr_test_page(void){
    heading("指针角色测试",1);
    panel(OX,46,OW,334);
    int cols=3,tw=(OW-24-2*8)/3,th=42;
    for(int i=0;i<CF_ROLES;i++){
        int col=i%cols,row=i/cols;
        int x=OX+12+col*(tw+8),y=58+row*(th+6);
        box(x,y+OY,tw,th,9,EDGE);
        box(x+1,y+1+OY,tw-2,th-2,8,CARD);
        lab(x+12,y+11,ptrRoleNames[i],INK,0);
    }
    lab(OX+4,352,"悬停任一卡片即可预览对应指针；已安装的指针包会使用全部 17 个角色。",DIM,0);
}
// ---- Windows cursor pack installer (.inf) --------------------------------
static const char *const impCanon[17]={
    "arrow","help","working","busy","cross","text","handwriting","unavailable",
    "vert","horz","dgn1","dgn2","move","alternate","link","loc","person"
};
// Every role in the Windows 17-slot scheme maps to a compositor role.
static char impInf[8192],impRaw[1024],impExp[1024];
static char impScheme[64],impFiles[17][32],impSrc[17][128];
static unsigned char impFound[17];
static int impFileN;
static int imp_find_ci(const char *h,const char *nd){
    for(int i=0;h[i];i++){
        int j=0;while(nd[j] && cc_low((u8)h[i+j])==cc_low((u8)nd[j]))j++;
        if(!nd[j])return i;
    }
    return -1;
}
static int imp_get_string(const char *key,char *out,int max){
    int s=imp_find_ci(impInf,"[strings]");if(s<0)return 0;
    const char *p=impInf+s;
    while(*p && *p!='\n')p++;if(*p=='\n')p++;
    while(*p){
        const char *e=p;while(*e && *e!='\r' && *e!='\n')e++;
        const char *q=p;while(q<e && (*q==' '||*q=='\t'))q++;
        if(q<e && *q=='[')break;
        char kb[40];int kn=0;
        while(q<e && *q!='=' && *q!=' ' && *q!='\t' && kn<39)kb[kn++]=*q++;
        kb[kn]=0;
        while(q<e && (*q==' '||*q=='\t'))q++;
        if(kn && q<e && *q=='='){
            q++;while(q<e && (*q==' '||*q=='\t'))q++;
            if(cc_ieq(kb,key)){
                int n=0;
                if(q<e && *q=='"'){
                    q++;while(q<e && *q!='"' && n<max-1)out[n++]=*q++;
                }else{
                    const char *z=e;while(z>q && (z[-1]==' '||z[-1]=='\t'))z--;
                    while(q<z && n<max-1)out[n++]=*q++;
                }
                out[n]=0;return 1;
            }
        }
        p=e;while(*p=='\r'||*p=='\n')p++;
    }
    return 0;
}
static void imp_expand(const char *in,char *out,int max){
    int n=0,i=0;
    while(in[i] && n<max-1){
        if(in[i]=='%'){
            int j=i+1;
            while(in[j] && in[j]!='%' && in[j]!=' ' && j-i<28)j++;
            if(in[j]=='%'){
                char key[32];int kl=j-i-1;if(kl>30)kl=30;
                for(int k=0;k<kl;k++)key[k]=in[i+1+k];key[kl]=0;
                char val[96];
                if(kl && imp_get_string(key,val,sizeof val)){
                    for(int k=0;val[k] && n<max-1;k++)out[n++]=val[k];
                    i=j+1;continue;
                }
                for(int k=i;k<=j && n<max-1;k++)out[n++]=in[k];
                i=j+1;continue;
            }
        }
        out[n++]=in[i++];
    }
    out[n]=0;
}
static int imp_basename(const char *p,char *out,int max){
    int start=0,last=0;
    for(int i=0;p[i];i++){
        if(p[i]=='\\'||p[i]=='/'){start=i+1;last=start;}
    }
    int n=0;
    for(int i=start;p[i] && p[i]!='"';i++){
        if(p[i]=='\r'||p[i]=='\n')break;
        if(n<max-1)out[n++]=p[i];
    }
    while(n>0 && (out[n-1]==' '||out[n-1]=='\t'))n--;
    out[n]=0;(void)last;
    return n;
}
static int imp_parse_inf(void){
    impScheme[0]=0;impFileN=0;
    for(int i=0;i<17;i++)impFiles[i][0]=0;
    int s=imp_find_ci(impInf,"Control Panel\\Cursors\\Schemes");
    if(s<0)return -1;
    const char *p=impInf+s;
    while(*p && *p!='"')p++;if(!*p)return -1;p++;
    while(*p && *p!='"')p++;if(!*p)return -1;p++;
    int n=0;while(*p && *p!='"' && n<95)impRaw[n++]=*p++;impRaw[n]=0;
    imp_expand(impRaw,impScheme,sizeof impScheme);
    // Past the closing quote of the scheme name.  A Cursors\Schemes AddReg
    // line has an (often empty) type field between the name and the data:
    //   HKCU,"Control Panel\Cursors\Schemes","%SCHEME_NAME%",,"%10%\...\"
    // Skip that empty field, then read the quoted cursor list.
    while(*p && *p!='"')p++;if(!*p)return -1;p++;
    while(*p && (*p==' '||*p=='\t'||*p==','))p++;
    n=0;
    if(*p=='"'){
        p++;
        while(*p && *p!='"' && n<(int)sizeof(impRaw)-1)impRaw[n++]=*p++;
    }else{
        while(*p && *p!='\r' && *p!='\n' && n<(int)sizeof(impRaw)-1)impRaw[n++]=*p++;
    }
    impRaw[n]=0;
    imp_expand(impRaw,impExp,sizeof impExp);
    int start=0;
    for(int i=0;;i++){
        if(impExp[i]==',' || !impExp[i]){
            int a=start,b=i;
            while(a<b && (impExp[a]==' '||impExp[a]=='\t'))a++;
            while(b>a && (impExp[b-1]==' '||impExp[b-1]=='\t'))b--;
            if(impFileN<17){
                char tok[96];int tn=0;
                for(int k=a;k<b && tn<95;k++)tok[tn++]=impExp[k];tok[tn]=0;
                imp_basename(tok,impFiles[impFileN],sizeof impFiles[impFileN]);
                impFileN++;
            }
            if(!impExp[i])break;
            start=i+1;
        }
    }
    return impFileN>0?0:-2;
}
static void imp_sanitize_folder(const char *s,char *out,int max){
    int n=0,lim=max<25?max-1:24;
    while(*s && n<lim){
        unsigned char c=(unsigned char)*s++;
        if(c==' '||c=='\t'||c=='/'||c=='\\'||c==':'||c<' ')c='_';
        if(n==0 && c=='.')c='_';
        out[n++]=(char)c;
    }
    if(n>0){
        int k=n-1,cont=0;
        while(k>=0 && (((unsigned char)out[k])&0xc0)==0x80 && cont<3){k--;cont++;}
        if(k>=0){
            unsigned char c=(unsigned char)out[k];
            int need=c>=0xf0?4:c>=0xe0?3:c>=0xc0?2:1;
            if(k+need>n)n=k;
        }
    }
    if(!n){out[0]='C';out[1]='u';out[2]='r';n=3;}
    out[n]=0;
}
static void imp_dir_of(const char *file,char *out,int max){
    int slash=-1;for(int i=0;file[i];i++)if(file[i]=='/')slash=i;
    if(slash<0){out[0]=0;return;}
    if(slash==0){out[0]='/';out[1]=0;return;}
    int n=slash<max-1?slash:max-1;
    for(int i=0;i<n;i++)out[i]=file[i];out[n]=0;
}
static void imp_parent_dir(const char *dir,char *out,int max){
    int n=0;while(dir[n])n++;
    while(n>1 && dir[n-1]=='/')n--;
    int s=n;while(s>0 && dir[s-1]!='/')s--;
    if(s<=1){out[0]='/';out[1]=0;return;}
    while(s>1 && dir[s-1]=='/')s--;
    if(s>=max)s=max-1;
    for(int i=0;i<s;i++)out[i]=dir[i];out[s]=0;
}
static int imp_candidate(const char *dir,const char *name,char *out,int max){
    if(!dir || !dir[0] || !name || !name[0])return 0;
    int n=0;
    while(dir[n] && n<max-40)out[n]=dir[n],n++;
    if(n && out[n-1]!='/')out[n++]='/';
    int k=0;while(name[k] && n<max-1)out[n++]=name[k++];
    out[n]=0;
    u32 ino=0,sz=0;u8 typ=0;
    if(cc_lookup(out,&ino,&typ,&sz)>=0 && typ==FS_FILE)return 1;
    out[0]=0;return 0;
}
static int imp_scan_dirs(const char *dir,const char *name,char *out,int max){
    u32 din=0,ds=0;u8 dt=0;
    if(cc_lookup(dir,&din,&dt,&ds)<0 || dt!=FS_DIR)return 0;
    char subs[12][28];int sn=0;
    cc_req.vol=0;cc_req.parent=din;cc_req.count=0;cc_req.result=0;
    if(call(FSTABLE,(u32)&cc_req) || cc_req.result<0)return 0;
    for(unsigned i=0;i<cc_req.count && sn<12;i++){
        if(cc_req.entries[i].type!=FS_DIR)continue;
        if(cc_ieq(cc_req.entries[i].name,".") || cc_ieq(cc_req.entries[i].name,".."))continue;
        int k=0;while(cc_req.entries[i].name[k] && k<27){subs[sn][k]=cc_req.entries[i].name[k];k++;}
        subs[sn][k]=0;sn++;
    }
    for(int i=0;i<sn;i++){
        char sub[128];int n=0;
        while(dir[n] && n<100){sub[n]=dir[n];n++;}
        if(n && sub[n-1]!='/')sub[n++]='/';
        int k=0;while(subs[i][k] && n<126){sub[n++]=subs[i][k++];}sub[n]=0;
        if(imp_candidate(sub,name,out,max))return 1;
    }
    return 0;
}
static int imp_find_source(const char *infDir,const char *curLeaf,const char *name,char *out,int max){
    if(imp_candidate(infDir,name,out,max))return 1;
    char parent[128];imp_parent_dir(infDir,parent,sizeof parent);
    if(imp_candidate(parent,name,out,max))return 1;
    if(curLeaf[0]){
        char sub[128];int n=0;
        while(infDir[n] && n<90){sub[n]=infDir[n];n++;}
        if(n && sub[n-1]!='/')sub[n++]='/';
        int k=0;while(curLeaf[k] && n<125){sub[n++]=curLeaf[k++];}sub[n]=0;
        if(imp_candidate(sub,name,out,max))return 1;
        n=0;while(parent[n] && n<90){sub[n]=parent[n];n++;}
        if(n && sub[n-1]!='/')sub[n++]='/';
        k=0;while(curLeaf[k] && n<125){sub[n++]=curLeaf[k++];}sub[n]=0;
        if(imp_candidate(sub,name,out,max))return 1;
    }
    if(imp_scan_dirs(infDir,name,out,max))return 1;
    if(parent[0] && !cc_ieq(parent,"/System/Cursors") && imp_scan_dirs(parent,name,out,max))return 1;
    return 0;
}
static int imp_path_within(const char *dir,const char *file){
    int i=0;while(dir[i] && file[i] && cc_low((u8)dir[i])==cc_low((u8)file[i]))i++;
    if(dir[i])return 0;
    return file[i]==0 || file[i]=='/';
}
static int imp_clear_files(u32 din){
    for(;;){
        cc_req.vol=0;cc_req.parent=din;cc_req.count=0;cc_req.result=0;
        if(call(FSTABLE,(u32)&cc_req) || cc_req.result<0)return -1;
        u32 ino=0;int found=0;
        for(unsigned i=0;i<cc_req.count;i++)
            if(cc_req.entries[i].type==FS_FILE){ino=cc_req.entries[i].inode;found=1;break;}
        if(!found)return 0;
        cc_req.vol=0;cc_req.inode=ino;cc_req.result=0;
        if(call(FSDELETE,(u32)&cc_req) || cc_req.result<0)return -1;
    }
}
static int imp_prepare_dir(const char *base,char *outPath,int max,u32 *outIno){
    (void)max;
    for(int attempt=0;attempt<10;attempt++){
        char cand[32];int n=0;
        while(base[n] && n<23){cand[n]=base[n];n++;}
        if(attempt){
            cand[n++]='_';
            cand[n++]=(char)('0'+attempt);
        }
        cand[n]=0;
        int pn=0;
        const char *root="/System/Cursors/";
        while(root[pn]){outPath[pn]=root[pn];pn++;}
        int k=0;while(cand[k])outPath[pn++]=cand[k++];
        outPath[pn]=0;
        u32 din=0,ds=0;u8 dt=0;
        if(cc_lookup(outPath,&din,&dt,&ds)>=0){
            if(dt!=FS_DIR)continue;
            int conflict=0;
            for(int i=0;i<17;i++){
                if(impFound[i] && imp_path_within(outPath,impSrc[i])){conflict=1;break;}
            }
            if(conflict)continue;
            if(imp_clear_files(din)<0)continue;
            *outIno=din;return 0;
        }
        u32 pin=0,ps=0;u8 pt=0;
        if(cc_lookup("/System/Cursors",&pin,&pt,&ps)<0 || pt!=FS_DIR)return -1;
        cc_req.vol=0;cc_req.parent=pin;cc_req.type=FS_DIR;cc_req.result=0;
        k=0;while(cand[k]){cc_req.name[k]=cand[k];k++;}cc_req.name[k]=0;
        if(call(FSMKDIR,(u32)&cc_req) || cc_req.result<0)continue;
        if(cc_lookup(outPath,&din,&dt,&ds)<0 || dt!=FS_DIR)continue;
        *outIno=din;return 0;
    }
    return -1;
}
static int imp_copy_role(const char *srcPath,u32 dstDir,const char *dstName){
    u32 sin=0,ssz=0;u8 styp=0;
    if(cc_lookup(srcPath,&sin,&styp,&ssz)<0 || styp!=FS_FILE)return -1;
    u32 old=0,osz=0;u8 otyp=0;
    if(cc_find_child(dstDir,dstName,&old,&otyp,&osz)>=0 && otyp==FS_FILE){
        cc_req.vol=0;cc_req.inode=old;cc_req.result=0;
        if(call(FSDELETE,(u32)&cc_req) || cc_req.result<0)return -2;
    }
    cc_req.vol=0;cc_req.parent=dstDir;cc_req.type=FS_FILE;cc_req.result=0;
    int k=0;while(dstName[k] && k<27){cc_req.name[k]=dstName[k];k++;}cc_req.name[k]=0;
    if(call(FSMKDIR,(u32)&cc_req) || cc_req.result<0)return -3;
    u32 din=0,dsz=0;u8 dtyp=0;
    if(cc_find_child(dstDir,dstName,&din,&dtyp,&dsz)<0 || dtyp!=FS_FILE)return -4;
    u32 off=0;
    while(off<ssz){
        u32 chunk=ssz-off;if(chunk>4096)chunk=4096;
        int got=cc_read_at(sin,off,cc_req.data,chunk);
        if(got<=0)return -5;
        cc_req.vol=0;cc_req.inode=din;cc_req.offset=off;cc_req.size=(u32)got;cc_req.result=0;
        if(call(FSWRITE,(u32)&cc_req) || cc_req.result<0)return -6;
        off+=(u32)got;
    }
    return 0;
}
static void ptr_install_inf(const char *infPath){
    u32 len=0;
    if(cc_read_all(infPath,impInf,sizeof(impInf)-1,&len)<0){
        put(ptrMsg,0,"无法读取 INF 文件。");ptrMsgTone=1;return;
    }
    impInf[len]=0;
    if(imp_parse_inf()<0 || !impScheme[0]){
        put(ptrMsg,0,"不是有效的 Windows 鼠标方案 INF（未找到 Scheme.Reg）。");ptrMsgTone=1;return;
    }
    char infDir[128],curLeaf[32]="";
    imp_dir_of(infPath,infDir,sizeof infDir);
    char cd[96];
    if(imp_get_string("CUR_DIR",cd,sizeof cd)){
        char ex[128];imp_expand(cd,ex,sizeof ex);
        imp_basename(ex,curLeaf,sizeof curLeaf);
    }
    int found=0,declared=0;
    for(int i=0;i<17;i++){
        impFound[i]=0;impSrc[i][0]=0;
        if(!impFiles[i][0])continue;
        declared++;
        if(imp_find_source(infDir,curLeaf,impFiles[i],impSrc[i],sizeof impSrc[i])){
            impFound[i]=1;found++;
        }
    }
    if(!found){
        put(ptrMsg,0,"安装失败：INF 同目录下没有找到对应的 .cur/.ani 文件。");ptrMsgTone=1;return;
    }
    // The package already lives in a theme folder under /System/Cursors (the
    // preloaded sample or a previous install).  Its files are already usable
    // by role name, so apply it in place instead of making a second copy.
    int reuse=imp_path_within("/System/Cursors",infDir);
    if(reuse){
        for(int i=0;i<17;i++)
            if(impFiles[i][0] && (!impFound[i] || !imp_path_within(infDir,impSrc[i]))){reuse=0;break;}
    }
    if(reuse){
        if(ptr_apply(infDir)<0)return;
        char b[96];
        if(found==17){int n=put(b,0,"已应用现有主题 ");n=put(b,n,impScheme);put(b,n,"：全部 17 个角色，未重复复制");}
        else{int n=put(b,0,"已应用现有主题 ");n=put(b,n,impScheme);n=put(b,n,"：");n=putnum(b,n,(unsigned)found,"/17 个角色可用");}
        put(ptrMsg,0,b);ptrMsgTone=0;
        return;
    }
    ptrBusy=1;settings_cursor_sync();
    char folder[32],dirPath[64];u32 din=0;
    imp_sanitize_folder(impScheme,folder,sizeof folder);
    if(imp_prepare_dir(folder,dirPath,sizeof dirPath,&din)<0){
        ptrBusy=0;settings_cursor_sync();
        put(ptrMsg,0,"安装失败：无法创建 /System/Cursors 主题目录。");ptrMsgTone=1;return;
    }
    int copied=0,missing=0;
    for(int i=0;i<17;i++){
        if(!impFiles[i][0])continue;
        if(!impFound[i]){missing++;continue;}
        char dst[32];int n=0;
        const char *cn=impCanon[i];while(cn[n]){dst[n]=cn[n];n++;}
        const char *ext=cc_ends(impFiles[i],".ani")?".ani":".cur";
        for(int k=0;ext[k];k++)dst[n++]=ext[k];
        dst[n]=0;
        if(imp_copy_role(impSrc[i],din,dst)==0)copied++;else missing++;
    }
    ptrBusy=0;settings_cursor_sync();
    if(!copied){
        ptr_refresh();
        put(ptrMsg,0,"安装失败：没有成功复制任何指针文件。");ptrMsgTone=1;return;
    }
    if(ptr_apply(dirPath)<0)return;
    if(missing || (declared && copied<17)){
        char b[96];int n=put(b,0,"已安装 ");n=putnum(b,n,(unsigned)copied,"/17 个指针角色，");n=putnum(b,n,(unsigned)missing," 项缺失");
        b[n]=0;put(ptrMsg,0,b);ptrMsgTone=1;
    }else{
        char b[96];int n=put(b,0,"已安装并应用 ");n=put(b,n,impScheme);put(b,n,"：全部 17 个角色");
        put(ptrMsg,0,b);ptrMsgTone=0;
    }
}
static void ptr_choose_file(void){
    char full[128];
    paint();
    call(COMMIT,(u32)surface);
    target(surface,AW,AH);
    int r=file_dialog(surface,PICK_ANY,0,full,sizeof full);
    target(surface,AW,AH);
    if(r!=0){put(ptrMsg,0,"已取消安装。");ptrMsgTone=0;return;}
    if(cc_ends(full,".inf")){ptr_install_inf(full);return;}
    int slash=-1;
    for(int i=0;full[i];i++)if(full[i]=='/')slash=i;
    if(slash<=0){put(ptrMsg,0,"请选择包里的 .inf 安装文件，或整个指针文件夹里的 .cur/.ani。");ptrMsgTone=1;return;}
    char dir[64];int n=0;
    for(int i=0;i<slash && n<63;i++)dir[n++]=full[i];
    dir[n]=0;
    // A Windows package often keeps a duplicate set in a "here" subfolder;
    // use the folder the user picked directly so its files are found.
    ptr_apply(dir);
    put(ptrMsg,0,"已应用指针文件夹；安装整套建议选择包内的 .inf。");ptrMsgTone=0;
}
static void cursor_click(int x,int y){
    if(ptrTest){
        if(hit(x,y,200,16,40,34))ptrTest=0;
        return;
    }
    if(hit(x,y,OX+OW-124,20,124,28)){ptrTest=1;return;}
    int total=1+ptrThemeN,pages=(total+4)/5;if(pages<1)pages=1;
    if(pages>1){
        if(hit(x,y,OX+OW-162,116+OY,70,26)){
            if(ptrPage>0)ptrPage--;
            return;
        }
        if(hit(x,y,OX+OW-86,116+OY,70,26)){
            if(ptrPage+1<pages)ptrPage++;
            return;
        }
    }
    if(hit(x,y,OX,326+OY,OW,36)){ptr_choose_file();return;}
    {
        const int vals[3]={32,48,64};
        int bw=68,bx0=OX+OW-3*bw-2*5;
        for(int k=0;k<3;k++){
            int bx=bx0+k*(bw+5);
            if(hit(x,y,bx,370+OY,bw,30)){
                if(ptrSize!=vals[k]){
                    ptrSize=vals[k];
                    if(cc_write_config(ptrPath,ptrSize)<0){put(ptrMsg,0,"无法保存指针大小。");ptrMsgTone=1;}
                    else{put(ptrMsg,0,"指针大小已更新。");ptrMsgTone=0;}
                }
                return;
            }
        }
    }
    int base=ptrPage*5,rows=total-base;if(rows>5)rows=5;if(rows<0)rows=0;
    for(int i=0;i<rows;i++){
        int idx=base+i,ry=140+i*36+OY;
        if(hit(x,y,OX,ry,OW,32)){
            if(idx==0)ptr_apply("default");
            else{
                char tp[64];put(tp,0,"/System/Cursors/");put(tp,slen(tp),ptrThemes[idx-1]);
                ptr_apply(tp);
            }
            return;
        }
    }
}
static void sidebar(void){
    const int ys[]={24,72,120,168,216,264};
    const int ids[]={IL_SETTINGS,IL_MONITOR,IL_HDD,IL_INFO,IL_LOCK,IL_MOUSE};
    const char *items[]={"系统","显示","存储","关于","账户","鼠标"};
    for(int i=0;i<6;i++){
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
        int sup=mode_ok(j);
        panel(OX+246,y,246,62);
        if(cur){box(OX+247,y+1+OY,244,60,11,0xe7efff);box(OX+247,y+12+OY,3,36,1,BLUE);}
        else if(!sup){box(OX+247,y+1+OY,244,60,11,0xf2f4f8);}
        char r[24];res_text(r,modes[j][0],modes[j][1]);
        lab(OX+266,y+10,r,cur?BLUE:(sup?INK:0x9aa2b1),1);
        lab(OX+266,y+34,ratios[j],DIM,0);
        if(cur)lab(OX+438,y+22,"当前",BLUE,0);
        else if(!sup)lab(OX+420,y+22,"不支持",0x9aa2b1,0);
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
        int W=UDW,H=UDH,mx=(AW-W)/2,my=(AH-H)/2;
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
        int W=372,H=180,mx=(AW-W)/2,my=(AH-H)/2;
        if(hit(x,y,mx+W-24-96,my+H-50,96,34)){submit_del();return;}
        if(hit(x,y,mx+W-24-96-8-96,my+H-50,96,34)){udlg=0;return;}
    }
}
static void draw_udlg(void){
    if(udlg==1){
        int W=UDW,H=UDH,mx=(AW-W)/2,my=(AH-H)/2;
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
        int W=372,H=180,mx=(AW-W)/2,my=(AH-H)/2;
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
// Publish the cursor-role hit map for whatever screen Settings is showing.
// Later zones win, so page controls are appended after the sidebar.
static CursorZone scz[CURSOR_ZONE_MAX];
static unsigned sczn;
static void zadd(int x,int y,int w,int h,unsigned role){
    if(sczn>=CURSOR_ZONE_MAX)return;
    CursorZone *z=&scz[sczn++];
    z->x=x;z->y=y;z->w=w;z->h=h;z->role=role;
}
static void settings_cursor_sync(void){
    sczn=0;
    unsigned ov=ptrBusy?(unsigned)(CF_BUSY+1):0u;
    if(udlg==1){
        int W=UDW,H=UDH,mx=(AW-W)/2,my=(AH-H)/2;
        zadd(mx+24,my+84,360,34,CF_TEXT);
        zadd(mx+24,my+148,360,34,CF_TEXT);
        for(int i=0;i<4;i++)
            zadd(mx+24+i*86,my+210,82,30,
                 (i==2 && st.sessionRole<ROLE_SYSTEM)?CF_UNAVAIL:CF_LINK);
        zadd(mx+24,my+248,360,24,CF_HELP);
        zadd(mx+W-24-96-8-96,my+274,96,34,CF_LINK);
        zadd(mx+W-24-96,my+274,96,34,CF_LINK);
        cursor_map(scz,sczn,ov);
        return;
    }
    if(udlg==2){
        int W=372,H=180,mx=(AW-W)/2,my=(AH-H)/2;
        zadd(mx+24,my+60,W-48,54,CF_HELP);
        zadd(mx+W-24-96-8-96,my+H-50,96,34,CF_LINK);
        zadd(mx+W-24-96,my+H-50,96,34,CF_LINK);
        cursor_map(scz,sczn,ov);
        return;
    }
    const int ys[]={24,72,120,168,216,264};
    for(int i=0;i<6;i++)zadd(10,ys[i],164,38,CF_LINK);
    if(nav==5 && ptrTest){
        zadd(200,16,40,34,CF_LINK);
        int cols=3,tw=(OW-24-2*8)/3,th=42;
        for(int i=0;i<CF_ROLES;i++){
            int col=i%cols,row=i/cols;
            zadd(OX+12+col*(tw+8),58+row*(th+6)+OY,tw,th,(unsigned)i);
        }
        zadd(OX,348,OW,26,CF_HELP);
    }else if(nav==5){
        zadd(OX+OW-124,20,124,28,CF_LINK);
        int total=1+ptrThemeN,pages=(total+4)/5;if(pages<1)pages=1;
        if(pages>1){
            zadd(OX+OW-162,116+OY,70,26,ptrPage>0?CF_LINK:CF_UNAVAIL);
            zadd(OX+OW-86,116+OY,70,26,ptrPage+1<pages?CF_LINK:CF_UNAVAIL);
        }
        int base=ptrPage*5,rows=total-base;if(rows>5)rows=5;if(rows<0)rows=0;
        for(int i=0;i<rows;i++)zadd(OX,140+i*36+OY,OW,32,CF_LINK);
        zadd(OX,326+OY,OW,36,CF_LINK);
        const int bw=68,bx0=OX+OW-3*bw-2*5;
        for(int k=0;k<3;k++)zadd(bx0+k*(bw+5),370+OY,bw,30,CF_LINK);
        zadd(OX,400,OW,24,CF_HELP);
    }else if(nav==0 && page==0){
        for(int k=0;k<5;k++)zadd(OX,46+k*72+OY,OW,62,CF_LINK);
    }else if(nav==2 || nav==3){
        // 存储 / 关于是只读信息页：内容区没有可交互控件，保持箭头指针。
    }else{
        // 子页面的返回箭头（存储、关于的侧栏入口当前不响应内容区点击）。
        zadd(200,16,40,34,CF_LINK);
        if(nav==4){
            call(USERS,(u32)&ulist);
            int k=0;
            for(int i=0;i<MAXACCT;i++){
                AccountInfo *a=&ulist.item[i];
                if(!a->name[0])continue;
                int ry=78+k*38+OY;
                if(user_deletable(a))zadd(OX+OW-72,ry+2,72,30,CF_LINK);
                else zadd(OX+OW-72,ry+2,72,30,CF_UNAVAIL);
                k++;
            }
            int can=st.sessionRole>=ROLE_ADMIN;
            zadd(OX,378+OY,OW,30,can?CF_LINK:CF_UNAVAIL);
            zadd(OX,410,OW,24,CF_HELP);
        }else if(page==1 || nav==1){
            for(int k=0;k<4;k++)
                zadd(OX+246,106+OY+k*74,246,62,(st.gpuResize&&mode_ok(k))?CF_LINK:CF_UNAVAIL);
        }
    }
    cursor_map(scz,sczn,ov);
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
    for(int y=0;y<AH;y++){
        u32 *row=surface+y*AW;
        if(dx){
            for(int x=AW-1;x>=182+dx;x--)row[x]=row[x-dx];
            for(int x=182;x<182+dx;x++)row[x]=BG;
        }
        if(e<256){
            for(int x=182;x<AW;x++)row[x]=mix(BG,row[x],e);
        }
    }
    if(e>=256)switchAt=0;
}
static void paint(void){
    // Fused chrome: the sidebar colour continues into the title bar drawn by
    // Prism, and the content panel is one rounded sheet below it.
    box(0,0,AW,AH,0,CHROME);
    box(182,0,AW-182,AH,14,BG);
    sidebar();
    if(nav==0 && page==0)system_page();
    else if(nav==1 || page==1)display_page();
    else if(nav==2 || page==4)storage_page();
    else if(nav==3 || page==5)about_page();
    else if(nav==4 || page==6)accounts_page();
    else if(nav==5){if(ptrTest)ptr_test_page();else cursor_page();}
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
    OW=AW-228;
    target(surface,AW,AH);
    call(STYLE,(u32)&style);
    nav=0;page=0;ptr_refresh();
    settings_cursor_sync();
    for(;;){
        if(client_sync(&AW,&AH)){OW=AW-228;target(surface,AW,AH);}
        call(QUERY,(u32)&st);
        unsigned e;
        while((e=call(EVENT,0))){
            if(e&RESIZED){if(client_sync(&AW,&AH)){OW=AW-228;target(surface,AW,AH);}continue;}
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
                else if(hit(x,y,10,264,164,38))go(5,0);
                continue;
            }
            if(nav>0 && nav!=1 && nav!=4 && nav!=5)continue;
            if(nav==5){cursor_click(x,y);continue;}
            if(page>0 || nav==1 || nav==4){
                if(hit(x,y,200,16,40,34))go(0,0);
                else if(nav==4)accounts_click(x,y);
                else if((page==1 || nav==1) && st.gpuResize){
                    for(int k=0;k<4;k++) if(hit(x,y,OX+246,106+OY+k*74,246,62) && mode_ok(k)){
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
        settings_cursor_sync();
        if(!switchAt)call(WAIT,0);
    }
}
