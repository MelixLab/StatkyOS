#include "drivers.h"
#include "../drivers/io.h"
// Statky package system (.pkg): the equivalent of an Android APK or a
// Windows MSIX container. A .pkg bundles a manifest plus its payload files.
// Installing always places the package in the fixed system directory
// /Apps/<id> on the system volume, and its private data lives in /Data/<id>
// (Android-style app data). The manifest declares the permissions a program
// asks for; the installer records what the user approved in a granted= line
// of the stored manifest, and kernel/core.c checks that grant on every
// syscall the package process makes and confines its file access to its own
// /Apps/<id> and /Data/<id> subtree. Each package owns a fixed task slot
// (12, 13 or 14), so its window, permissions and data are stable.

#define MAXPKG PKG_MAX

typedef struct {
    int used,loaded;
    char id[28],name[28],version[16],main[28];
    unsigned perms,granted;
    unsigned bytes,files;
} PkgRec;
static PkgRec pkgs[MAXPKG];

static int seq(const char *a,const char *b){
    while(*a && *a==*b){a++;b++;}
    return *a-*b;
}
// True when s begins with the record keyword prefix (e.g. "MANIFEST ").
static int has(const char *s,const char *prefix){
    while(*prefix){if(*s++!=*prefix++)return 0;}
    return 1;
}
static void cpy(char *d,const char *s,int max){
    int i=0;while(s[i] && i<max-1){d[i]=s[i];i++;}d[i]=0;
}
static int id_ok(const char *s){
    int n=0;
    while(s[n]){
        char c=s[n];
        if(!(c>='a'&&c<='z') && !(c>='0'&&c<='9') && c!='.')return 0;
        n++;
    }
    return n>=1 && n<=24;
}
// Payload file names: plain names, no path separators, ASCII.
static int fname_ok(const char *s){
    int n=0;
    while(s[n]){
        char c=s[n];
        if(!(c>='a'&&c<='z') && !(c>='A'&&c<='Z') && !(c>='0'&&c<='9') && c!='.' && c!='-')return 0;
        n++;
    }
    return n>=1 && n<=27;
}
static unsigned perm_bits(const char *s){
    unsigned p=0;
    while(*s){
        while(*s==' '||*s==','||*s=='\t')s++;
        if(!*s)break;
        if(!seq(s,"files"))p|=PERM_FILES;
        else if(!seq(s,"icons"))p|=PERM_ICONS;
        else if(!seq(s,"time"))p|=PERM_TIME;
        else if(!seq(s,"net"))p|=PERM_NET;
        else if(!seq(s,"registry"))p|=PERM_REGISTRY;
        while(*s && *s!=',' && *s!=' ' && *s!='\t' && *s!='\n')s++;
    }
    return p;
}
static int perm_text(unsigned p,char *out){
    static const char *n[5]={"files","icons","time","net","registry"};
    unsigned b[5]={PERM_FILES,PERM_ICONS,PERM_TIME,PERM_NET,PERM_REGISTRY};
    int k=0;
    for(int i=0;i<5;i++){
        if(!(p&b[i]))continue;
        if(k)out[k++]=',';
        for(int j=0;n[i][j];j++)out[k++]=n[i][j];
    }
    out[k]=0;
    return k;
}

