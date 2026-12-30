// A process-local view only. Do not expose native Statky tasks or handles.
enum { PROC_ROOT=1, PROC_SELF, PROC_FDS, PROC_THREADS };
static unsigned proc_dir(int dirfd,const char *path){
    unsigned base=0;
    if(*path=='/'){
        if(!ramfs_starts(path,"/proc"))return 0;
        path+=5;base=PROC_ROOT;
    }else{
        LinuxFile *f=linux_fd(dirfd);
        if(!f || f->device!=9)return 0;
        base=f->inode;
    }
    while(*path=='/')path++;
    if(base==PROC_ROOT && ramfs_starts(path,"self")){
        base=PROC_SELF;path+=4;while(*path=='/')path++;
    }
    if(base==PROC_SELF){
        if(ramfs_starts(path,"fd")){base=PROC_FDS;path+=2;}
        else if(ramfs_starts(path,"task")){base=PROC_THREADS;path+=4;}
    }
    while(*path=='/')path++;
    return *path?0:base;
}
static int proc_stat(unsigned dir,u64 ptr){
    if(!linux_range(ptr,144,1))return -14;
    u64 *v=(u64*)ptr;
    for(int i=0;i<18;i++)v[i]=0;
    v[0]=5;v[1]=dir;v[2]=2;
    if(dir==PROC_THREADS){
        for(unsigned j=0;j<COUNT;j++)if(tasks[j].alive && MM(j)==MM(current))v[2]++;
    }else if(dir==PROC_SELF)v[2]+=2;
    *(u32*)(ptr+24)=0040555;
    *(u32*)(ptr+28)=visible_id(linux_state+MM(current),0);
    *(u32*)(ptr+32)=visible_id(linux_state+MM(current),1);
    v[7]=4096;return 0;
}
static int proc_list(LinuxFile *fd,u64 ptr,u64 len){
    if(!linux_range(ptr,len,1))return -14;
    unsigned m=MM(current),bytes=0;
    unsigned count=fd->inode==PROC_FDS?LINUX_FILES+3:fd->inode==PROC_THREADS?COUNT:fd->inode==PROC_SELF?2:1;
    while(fd->pos<count+2){
        unsigned k=fd->pos,num=k-2,type=4;
        char buf[16],*s=buf+15;*s=0;
        const char *name=k==0?".":"..";
        if(k>=2){
            if(fd->inode==PROC_SELF)name=num?"task":"fd";
            else if(fd->inode==PROC_ROOT){name="self";type=10;}
            else{
                if(fd->inode==PROC_FDS){
                    if(num<3?(linux_state[m].closed_stdio&(1u<<num)):!linux_fd(num)){fd->pos++;continue;}
                    type=10;
                }else{
                    if(!tasks[num].alive || MM(num)!=m){fd->pos++;continue;}
                    num=linux_tid[num];
                }
                do{*--s='0'+num%10;num/=10;}while(num);
                name=s;
            }
        }
        unsigned n=0;while(name[n])n++;
        unsigned size=(20+n+7)&~7u;
        if(bytes+size>len)return bytes?(int)bytes:-22;
        u8 *p=(u8*)ptr+bytes;
        for(unsigned i=0;i<size;i++)p[i]=0;
        *(u64*)p=1+k;*(u64*)(p+8)=++fd->pos;*(u16*)(p+16)=size;p[18]=type;
        copy(p+19,name,n);bytes+=size;
    }
    return bytes;
}

// Namespace handles pin the mapping across unshare and fork.
static unsigned user_ns_inode(unsigned ns){return 0x40000000u+ns;}
static int user_ns_link(unsigned ns,u64 buf,u64 len){
    char name[24];char *p=name+sizeof name;
    unsigned v=user_ns_inode(ns);
    *--p=']';do{*--p='0'+v%10;v/=10;}while(v);
    p-=6;copy(p,"user:[",6);
    unsigned n=name+sizeof name-p;if(len<n)n=len;
    if(!linux_range(buf,n,1))return -14;
    copy((void*)buf,p,n);return n;
}
static int user_ns_stat(unsigned ns,u64 ptr){
    int rc=proc_stat(0,ptr);
    if(rc)return rc;
    u64 *v=(void*)ptr;v[0]=6;v[1]=user_ns_inode(ns);v[2]=1;
    *(u32*)(ptr+24)=0100444;return 0;
}

static char *proc_uint(char *out,unsigned n){
    if(n>=10)out=proc_uint(out,n/10);
    *out++='0'+n%10;return out;
}
static char *proc_str(char *out,const char *s){
    while(*s)*out++=*s++;
    return out;
}
static s64 proc_read(LinuxFile *fd,u64 addr,u64 len){
    unsigned m=MM(current),size=proc_args[m].size;
    const char *data=proc_args[m].text;
    char status[640];
    if(fd->inode){
        unsigned pid=stats.proc[m].instance,threads=0;
        for(unsigned t=1;t<COUNT;t++)if(tasks[t].alive && MM(t)==m)threads++;
        char *p=proc_str(status,"Name:\t");
        for(unsigned j=0;j<15 && data[j];j++)*p++=data[j];
        p=proc_uint(proc_str(p,"\nTgid:\t"),pid);
        p=proc_uint(proc_str(p,"\nPid:\t"),linux_tid[current]);
        p=proc_uint(proc_str(p,"\nNSpid:\t"),linux_tid[current]);
        for(int group=0;group<2;group++){
            p=proc_str(p,group?"\nGid:":"\nUid:");
            for(int j=0;j<4;j++){*p++='\t';p=proc_uint(p,visible_id(linux_state+m,group));}
        }
        p=proc_uint(proc_str(p,"\nThreads:\t"),threads);
        p=proc_str(p,"\nCapInh:\t0000000000000000\nCapPrm:\t0000000000000000\nCapEff:\t0000000000000000");
        p=proc_uint(proc_str(p,"\nNoNewPrivs:\t"),linux_state[m].nnp);
        p=proc_str(p,"\nSeccomp:\t0\n");data=status;size=p-status;
    }
    if(fd->pos>=size)return 0;
    if(len>size-fd->pos)len=size-fd->pos;
    if(!linux_range(addr,len,1))return -14;
    copy((void*)addr,data+fd->pos,len);fd->pos+=len;return len;
}
