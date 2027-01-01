#pragma once
// Shared mouse-pointer configuration and StatFS helpers.  Used by the
// compositor (Prism) and Settings; both processes hold the FILES capability.
#define CCFG_PATH "/CursorConfig.txt"
static FsReq cc_req;

static int cc_low(int c){return (c>='A'&&c<='Z')?c+32:c;}
static int cc_ieq(const char *a,const char *b){
    while(*a && *b){if(cc_low((u8)*a)!=cc_low((u8)*b))return 0;a++;b++;}
    return *a==*b;
}
static int cc_ends(const char *s,const char *t){
    int n=0,m=0;while(s[n])n++;while(t[m])m++;
    if(n<m)return 0;
    for(int i=0;i<m;i++)if(cc_low((u8)s[n-m+i])!=cc_low((u8)t[i]))return 0;
    return 1;
}
static int cc_find_child(u32 parent,const char *name,u32 *outInode,u8 *outType,u32 *outSize){
    cc_req.vol=0;cc_req.parent=parent;cc_req.count=0;cc_req.result=0;
    if(call(FSTABLE,(u32)&cc_req) || cc_req.result<0)return -1;
    for(unsigned i=0;i<cc_req.count;i++){
        if(cc_ieq(cc_req.entries[i].name,name)){
            if(outInode)*outInode=cc_req.entries[i].inode;
            if(outType)*outType=cc_req.entries[i].type;
            if(outSize)*outSize=cc_req.entries[i].size;
            return 0;
        }
    }
    return -1;
}
// Resolve an absolute path on the system volume.  Returns the inode of the
// final component; the root directory is inode 0.
static int cc_lookup(const char *path,u32 *outInode,u8 *outType,u32 *outSize){
    u32 cur=0;u8 typ=FS_DIR;u32 sz=0;
    const char *p=path;
    while(*p=='/')p++;
    if(!*p){
        if(outInode)*outInode=0;if(outType)*outType=FS_DIR;if(outSize)*outSize=0;
        return 0;
    }
    while(*p){
        char part[28];int n=0;
        while(*p && *p!='/' && n<27)part[n++]=*p++;
        part[n]=0;
        while(*p=='/')p++;
        if(!n)continue;
        if(cc_find_child(cur,part,&cur,&typ,&sz)<0)return -1;
        if(*p && typ!=FS_DIR)return -1;
    }
    if(outInode)*outInode=cur;if(outType)*outType=typ;if(outSize)*outSize=sz;
    return 0;
}
static int cc_read_at(u32 inode,u32 off,void *dst,u32 n){
    u8 *d=(u8*)dst;u32 done=0;
    while(done<n){
        u32 chunk=n-done;if(chunk>4096)chunk=4096;
        cc_req.vol=0;cc_req.inode=inode;cc_req.offset=off+done;
        cc_req.size=chunk;cc_req.result=0;
        if(call(FSREAD,(u32)&cc_req) || cc_req.result<0)return -1;
        u32 got=(u32)cc_req.result;if(got>chunk)got=chunk;
        if(!got)break;
        for(u32 i=0;i<got;i++)d[done+i]=cc_req.data[i];
        done+=got;
        if(got<chunk)break;
    }
    return (int)done;
}
static int cc_read_all(const char *path,void *dst,u32 max,u32 *outLen){
    u32 inode=0,sz=0;u8 typ=0;
    if(cc_lookup(path,&inode,&typ,&sz)<0 || typ!=FS_FILE)return -1;
    if(sz>max)sz=max;
    int got=cc_read_at(inode,0,dst,sz);
    if(got<0)return -1;
    if(outLen)*outLen=(u32)got;
    return 0;
}
static int cc_write_all(const char *path,const void *src,u32 n){
    if(n>4096)n=4096;
    u32 inode=0,sz=0;u8 typ=0;
    if(cc_lookup(path,&inode,&typ,&sz)<0 || typ!=FS_FILE){
        char parent[64];int slash=-1;
        for(int i=0;path[i];i++)if(path[i]=='/')slash=i;
        if(slash<=0)return -1;
        for(int i=0;i<slash && i<63;i++)parent[i]=path[i];
        parent[slash]=0;
        u32 pin=0;u8 ptyp=0;
        if(cc_lookup(parent,&pin,&ptyp,&sz)<0)return -10;
        if(ptyp!=FS_DIR)return -11;
        cc_req.vol=0;cc_req.parent=pin;cc_req.type=FS_FILE;cc_req.result=0;
        const char *name=path+slash+1;int k=0;
        while(name[k] && k<27){cc_req.name[k]=name[k];k++;}
        cc_req.name[k]=0;
        if(call(FSMKDIR,(u32)&cc_req))return -12;
        if(cc_req.result<0)return -13;
        if(cc_lookup(path,&inode,&typ,&sz)<0)return -14;
    }
    cc_req.vol=0;cc_req.inode=inode;cc_req.offset=0;cc_req.size=n;cc_req.result=0;
    const u8 *s=(const u8*)src;
    for(u32 i=0;i<n;i++)cc_req.data[i]=s[i];
    if(call(FSWRITE,(u32)&cc_req))return -15;
    if(cc_req.result<0)return -20+(int)cc_req.result;
    return 0;
}
// config.txt: line 1 = pointer folder (absolute path or "default"),
// line 2 = display size in pixels (32/48/64).
static int cc_read_config(char *path,int max,int *size){
    char buf[128];u32 n=0;
    if(cc_read_all(CCFG_PATH,buf,sizeof(buf)-1,&n)<0 || !n)return -1;
    buf[n]=0;
    int i=0,j=0;
    while(buf[i] && buf[i]!='\r' && buf[i]!='\n'){
        if(buf[i]!=' ' && j<max-1)path[j++]=buf[i];
        i++;
    }
    path[j]=0;
    while(buf[i] && buf[i]!='\n')i++;
    if(buf[i]=='\n')i++;
    int v=0;
    while(buf[i]>='0' && buf[i]<='9'){v=v*10+(buf[i]-'0');i++;}
    if(v!=32 && v!=48 && v!=64)v=48;
    if(size)*size=v;
    return 0;
}
static int cc_write_config(const char *path,int size){
    char buf[128];int n=0;
    if(!path || !path[0])path="default";
    for(int i=0;path[i] && n<110;i++)buf[n++]=path[i];
    buf[n++]='\n';
    if(size!=32 && size!=64)size=48;
    buf[n++]=(char)('0'+size/10);
    buf[n++]=(char)('0'+size%10);
    buf[n++]='\n';
    return cc_write_all(CCFG_PATH,buf,(u32)n);
}
// Last path component, used as the visible theme name.
static void cc_leaf(const char *path,char *out,int max){
    int n=0;while(path[n])n++;
    while(n>1 && path[n-1]=='/')n--;
    int s=n;while(s>0 && path[s-1]!='/')s--;
    int k=0;
    for(int i=s;i<n && k<max-1;i++)out[k++]=path[i];
    out[k]=0;
}