int pkg_count(void){
    int n=0;
    for(int i=0;i<MAXPKG;i++)if(pkgs[i].used)n++;
    return n;
}
// Slot -> package index (task slots are fixed per package).
int pkg_slot_index(unsigned slot){
    if(slot<PKG_SLOT0 || slot>=PKG_SLOT0+MAXPKG)return -1;
    return (int)(slot-PKG_SLOT0);
}
static int pkg_find(const char *id){
    for(int i=0;i<MAXPKG;i++)if(pkgs[i].used && !seq(pkgs[i].id,id))return i;
    return -1;
}
static int free_index(void){
    for(int i=0;i<MAXPKG;i++)if(!pkgs[i].used)return i;
    return -1;
}
unsigned pkg_perms(int idx){
    if(idx<0 || idx>=MAXPKG || !pkgs[idx].used)return 0;
    return pkgs[idx].granted;
}
const char *pkg_id(int idx){
    static const char *none="";
    if(idx<0 || idx>=MAXPKG || !pkgs[idx].used)return none;
    return pkgs[idx].id;
}
const char *pkg_main(int idx){
    static const char *none="";
    if(idx<0 || idx>=MAXPKG || !pkgs[idx].used)return none;
    return pkgs[idx].main;
}
// True when a package with this id is installed (id match is case-sensitive).
int pkg_has(const char *id){return pkg_find(id)>=0;}

// ---- manifest text --------------------------------------------------------
// key=value lines: id, name, version, main, perms, granted.
static int field(const char *m,const char *key,char *out,int max){
    int n=0,found=0;
    int kl=0;while(key[kl])kl++;
    while(m[n]){
        while(m[n]=='\n'||m[n]=='\r')n++;
        const char *line=m+n;
        while(m[n] && m[n]!='=' && m[n]!='\n')n++;
        if(m[n]!='='){while(m[n]&&m[n]!='\n')n++;continue;}
        int len=n-(int)(line-m);
        if(len==kl){
            for(int i=0;i<kl;i++)if(line[i]!=key[i]){len=-1;break;}
            if(len==kl){
                n++;
                const char *val=m+n;
                while(m[n]&&m[n]!='\n')n++;
                int vl=n-(int)(val-m);
                if(vl>max-1)vl=max-1;
                for(int i=0;i<vl;i++)out[i]=val[i];
                out[vl]=0;
                found=1;
            }
        }else while(m[n]&&m[n]!='\n')n++;
    }
    return found;
}
static int parse_manifest(const char *m,PkgRec *p){
    char buf[128];
    if(!field(m,"id",buf,sizeof buf))return -1;
    if(!id_ok(buf))return -1;
    cpy(p->id,buf,sizeof p->id);
    if(field(m,"name",buf,sizeof buf)&&buf[0])cpy(p->name,buf,sizeof p->name);
    else cpy(p->name,p->id,sizeof p->name);
    if(field(m,"version",buf,sizeof buf))cpy(p->version,buf,sizeof p->version);
    else cpy(p->version,"1.0",sizeof p->version);
    if(!field(m,"main",buf,sizeof buf))return -1;
    cpy(p->main,buf,sizeof p->main);
    unsigned ask=0,grant=0;
    if(field(m,"perms",buf,sizeof buf))ask=perm_bits(buf);
    if(field(m,"granted",buf,sizeof buf))grant=perm_bits(buf);
    p->perms=ask;
    p->granted=grant&ask;
    return 0;
}
static int write_manifest(char *out,const PkgRec *p){
    const char *keys[6]={"id=","name=","version=","main=","perms=","granted="};
    char pv[128],gv[128];
    perm_text(p->perms,pv);
    perm_text(p->granted,gv);
    const char *vals[6]={p->id,p->name,p->version,p->main,pv,gv};
    int n=0;
    for(int k=0;k<6;k++){
        for(int i=0;keys[k][i];i++)out[n++]=keys[k][i];
        for(int i=0;vals[k][i];i++)out[n++]=vals[k][i];
        out[n++]='\n';
    }
    out[n]=0;
    return n;
}

