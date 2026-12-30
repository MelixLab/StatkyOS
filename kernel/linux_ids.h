// A Linux identity is a view of the single unprivileged Statky account.
// Mapping an ID (including zero) never changes native capabilities or labels.
typedef struct {unsigned uid,gid,deny,parent_uid,parent_gid;} UserMap;
static UserMap user_maps[COUNT+1];
static unsigned visible_id(const LinuxState *,int);
static unsigned new_user_map(void){
    for(unsigned i=1;i<=COUNT;i++){
        unsigned t=0;
        for(;t<COUNT;t++){
            LinuxState *l=linux_state+t;
            if(!l->brk)continue;
            if(l->userns==i)break;
            unsigned j=0;
            for(;j<LINUX_FILES;j++)if(l->files[j].open && l->files[j].device==11 && l->files[j].inode==i)break;
            if(j<LINUX_FILES)break;
        }
        if(t==COUNT){LinuxState *parent=linux_state+MM(current);
            user_maps[i]=(UserMap){~0u,~0u,0,visible_id(parent,0),visible_id(parent,1)};return i;}
    }
    return 0;
}
static unsigned visible_id(const LinuxState *l,int group){
    if(!l->userns)return 1000;
    UserMap *u=&user_maps[l->userns];
    unsigned id=group?u->gid:u->uid;
    return id==~0u?65534:id;
}
static int id_open(const char *name,unsigned flags){
    unsigned k=device_path(name,"/proc/self/uid_map")?1:device_path(name,"/proc/self/gid_map")?2:
               device_path(name,"/proc/self/setgroups")?3:0;
    if(!k)return -2;
    LinuxState *l=linux_state+MM(current);
    if(!l->userns)return -2;
    for(unsigned j=0;j<LINUX_FILES;j++)if(!l->files[j].open){
        l->files[j]=(LinuxFile){k,0,1,0,8,!!(flags&3),0,0,0};
        l->cloexec[j]=!!(flags&0x80000);return j+3;
    }
    return -24;
}
static int id_number(char **ptr,unsigned *out){
    char *p=*ptr;
    while(*p==' ' || *p=='\t')p++;
    if(*p<'0'||*p>'9')return 0;
    u64 val=0;
    while(*p>='0' && *p<='9'){val=10*val+(*p++-'0');if(val>=0xffffffffull)return 0;}
    *ptr=p;*out=val;return 1;
}
static s64 id_write(LinuxState *l,LinuxFile *f,u64 addr,u64 len){
    if(!f->writable)return -9;
    if(!l->userns || f->pos)return -1;
    if(!len || len>=64)return -22;
    if(!linux_range(addr,len,0))return -14;
    char buf[64];copy(buf,(void*)addr,len);buf[len]=0;
    if(buf[len-1]=='\n')buf[len-1]=0;
    UserMap *u=user_maps+l->userns;
#ifdef LINUX_TRACE
    loghex("userns map/file/len",l->userns,f->inode,len);logline(buf);
#endif
    if(f->inode==3){
        if(u->gid!=~0u || !device_path(buf,"deny"))return -1;
        u->deny=1;
    }else{
        unsigned *id=f->inode==1?&u->uid:&u->gid,inner,outer,count;
        if(*id!=~0u || (f->inode==2 && !u->deny))return -1;
        char *p=buf;
        if(!id_number(&p,&inner)||!id_number(&p,&outer)||!id_number(&p,&count)||*p)return -22;
        if(outer!=(f->inode==1?u->parent_uid:u->parent_gid) || count!=1)return -1;
        *id=inner;
    }
    f->pos=len;return len;
}
static s64 id_read(LinuxState *l,LinuxFile *f,u64 addr,u64 len){
    if(!l->userns)return -9;
    UserMap *u=user_maps+l->userns;
    unsigned id=f->inode==1?u->uid:u->gid;
    char buf[33]="                               1\n";
    unsigned n=33;
    if(f->inode==3){n=u->deny?5:6;copy(buf,u->deny?"deny\n":"allow\n",n);}
    else{
        if(id==~0u)return 0;
        int j=9;do{buf[j--]='0'+id%10;id/=10;}while(id);
        unsigned outer=f->inode==1?u->parent_uid:u->parent_gid;
        j=20;do{buf[j--]='0'+outer%10;outer/=10;}while(outer);
    }
    if(f->pos>=n)return 0;
    if(len>n-f->pos)len=n-f->pos;
    if(!linux_range(addr,len,1))return -14;
    copy((void*)addr,buf+f->pos,len);f->pos+=len;return len;
}