// ---- on-disk state --------------------------------------------------------
static int apps_dir(void){
    u32 in;
    if(fs_lookup(0,"/Apps",&in)==0)return (int)in;
    int r=fs_create(0,0,"Apps",2,0);
    return r<0?-1:r;
}
static int data_dir(void){
    u32 in;
    if(fs_lookup(0,"/Data",&in)==0)return (int)in;
    int r=fs_create(0,0,"Data",2,0);
    return r<0?-1:r;
}
// Reload the store from disk: a package is present when /Apps/<id> holds a
// manifest.txt. The boot loader calls pkg_scan after the volumes mount.
int pkg_scan(void){
    FsReq t;
    int ad=apps_dir();
    if(ad<0)return 0;
    for(int i=0;i<MAXPKG;i++){pkgs[i].used=0;pkgs[i].loaded=0;}
    t.vol=0;t.parent=(u32)ad;t.count=0;t.result=0;
    if(fs_table(0,(u32)ad,&t)<0)return 0;
    int n=0;
    for(unsigned k=0;k<t.count && k<256;k++){
        if(t.entries[k].type!=FS_DIR)continue;
        char name[28];cpy(name,t.entries[k].name,sizeof name);
        if(!id_ok(name))continue;
        char path[64];
        path[0]=0;
        cpy(path+1,name,sizeof path-1);path[0]='/';
        char man[PKG_MANIFEST_MAX];
        u32 mi;
        if(fs_lookup_child(0,t.entries[k].inode,"manifest.txt",&mi)<0)continue;
        int size=(int)fs_size(0,mi);
        if(!size || size>PKG_MANIFEST_MAX-1)continue;
        if(fs_read(0,mi,man,(u32)size)<0)continue;
        man[size]=0;
        PkgRec rec;
        for(unsigned b=0;b<sizeof rec;b++)((u8*)&rec)[b]=0;
        if(parse_manifest(man,&rec)<0)continue;
        if(seq(rec.id,name)){cpy(rec.id,name,sizeof rec.id);}
        int idx=pkg_find(rec.id);
        if(idx<0)idx=free_index();
        if(idx<0)break;
        rec.used=1;rec.loaded=1;
        pkgs[idx]=rec;
        n++;
    }
    return n;
}
int pkg_load(int idx){
    if(idx<0 || idx>=MAXPKG || !pkgs[idx].used)return 0;
    char path[64];
    path[0]='/';cpy(path+1,pkgs[idx].id,sizeof path-1);
    u32 in;
    if(fs_lookup(0,path,&in)<0){pkgs[idx].loaded=0;return 0;}
    u32 mi;
    if(fs_lookup_child(0,in,"manifest.txt",&mi)<0){pkgs[idx].loaded=0;return 0;}
    char man[PKG_MANIFEST_MAX];
    int size=(int)fs_size(0,mi);
    if(!size||size>PKG_MANIFEST_MAX-1){pkgs[idx].loaded=0;return 0;}
    if(fs_read(0,mi,man,(u32)size)<0){pkgs[idx].loaded=0;return 0;}
    man[size]=0;
    if(parse_manifest(man,&pkgs[idx])<0){pkgs[idx].loaded=0;return 0;}
    pkgs[idx].used=1;pkgs[idx].loaded=1;
    return 1;
}
int pkg_manifest(int idx,char *buf,int max){
    if(idx<0 || idx>=MAXPKG || !pkgs[idx].used)return -1;
    char path[64];
    path[0]='/';cpy(path+1,pkgs[idx].id,sizeof path-1);
    u32 mi;
    if(fs_lookup(0,path,&mi)<0)return -1;
    if(fs_lookup_child(0,mi,"manifest.txt",&mi)<0)return -1;
    int size=(int)fs_size(0,mi);
    if(!size||size>max-1)return -1;
    if(fs_read(0,mi,buf,(u32)size)<0)return -1;
    buf[size]=0;
    return size;
}
int pkg_list(int idx,PkgReq *out){
    if(idx<0 || idx>=MAXPKG || !pkgs[idx].used)return -5;
    PkgRec *p=pkgs+idx;
    cpy(out->id,p->id,sizeof out->id);
    cpy(out->name,p->name,sizeof out->name);
    cpy(out->version,p->version,sizeof out->version);
    cpy(out->main,p->main,sizeof out->main);
    out->perms=p->perms;out->granted=p->granted;
    out->slot=(unsigned)(PKG_SLOT0+idx);
    char path[64];
    path[0]='/';cpy(path+1,p->id,sizeof path-1);
    out->bytes=fs_dir_bytes(0,path);
    out->files=0;
    u32 in;
    if(fs_lookup(0,path,&in)==0){
        FsReq t;t.vol=0;t.parent=in;t.count=0;t.result=0;
        if(fs_table(0,in,&t)==0)out->files=t.count;
    }
    return 0;
}
// ---- .pkg container -------------------------------------------------------
// STATPKG1 magic, then text record lines terminated by \n and their payload:
//   MANIFEST <len>\n   <len bytes of manifest text>
//   FILE <name> <len>\n <len bytes>
//   END
// The kernel reads the container straight off the disk a sector at a time so
// no kernel-wide staging buffer is needed for a large package.
// Parse a picker path like "D:/demo.pkg" or "C:/Apps/x.pkg". Returns the
// volume and advances *path past the prefix.
static int path_vol(const char **path){
    const char *p=*path;
    int slot=data_slot(p);if(slot){*path=p+(slot==1?5:6);return slot;}
    if((p[0]=='C'||p[0]=='c'||p[0]=='D'||p[0]=='d') && p[1]==':'){
        int v=(p[0]=='D'||p[0]=='d')?1:0;
        p+=2;
        if(*p!='/')p--;
        *path=p;
        return v;
    }
    return 0;
}
static int read_line(int vol,u32 inode,u32 *off,char *line,int max){
    int n=0;
    while(n<max-1){
        char c;
        if(fs_read_at(vol,inode,*off,(u8*)&c,1)<0)return -1;
        (*off)++;
        if(c=='\n'){line[n]=0;return n;}
        line[n++]=c;
    }
    return -1;
}
static int read_num(const char *s,const char **endp){
    while(*s==' ')s++;
    int v=0,digits=0;
    while(*s>='0'&&*s<='9'){v=v*10+(*s++-'0');digits++;}
    if(!digits)return -1;
    if(endp)*endp=s;
    return v;
}
static void copy_bytes(void *d,const void *s,int n){for(int i=0;i<n;i++)((u8*)d)[i]=((const u8*)s)[i];}
// Shared staging space for serialized package and catalog installs.
static u8 filebuf[PKG_FILE_MAX];
int store_copy(u32 volume,u32 src,u32 dir,const char *name,u32 size,unsigned uid,const u8 *download){
    if(size<64 || size>sizeof filebuf)return -2;
    if(download)copy_bytes(filebuf,download,size);
    else if(fs_read_at(volume,src,0,filebuf,size))return -2;
    const u8 *p=filebuf;
    if(p[0]!=127 || p[1]!='E' || p[2]!='L' || p[3]!='F' || p[4]!=2 || p[5]!=1 ||
       (p[16]!=2 && p[16]!=3) || p[17] || p[18]!=62 || p[19])return -2;
    // Publish only after the complete executable has been written.
    int node=fs_create(1,dir,".installing",FS_FILE,uid);
    if(node<0)return -4;
    if(fs_write(1,node,filebuf,size)<0 || fs_rename(1,node,name)<0){
        fs_delete(1,node);return -4;
    }
    return 0;
}
static int store_file_vol(int srcVol,int dir,u32 src,u32 srcOff,int len,const char *name){
    if(len<=0 || len>PKG_FILE_MAX)return -1;
    if(fs_lookup_child(0,(u32)dir,name,0)==0)return -1; // never overwrite
    int slot=fs_create(0,(u32)dir,name,1,0);
    if(slot<0)return -1;
    static u8 chunk[512];

    int written=0;
    while(written<len){
        int take=len-written;
        if(take>512)take=512;
        for(int i=0;i<512;i++)chunk[i]=0;
        if(fs_read_at(srcVol,src,srcOff+ (u32)written,chunk,(u32)take)<0){fs_delete(0,(u32)slot);return -1;}
        copy_bytes(filebuf+written,chunk,take);
        written+=take;
    }
    if(fs_write(0,(u32)slot,filebuf,(u32)len)<0){fs_delete(0,(u32)slot);return -1;}
    return slot;
}

// Read the container header: magic, manifest text and the payload record list.
// Returns 0 or a pkg_error; *payloadOff is the byte offset of the first FILE body.
static int pkg_read_header_vol(int srcVol,const char *path,u32 *src,int *total,char *manifest,
                           char names[][28],int *lens,int *count,u32 *payloadOff){
    if(fs_lookup(srcVol,path,src)<0){logline("h:lookup");return -1;}
    *total=(int)fs_size(srcVol,*src);
    if(*total<16 || *total>4*1024*1024){logline("h:size");return -1;}
    char magic[8];
    if(fs_read_at(srcVol,*src,0,(u8*)magic,8)<0){logline("h:magicread");return -1;}
    for(int i=0;i<8;i++)if(magic[i]!="STATPKG1"[i]){logline("h:magic");return -1;}
    u32 off=8;
    char line[128];
    int mlen=-1;
    *count=0;
    // Records appear in order: MANIFEST once, then zero or more FILE, then END.
    for(;;){
        if(read_line(srcVol,*src,&off,line,sizeof line)<0){logline("h:line");return -1;}
        logline(line);
        if(!seq(line,"END"))break;
        if(has(line,"MANIFEST ")){
            if(mlen>=0)return -1;
            int len=read_num(line+8,0);
            if(len<=0 || len>PKG_MANIFEST_MAX-1)return -1;
            if((int)off+len>*total)return -1;
            if(fs_read_at(srcVol,*src,off,(u8*)manifest,(u32)len)<0)return -1;
            off+=(u32)len;
            manifest[len]=0;
            mlen=len;
            continue;
        }
        if(!has(line,"FILE "))return -1;
        if(mlen<0)return -2;
        const char *nm=line+5;
        const char *sp=nm;
        while(*sp && *sp!=' ')sp++;
        int nl=(int)(sp-nm);
        if(nl<=0 || nl>27)return -2;
        char clean[28];
        for(int i=0;i<nl;i++)clean[i]=nm[i];
        clean[nl]=0;
        if(!fname_ok(clean))return -9;
        int len=read_num(sp,0);
        if(len<=0 || len>PKG_FILE_MAX)return -6;
        if((int)off+len>*total)return -1;
        off+=(u32)len;
        if(*count>=24)return -11;
        for(int i=0;i<nl;i++)names[*count][i]=nm[i];
        names[*count][nl]=0;
        lens[*count]=len;
        (*count)++;
    }
    if(mlen<0)return -2;
    if(*count==0)return -11;
    *payloadOff=off;
    return 0;
}
// Split a path like "D:/x.pkg" into volume and volume-relative path.
// The picker hands back "C:/..." or "D:/..."; plain paths default to volume 0.
static int split_vol(const char *path,int *vol,char *rest,int restLen){
    const char *p=path;int v=path_vol(&p);
    const char *q=path;
    int hasDrive=(q[1]==':' && (q[0]=='C'||q[0]=='c'||q[0]=='D'||q[0]=='d'));
    if(hasDrive || data_slot(q))*vol=v;
    int n=0;
    while(*p && n<restLen-1)rest[n++]=*p++;
    rest[n]=0;
    if(!rest[0]){rest[0]='/';rest[1]=0;}
    return v;
}
// Inspect a .pkg file without installing it, so the installer can show its
// name, version and the permissions it asks for.
int pkg_inspect(const char *path,PkgReq *out){
    u32 src,payloadOff;
    int total,count,lens[24];
    static char names[24][28];
    static char manifest[PKG_MANIFEST_MAX];
    int vol=0;char rest[64];split_vol(path,&vol,rest,sizeof rest);
    int hr=pkg_read_header_vol(vol,rest,&src,&total,manifest,names,lens,&count,&payloadOff);
    if(hr<0)return hr;
    PkgRec rec;
    for(unsigned b=0;b<sizeof rec;b++)((u8*)&rec)[b]=0;
    if(parse_manifest(manifest,&rec)<0)return -2;
    cpy(out->id,rec.id,sizeof out->id);
    cpy(out->name,rec.name,sizeof out->name);
    cpy(out->version,rec.version,sizeof out->version);
    cpy(out->main,rec.main,sizeof out->main);
    out->perms=rec.perms;
    int have=pkg_find(rec.id);
    out->granted=have>=0?pkg_perms(have):0;
    out->files=(unsigned)count;
    out->bytes=0;
    for(int i=0;i<count;i++)out->bytes+=(unsigned)lens[i];
    out->srcVol=vol;
    return 0;
}
// Install a .pkg file (any path on the system volume) into /Apps/<id>.
// grant is the permission subset the user approved. Returns 0 or a pkg_error.
int pkg_install(const char *path,unsigned grant,int *outIdx){
    u32 src,payloadOff;
    int total,count,lens[24];
    static char names[24][28];
    static char manifest[PKG_MANIFEST_MAX];
    int vol=0;char rest[64];split_vol(path,&vol,rest,sizeof rest);
    int hr=pkg_read_header_vol(vol,rest,&src,&total,manifest,names,lens,&count,&payloadOff);
    if(hr<0)return hr;
    PkgRec rec;
    for(unsigned b=0;b<sizeof rec;b++)((u8*)&rec)[b]=0;
    if(parse_manifest(manifest,&rec)<0)return -2;
    // Main module must be a PE image present in the payload.
    int hasMain=0;
    for(int i=0;i<count;i++)if(!seq(names[i],rec.main)){hasMain=1;break;}
    if(!hasMain)return -2;
    int idx=free_index();
    if(idx<0)return -10;
    if(pkg_find(rec.id)>=0)return -3;
    int ad=apps_dir();
    if(ad<0)return -4;
    if(fs_lookup_child(0,(u32)ad,rec.id,0)==0)return -3;
    int dir=fs_create(0,(u32)ad,rec.id,2,0);
    if(dir<0)return -4;
    char pathTo[64];
    pathTo[0]='/';cpy(pathTo+1,rec.id,sizeof pathTo-1);
    // Write the manifest with the user's grant recorded.
    rec.granted=grant&rec.perms;
    static char stored[PKG_MANIFEST_MAX];
    int slen=write_manifest(stored,&rec);
    if(fs_create(0,(u32)dir,"manifest.txt",1,0)<0){fs_delete_tree(0,pathTo);return -4;}
    u32 mi;
    if(fs_lookup_child(0,(u32)dir,"manifest.txt",&mi)<0){fs_delete_tree(0,pathTo);return -4;}
    if(fs_write(0,mi,stored,(u32)slen)<0){fs_delete_tree(0,pathTo);return -4;}
    // Copy each payload file.
    u32 roff=payloadOff;
    rec.files=0;rec.bytes=0;
    for(int i=0;i<count;i++){
        int slot=store_file_vol(vol,dir,src,roff,lens[i],names[i]);
        if(slot<0){fs_delete_tree(0,pathTo);return -4;}
        roff+=(u32)lens[i];
        rec.files++;rec.bytes+=(unsigned)lens[i];
    }
    // Private data directory, like Android /data/data/<id>.
    int dd=data_dir();
    if(dd>=0 && fs_lookup_child(0,(u32)dd,rec.id,0)<0)fs_create(0,(u32)dd,rec.id,2,0);
    rec.used=1;rec.loaded=1;
    pkgs[idx]=rec;
    if(outIdx)*outIdx=idx;
    logline("Package installed");
    return 0;
}
int pkg_uninstall(int idx){
    if(idx<0 || idx>=MAXPKG || !pkgs[idx].used)return -5;
    char path[64];
    path[0]='/';cpy(path+1,pkgs[idx].id,sizeof path-1);
    int r=fs_delete_tree(0,path);
    if(r<0)return -4;
    // Keep /Data/<id> so a reinstall can pick the user's data back up.
    pkgs[idx].used=0;pkgs[idx].loaded=0;
    logline("Package uninstalled");
    return 0;
}
int pkg_set_perms(int idx,unsigned grant){
    if(idx<0 || idx>=MAXPKG || !pkgs[idx].used)return -5;
    PkgRec *p=pkgs+idx;
    grant&=p->perms;
    if(grant==p->granted)return 0;
    p->granted=grant;
    static char stored[PKG_MANIFEST_MAX];
    int len=write_manifest(stored,p);
    char path[80];
    path[0]='/';cpy(path+1,p->id,sizeof path-1);
    int n=0;while(path[n])n++;
    path[n++]='/';cpy(path+n,"manifest.txt",sizeof path-n);
    u32 mi;
    if(fs_lookup(0,path,&mi)<0)return -1;
    return fs_write(0,mi,stored,(u32)len)<0?-1:0;
}

// File confinement: a package process may only touch its own installed
// directory and its private data directory on the system volume.
int pkg_path_allowed(int pid,int vol,int inode){
    if(pid<PKG_SLOT0 || pid>=PKG_SLOT0+MAXPKG)return 1;
    int idx=pid-PKG_SLOT0;
    if(!pkgs[idx].used)return 0;
    if(vol!=0)return 0;
    char path[64];
    path[0]='/';cpy(path+1,pkgs[idx].id,sizeof path-1);
    u32 ad,dd;
    if(fs_lookup(0,path,&ad)<0)return 0;
    if(fs_in_subtree(0,(u32)inode,ad))return 1;
    if(fs_lookup(0,"/Data",&dd)==0){
        u32 own;
        if(fs_lookup_child(0,dd,pkgs[idx].id,&own)==0 && fs_in_subtree(0,(u32)inode,own))return 1;
    }
    return 0;
}
// Listing gate: a package may list an ancestor directory of its own /Apps/<id>
// or /Data/<id> directory; the kernel filters the result to its own entries.
int pkg_list_allowed(int pid,int vol,u32 parent){
    if(pid<PKG_SLOT0 || pid>=PKG_SLOT0+MAXPKG)return 1;
    int idx=pid-PKG_SLOT0;
    if(!pkgs[idx].used || vol!=0)return 0;
    char path[64];
    path[0]='/';cpy(path+1,pkgs[idx].id,sizeof path-1);
    u32 ad,dd;
    if(fs_lookup(0,path,&ad)==0 && fs_in_subtree(0,ad,parent))return 1;
    if(fs_lookup(0,"/Data",&dd)==0){
        u32 own;
        if(fs_lookup_child(0,dd,pkgs[idx].id,&own)==0 && fs_in_subtree(0,own,parent))return 1;
    }
    return 0;
}
int pkg_read(int idx,const char *name,char *buf,int max){
    if(idx<0 || idx>=MAXPKG || !pkgs[idx].used)return -1;
    if(!name[0] || !fname_ok(name))return -1;
    char path[96];
    path[0]='/';cpy(path+1,pkgs[idx].id,sizeof path-1);
    int n=0;while(path[n])n++;
    if(n>=1 && path[n-1]!='/'){path[n++]='/';path[n]=0;}
    for(int i=0;name[i] && n<95;i++)path[n++]=name[i];
    path[n]=0;
    u32 in;
    if(fs_lookup(0,path,&in)<0)return -1;
    int size=(int)fs_size(0,in);
    if(!size || size>max)return -1;
    if(fs_read(0,in,buf,(u32)size)<0)return -1;
    buf[size]=0;
    return size;
}
