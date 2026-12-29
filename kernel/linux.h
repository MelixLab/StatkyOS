// Linux x86-64 user ABI. Compiled inside core.c to share task and scheduler state.
// The initial single-CPU implementation uses one terminal ring and a private,
// read-only /Linux tree. It grants no native capabilities to the ELF process.
typedef struct { unsigned inode,pos,open,dir,device,writable,nonblock,flags,pipe,wr; } LinuxFile;
enum { LINUX_FILES=24, LINUX_PIPES=2, PIPE_BYTES=384 };
typedef struct { unsigned used,r,w; u8 data[PIPE_BYTES]; } LinuxPipe;
typedef struct {
    unsigned brk,heap,map,fs,base,click,remaining;
    // Blocking-syscall state: a syscall rewinds its own two-byte SYSCALL and
    // resumes with sleepNr in RAX after wakeAt/timer or an input event.
    unsigned waiting,waitUntil,sleepNr,cwdNode,rnd;
    char cwd[96];
    LinuxPipe pipes[LINUX_PIPES];
    LinuxFile files[LINUX_FILES];
} LinuxState;
static LinuxState linux_state[COUNT];
#include "linux_vm.h"
static char console[16384];
static unsigned in_pos,out_pos,ready_pos;
static FsReq listing;
static int console_read(ConsoleChunk *c){
    unsigned n=0;
    while(out_pos!=ready_pos && n<sizeof c->text-1){
        char ch=console[out_pos++%sizeof console];
        if(ch=='\n')break;
        c->text[n++]=ch?ch:' ';
    }
    c->text[n]=0;
    return n || out_pos!=ready_pos;
}
static void zero_bytes(void *p,u64 n){
    asm volatile("rep stosb":"+D"(p),"+c"(n):"a"(0):"memory");
}
static unsigned linux_realtime(void){
    if(netSynced)return netBase+ticks/100;
    Clock c;read_rtc(&c);
    unsigned y=c.year,m=c.month,d=c.day;
    if(y<1970 || m<1 || m>12 || d<1 || d>31)return ticks/100;
    // Days from civil date (Howard Hinnant's algorithm, 32-bit friendly).
    unsigned yy=y-((m<=2)?1:0);
    unsigned era=yy/400, yoe=yy-era*400;
    unsigned doy=(153*((m>2?m-3:m+9))+2)/5+d-1;
    unsigned doe=yoe*365+yoe/4-yoe/100+doy;
    unsigned days=era*146097+doe-719468u;
    return days*86400u+c.hour*3600u+c.minute*60u+c.second;
}
static void linux_start(unsigned i,Task *p,Frame *f,u32 dst){
    linux_install_vm(i);
    LinuxState *l=&linux_state[i];
    image_directory(i,l->base,(l->map-l->base)/4096,1);
    // The last MiB of the native slab backs the stack above a guard page.
    for(unsigned j=0;j<=SLAB_PAGES;j++)p->pt[j]=0;
    for(unsigned j=SLAB_PAGES+1;j<1024;j++)p->pt[j]=(slab_base(i)+4096*j)|7ull|vm_nx;
    l->heap=l->brk=l->base+loaded_linux;
    l->cwd[0]='/';l->cwd[1]=0;l->cwdNode=0;
    if(!l->rnd)l->rnd=ticks*2654435761u^(stats.proc[i].instance*40503u)^0x9e3779b9u;
    char *text=(char*)(dst+SIZE-1024);
    u64 *stack=(u64*)(dst+SIZE-2048);
    unsigned pos=0,argc=0;
    const char *s=images[i].path;
    for(const char *q=s;*q;q++)if(*q=='/')s=q+1;
    stack[++argc]=BASE+SIZE-1024;
    while(*s)text[pos++]=*s++;
    text[pos++]=0;
    s=images[i].args;
    while(*s && argc<64){
        while(*s==' ')s++;
        if(!*s)break;
        stack[++argc]=BASE+SIZE-1024+pos;
        char quote=0;
        while(*s && (*s!=' ' || quote)){
            if(!quote && (*s=='"' || *s==39))quote=*s++;
            else if(quote && *s==quote){quote=0;s++;}
            else text[pos++]=*s++;
        }
        text[pos++]=0;
    }
    stack[0]=argc;
    unsigned a=argc+1;
    stack[a++]=0;stack[a++]=0; // argv and envp terminators
    extern unsigned linux_phdr,linux_phnum;
    if(linux_phdr){
        stack[a++]=3;stack[a++]=linux_phdr;stack[a++]=4;stack[a++]=56;
        stack[a++]=5;stack[a++]=linux_phnum;
    }
    // Random bytes for the stack canary, platform string and auxv extras used
    // by musl/glibc startup (AT_RANDOM, AT_CLKTCK, AT_SECURE, AT_PLATFORM).
    u32 rnd=linux_realtime()^(ticks<<16)^(i*2654435761u);
    unsigned char *rand16=(void*)(dst+SIZE-64);
    for(int k=0;k<16;k++){rnd^=rnd<<13;rnd^=rnd>>17;rnd^=rnd<<5;rand16[k]=(u8)rnd;}
    char *plat=(char*)(dst+SIZE-80);
    static const char plat_s[]="x86_64";
    for(int k=0;k<7;k++)plat[k]=plat_s[k];
    stack[a++]=25;stack[a++]=BASE+SIZE-64;   // AT_RANDOM
    stack[a++]=15;stack[a++]=BASE+SIZE-80;   // AT_PLATFORM
    stack[a++]=16;stack[a++]=0;              // AT_HWCAP
    stack[a++]=17;stack[a++]=100;            // AT_CLKTCK
    stack[a++]=23;stack[a++]=0;              // AT_SECURE
    stack[a++]=31;stack[a++]=stack[1];       // AT_EXECFN
    for(unsigned k=11;k<=14;k++){stack[a++]=k;stack[a++]=1000;}
    stack[a++]=6;stack[a++]=4096;stack[a++]=9;stack[a++]=f->ip;
    stack[a++]=0;stack[a]=0;
    f->cs=0x3b;f->usp=BASE+SIZE-2048;
    request=10;tasks[0].sleeping=0;
}
static int linux_range(u64 a,u64 n,int write){
    LinuxState *l=&linux_state[current];u64 *pt,base,top;
    if(a>=VM_BASE && a<VM_END){pt=vm_pt[current];base=VM_BASE;top=VM_END;}
    else if(a>=STACK_BOTTOM && a<BASE+SIZE){pt=tasks[current].pt;base=BASE;top=BASE+SIZE;}
    else if(a>=l->base && a<l->map){pt=image_pt[current];base=l->base;top=l->map;}
    else return 0;
    if(n>top-a)return 0;
    unsigned bits=write?7:5;
    for(u64 i=a&~4095ull;i<a+n;i+=4096)
        if((pt[(i-base)>>12]&bits)!=bits)return 0;
    return 1;
}
static s64 linux_write(u64 fd,u64 a,u64 n){
    if(fd!=1 && fd!=2)return -9;
    if(!linux_range(a,n,0))return -14;
    unsigned i=0;
    while(i<n && in_pos-out_pos<sizeof console){
        char ch=((char*)a)[i++];
        console[in_pos++%sizeof console]=ch;
        if(ch=='\n' || in_pos-ready_pos>=511)ready_pos=in_pos;
    }
    if(ready_pos!=out_pos)tasks[10].sleeping=0;
    return i || !n?(s64)i:-11;
}
static LinuxFile *linux_fd(u64 number){
    if(number<3 || number>=3+LINUX_FILES)return 0;
    LinuxFile *file=&linux_state[current].files[number-3];
    return file->open?file:0;
}
static void linux_pipe_release(LinuxState *l,unsigned p){
    for(int k=0;k<LINUX_FILES;k++)if(l->files[k].open && l->files[k].pipe==p)return;
    l->pipes[p-1].used=l->pipes[p-1].r=l->pipes[p-1].w=0;
}
static int linux_newfd(LinuxState *l,LinuxFile f){
    for(int k=0;k<LINUX_FILES;k++)if(!l->files[k].open){copy(&l->files[k],&f,sizeof f);l->files[k].open=1;return k+3;}
    return -24;
}
static void linux_close_fd(LinuxState *l,LinuxFile *fd){
    if(fd->pipe){unsigned p=fd->pipe;fd->open=0;fd->pipe=0;linux_pipe_release(l,p);}
    else fd->open=0;
}
static unsigned linux_rand(LinuxState *l){
    unsigned x=l->rnd?l->rnd:(ticks*2654435761u^0x9e3779b9u);
    x^=x<<13;x^=x>>17;x^=x<<5;return l->rnd=x;
}
static s64 linux_wait(Frame *f,unsigned nr,unsigned until){
    tasks[current].sleeping=1;wakeAt[current]=until;
    linux_state[current].sleepNr=nr;f->ip-=2;return 0;
}
static void linux_rlimit(int res,u64 *v){
    if(res==7)v[0]=v[1]=1024;                 // RLIMIT_NOFILE
    else if(res==3)v[0]=v[1]=8ull<<20;        // RLIMIT_STACK
    else if(res==4 || res==5 || res==6)v[0]=v[1]=0;
    else if(res==1)v[0]=v[1]=0;               // RLIMIT_FSIZE (read-only fs)
    else v[0]=v[1]=~0ull;
}
static int linux_resolve(int,u64,int,unsigned*,unsigned*);
static s64 linux_statx(LinuxState *l,u64 dirfd,u64 path,u64 flags,u64 mask,u64 out){
    (void)l;(void)mask;
    if(!linux_range(out,256,1))return -14;
    unsigned node;int rc=linux_resolve((int)dirfd,path,(s64)dirfd!=-100 && (flags&0x1000)!=0,&node,0);
    if(rc)return rc;
    u8 *q=(void*)out;zero_bytes(q,256);
    int dir=fs_table(0,node,&listing)==0;
    unsigned size=fs_size(0,node);
    u64 now=linux_realtime();
    *(u32*)(q+0)=0x7ff;              // STATX_BASIC_STATS
    *(u32*)(q+4)=4096;
    *(u32*)(q+16)=1;*(u32*)(q+20)=1000;*(u32*)(q+24)=1000;
    *(u16*)(q+28)=(u16)(dir?0040555:0100555);
    *(u64*)(q+32)=node;*(u64*)(q+40)=size;*(u64*)(q+48)=(size+511)/512;
    *(u32*)(q+80)=1;*(u32*)(q+88)=1;
    for(int k=0;k<4;k++)*(u64*)(q+0x40+k*16)=now;
    return 0;
}
// Collect readiness bits for one fd: POLLIN=1, POLLOUT=4.
static unsigned linux_poll_events(int fd,unsigned events){
    LinuxState *l=&linux_state[current];
    if(fd<0)return 0;
    if(fd==0)return events&1;
    if(fd==1 || fd==2)return events&4;
    LinuxFile *f=linux_fd((unsigned)fd);if(!f)return 32; // POLLNVAL
    if(f->pipe){
        LinuxPipe *p=&l->pipes[f->pipe-1];unsigned r=0;
        if(f->wr && (events&4) && p->w<PIPE_BYTES)r|=4;
        if(!f->wr && (events&1) && p->r<p->w)r|=1;
        return r;
    }
    if(f->device==2)return (events&1) && (l->remaining || head[current]!=tail[current])?1u:0u;
    return events&5;
}
static s64 linux_poll_common(Frame *f,unsigned nr,int nfds,u64 fds,u64 events_off,unsigned timeout_ms,int has_timeout){
    (void)events_off;
    LinuxState *l=&linux_state[current];
    if(nfds<0 || nfds>64)return -22;
    if(nfds && !linux_range(fds,(u64)nfds*8,1))return -14;
    unsigned ready=0;
    for(int i=0;i<nfds;i++){
        u8 *p=(u8*)(fds+i*8);
        int fd=*(int*)p;short ev=*(short*)(p+4);short re=0;
        unsigned bits=linux_poll_events(fd,(unsigned)ev);
        re=(short)(bits&(1|4|32));
        *(short*)(p+6)=re;if(re)ready++;
    }
    if(ready){l->waiting=0;return ready;}
    if(has_timeout && timeout_ms==0){l->waiting=0;return 0;}
    unsigned deadline=0;
    if(has_timeout && timeout_ms>0){
        if(!l->waiting){l->waiting=1;l->waitUntil=ticks+(unsigned)(timeout_ms+9)/10;}
    }else if(!l->waiting){l->waiting=1;l->waitUntil=0;}
    deadline=l->waitUntil;
    if(deadline && ticks>=deadline){l->waiting=0;return ready;}
    return linux_wait(f,nr,deadline);
}
static void linux_select_bit(u64 ptr,int fd,int on){
    u8 *b=(void*)(ptr+fd/8);
    if(on)*b|=(u8)(1u<<(fd&7));else *b&=(u8)~(1u<<(fd&7));
}
static int linux_select_test(u64 ptr,int fd){
    return ((*(u8*)(ptr+fd/8))>>(fd&7))&1;
}
static s64 linux_select_common(Frame *f,unsigned nr,int nfds,u64 rf,u64 wf,u64 ef,u64 deadline){
    LinuxState *l=&linux_state[current];
    if(nfds<0 || nfds>64)return -22;
    unsigned bytes=(unsigned)((nfds+7)/8);if(!bytes)bytes=1;
    if(rf && !linux_range(rf,bytes,1))return -14;
    if(wf && !linux_range(wf,bytes,1))return -14;
    if(ef && !linux_range(ef,bytes,1))return -14;
    unsigned ready=0;
    for(int fd=0;fd<nfds;fd++){
        int r=0,w=0;
        if(rf && linux_select_test(rf,fd)){
            unsigned m=linux_poll_events(fd,1);
            if(m&1){r=1;ready++;}
            if(!r)linux_select_bit(rf,fd,0);
        }
        if(wf && linux_select_test(wf,fd)){
            unsigned m=linux_poll_events(fd,4);
            if(m&4){w=1;ready++;}
            if(!w)linux_select_bit(wf,fd,0);
        }
        if(ef && linux_select_test(ef,fd))linux_select_bit(ef,fd,0);
    }
    if(ready){l->waiting=0;return ready;}
    if(deadline && ticks>=deadline){l->waiting=0;return 0;}
    return linux_wait(f,nr,l->waitUntil);
}
#include "linux_display.h"
// Resolve one component at a time, clamping ".." at the Linux mount root.
static int linux_resolve(int dirfd,u64 ptr,int empty,unsigned *result,unsigned *device){
    char path[512];unsigned n=0,root;
    for(;;){
        if(n==sizeof path)return -36;
        if(!linux_range(ptr+n,1,0))return -14;
        path[n]=*(char*)(ptr+n);
        if(!path[n])break;
        n++;
    }
    if(device){
        *device=0;
        if(device_path(path,"/dev/fb0"))*device=1;
        else if(device_path(path,"/dev/input/event0"))*device=2;
        else if(device_path(path,"/dev/null"))*device=3;
        else if(device_path(path,"/dev/zero"))*device=4;
        else if(device_path(path,"/dev/urandom") || device_path(path,"/dev/random"))*device=5;
        if(*device){*result=0;return 0;}
    }
    if(!n && !empty)return -2;
    if(fs_lookup(0,"/Linux",&root)<0)return -2;
    unsigned node=root;
    if(*path!='/'){
        if(dirfd!=-100){
            LinuxFile *f=linux_fd((unsigned)dirfd);
            if(!f)return -9;
            if(!f->dir && n)return -20;
            node=f->inode;
            if(!fs_in_subtree(0,node,root))return -13;
        }else if(linux_state[current].cwdNode)node=linux_state[current].cwdNode;
    }
    char *p=path;
    while(*p){
        if(*p=='/'){p++;continue;}
        char *part=p;
        while(*p && *p!='/')p++;
        if(p-part>255)return -36;
        int slash=*p!=0;
        if(slash)*p++=0;
        if(part[0]=='.' && !part[1])continue;
        if(part[0]=='.' && part[1]=='.' && !part[2]){
            if(node!=root && fs_parent(0,node,&node)<0)return -2;
        }else if(fs_lookup_child(0,node,part,&node)<0)return -2;
        if(slash && fs_table(0,node,&listing)<0)return -20;
    }
    *result=node;return 0;
}
static int linux_open(int dirfd,u64 ptr,u64 flags){
    unsigned node,dev=0;
    int rc=linux_resolve(dirfd,ptr,0,&node,&dev);if(rc)return rc;
    // /dev/fb0, null, zero and urandom accept writes; other files stay read-only.
    int devwr=dev==1 || dev==3 || dev==4 || dev==5;
    if(!devwr && (flags&(3|64|512|1024)))return -30;
    if(dev && (flags&(64|512)))return -30;
    if((flags&3)==3)return -22;
    LinuxFile *files=linux_state[current].files;
    for(int k=0;k<LINUX_FILES;k++)if(!files[k].open){
        int dir=!dev && fs_table(0,node,&listing)==0;
        if((flags&65536) && !dir)return -20;
        files[k]=(LinuxFile){node,0,1,dir,dev,!!(flags&3),!!(flags&2048),flags,0,0};
        return k+3;
    }
    return -24;
}
static s64 linux_call(Frame *f){
    u64 a=f->rdi,b=f->rsi,c=f->rdx;
    LinuxState *l=linux_state+current;
    LinuxFile *fd=linux_fd(a);
    switch(f->rax){
    case 60:case 231:
        linux_release(current);
        tasks[current].alive=stats.proc[current].alive=0;
        pending[current]=0;stats.late&=~(1u<<current);
        ready_pos=in_pos;tasks[10].sleeping=tasks[0].sleeping=0;
        if(a){char ec[]="ELF exit code=000";ec[14]='0'+(a/100)%10;ec[15]='0'+(a/10)%10;ec[16]='0'+a%10;logline(ec);}
        logline(a?"ELF exit nonzero":"ELF exit 0");return 0;
    case 1:
        if(fd && fd->device==1)return fb_write(fd,b,c);
        if(fd && fd->pipe){
            if(!fd->wr)return -9;
            LinuxPipe *pp=&l->pipes[fd->pipe-1];
            if(pp->r==pp->w)pp->r=pp->w=0; // reclaim consumed bytes
            unsigned room=PIPE_BYTES-pp->w;if(!room)return fd->nonblock?-11:-11;
            unsigned n=c<room?c:room;
            if(n && !linux_range(b,n,0))return -14;
            if(n)copy(pp->data+pp->w,(void*)b,n);
            pp->w+=n;return n;
        }
        if(fd && fd->device>=3){if(!linux_range(b,c,0))return -14;return (s64)c;}
        return linux_write(a,b,c);
    case 20:{
        if(c>64 || !linux_range(b,c*16,0))return -14;
        u64 *vec=(void*)b;s64 sum=0;
        for(unsigned i=0;i<c;i++){
            s64 n=linux_write(a,vec[2*i],vec[2*i+1]);
            if(n<0)return sum?sum:n;
            sum+=n;if((u64)n<vec[2*i+1])break;
        }
        return sum;
    }
    case 2:return linux_open(-100,a,b);
    case 257:return linux_open((int)a,b,c);
    case 21:case 269:case 439:{
        int at=f->rax!=21;unsigned node;
        u64 mode=at?c:b;
        if(mode>7 || (f->rax==439 && (f->r10&~0x1300ull)))return -22;
        int rc=linux_resolve(at?(int)a:-100,at?b:a,f->rax==439 && (f->r10&4096),&node,0);
        return rc?rc:(mode&2)?-30:0;
    }
    case 3:if(!fd)return -9;linux_close_fd(l,fd);return 0;
    case 22:case 293:{
        if(f->rax==293 && c&~0x80000u)return -22;
        if(!linux_range(a,8,1))return -14;
        int pi=-1;for(int k=0;k<LINUX_PIPES;k++)if(!l->pipes[k].used){pi=k;break;}
        if(pi<0)return -24;
        int r=linux_newfd(l,(LinuxFile){0,0,1,0,0,0,0,0,(unsigned)pi+1,0});
        int w=r<0?r:linux_newfd(l,(LinuxFile){0,0,1,0,0,1,0,0,(unsigned)pi+1,1});
        if(r<0 || w<0){
            if(r>=0)l->files[r-3].open=0;
            return -24;
        }
        l->pipes[pi].used=1;l->pipes[pi].r=l->pipes[pi].w=0;
        *(int*)a=r;*(int*)(a+4)=w;return 0;
    }
    case 32:case 33:case 292:{
        if(!fd)return -9;
        if(f->rax==32){
            int n=linux_newfd(l,*fd);return n;
        }
        if(a==b)return b;
        if(b<3 || b>=3+LINUX_FILES)return -9;
        LinuxFile *t=&l->files[b-3];
        if(t->open)linux_close_fd(l,t);
        copy(t,fd,sizeof *t);t->open=1;return b;
    }
    case 72:{
        if(!fd)return -9;
        if(b==1)return 0;                      // F_GETFD
        if(b==2)return 0;                      // F_SETFD
        if(b==3)return (int)(fd->flags&3)|(fd->nonblock?2048:0); // F_GETFL
        if(b==4){fd->nonblock=!!(c&2048);return 0;}              // F_SETFL
        if(b==0 || b==1030){                   // F_DUPFD / F_DUPFD_CLOEXEC
            int n=linux_newfd(l,*fd);
            if(n>=0 && b==0 && (unsigned)n<(unsigned)c){
                // DUPFD guarantees >= arg
                l->files[n-3].open=0;
                int got=-1;for(unsigned k=(unsigned)c;k<3+LINUX_FILES;k++)if(!l->files[k-3].open){got=(int)k;break;}
                if(got<0)return -24;
                copy(&l->files[got-3],fd,sizeof *fd);l->files[got-3].open=1;return got;
            }
            return n;
        }
        return -22;
    }
    case 0:case 17:case 19:case 295:{
        int vector=f->rax==19 || f->rax==295;
        int positioned=f->rax==17 || f->rax==295;
        if(!a)return positioned?-29:0; // stdin has no seekable backing
        if(!fd)return -9;
        if(fd->device==2 && !f->rax)return pointer_read(f,fd,b,c);
        if(fd->pipe){
            if(fd->wr)return -9;
            LinuxPipe *pp=&l->pipes[fd->pipe-1];
            if(pp->r==pp->w){
                pp->r=pp->w=0;
                if(fd->nonblock)return -11;
                l->waiting=0;l->waitUntil=0;
                return linux_wait(f,0,0);
            }
            unsigned n=c;if(n>pp->w-pp->r)n=pp->w-pp->r;if(n>16384)n=16384;
            if(!linux_range(b,n,1))return -14;
            copy((void*)b,pp->data+pp->r,n);pp->r+=n;return n;
        }
        if(fd->device==3)return 0;
        if(fd->device==4 || fd->device==5){
            if(!linux_range(b,c,1))return -14;
            if(fd->device==4)zero_bytes((void*)b,c);
            else for(u64 k=0;k<c;k++){unsigned x=linux_rand(l);((u8*)b)[k]=(u8)x;}
            return (s64)c;
        }
        if(fd->device)return -22;
        if(fd->dir)return -21;
        u64 pos=positioned?f->r10:fd->pos;
        if((s64)pos<0)return -22;
        // Snapshot descriptors before any overlapping output can change them.
        // Syscalls run serially on the single CPU.
        static struct {u64 ptr,len;} vec[1024];
        if(vector){
            if(c>1024)return -22;
            if(!c)return 0;
            if(!linux_range(b,c*sizeof(*vec),0))return -14;
            copy(vec,(void*)b,c*sizeof(*vec));
        }else{vec[0].ptr=b;vec[0].len=c;c=1;}
        for(unsigned i=0;i<c;i++)if((s64)vec[i].len<0)return -22;
        u32 size=fs_size(0,fd->inode);
        s64 total=0;
        for(unsigned i=0;i<c && pos<size && total<16384;i++){
            u64 n=vec[i].len,ptr=vec[i].ptr;
            if(!n)continue;
            if(n>size-pos)n=size-pos;
            if(n>16384u-(unsigned)total)n=16384u-(unsigned)total;
            if(!linux_range(ptr,n,1))return total?total:-14;
            if(fs_read_at(0,fd->inode,pos,(void*)ptr,n)<0)return total?total:-5;
            pos+=n;total+=n;
            if(!positioned)fd->pos=pos;
        }
        return total;
    }
    case 8:{
        if(!fd || c>2)return -22;
        if(fd->device==2)return -29;
        if(fd->device==1){
            u64 offset=b+(c==0?0:c==1?fd->pos:FB_BYTES);
            if(offset>FB_BYTES)return -22;
            return fd->pos=offset;
        }
        if(fd->device>=3)return 0;
        u64 pos=b+(c==0?0:c==1?fd->pos:fs_size(0,fd->inode));
        if(pos>0x7fffffff)return -22;
        return fd->pos=pos;
    }
    case 4:case 5:case 6:case 262:{
        unsigned node=0;int tty=0;
        if(f->rax==5){
            if(!fd && a>2)return -9;
            if(fd && !fd->device)node=fd->inode;else tty=1;
        }else{
            int at=f->rax==262;
            if(at && (f->r10&~0x1900ull))return -22;
            int rc=linux_resolve(at?(int)a:-100,at?b:a,at && (f->r10&4096),&node,0);
            if(rc)return rc;
            if(at)b=c;
        }
        if(!linux_range(b,144,1))return -14;
        int dir=!tty && fs_table(0,node,&listing)==0;
        unsigned size=tty?0:fs_size(0,node);
        zero_bytes((void*)b,144);
        *(u64*)b=1;*(u64*)(b+8)=tty?1:node;*(u64*)(b+16)=1;
        *(u32*)(b+24)=tty?0020600:dir?0040555:0100555;
        *(u32*)(b+28)=*(u32*)(b+32)=1000;
        *(u64*)(b+48)=size;*(u64*)(b+56)=4096;*(u64*)(b+64)=(size+511)/512;
        return 0;
    }
    case 332:return linux_statx(l,a,b,c,f->r10,f->r8);
    case 217:{
        if(!fd || !fd->dir)return -20;
        if(!linux_range(b,c,1))return -14;
        if(fs_table(0,fd->inode,&listing)<0)return -5;
        unsigned done=0;
        while(fd->pos<listing.count){
            FsEntry *e=listing.entries+fd->pos;unsigned n=0;
            while(n<sizeof e->name && e->name[n])n++;
            unsigned len=(20+n+7)&~7;
            if(len>c-done)return done?(s64)done:-22;
            u8 *q=(void*)(b+done);
            for(unsigned j=0;j<len;j++)q[j]=0;
            *(u64*)q=e->inode;*(u64*)(q+8)=++fd->pos;*(u16*)(q+16)=len;
            q[18]=e->type==FS_DIR?4:8;copy(q+19,e->name,n);done+=len;
        }
        return done;
    }
    case 12:return linux_brk(a);
    case 9:return linux_map(f);
    case 10:return vm_change(a,b,c,0);
    case 11:return vm_change(a,b,0,1);
    case 25:{ // mremap: shrink, grow in place, or move to a free run
        u64 old=a,oldlen=b,newlen=c;unsigned flags=f->r10;
        if((old&4095)||!oldlen||!newlen||old<VM_BASE||old>=VM_END||oldlen>VM_END-old||newlen>VM_END-VM_BASE)return -22;
        if(flags&~1u)return -22;
        unsigned op=(unsigned)((oldlen+4095)/4096),np=(unsigned)((newlen+4095)/4096),first=(unsigned)((old-VM_BASE)/4096);
        u64 *tab=vm_pt[current];
        for(unsigned j=0;j<op;j++)if(!tab[first+j])return -14;
        if(np<=op){
            for(unsigned j=first+np;j<first+op;j++)if(tab[j]){
                free_frame[available++]=(u32)tab[j]&~4095u;tab[j]=0;vm_flush(j);stats.proc[current].privateKB-=4;
            }
            return old;
        }
        int inplace=1;
        for(unsigned j=first+op;j<first+np;j++)if(j>=VM_PAGES || tab[j]){inplace=0;break;}
        if(inplace && np-op<=available){
            for(unsigned j=first+op;j<first+np;j++){tab[j]=free_frame[--available]|vm_nx|7;vm_flush(j);}
            stats.proc[current].privateKB+=(np-op)*4;
            zero_bytes((void*)(old+(u64)op*4096),(u64)(np-op)*4096);
            return old;
        }
        if(!(flags&1) || np>available)return -12;
        unsigned run=0,pos=0;
        for(unsigned j=0;j<VM_PAGES;j++){run=tab[j]?0:run+1;if(run==np){pos=j+1-np;break;}}
        if(run!=np)return -12;
        for(unsigned j=pos;j<pos+np;j++){tab[j]=free_frame[--available]|vm_nx|7;vm_flush(j);}
        stats.proc[current].privateKB+=(np-op)*4;
        u64 ns=VM_BASE+4096ull*pos;
        copy((void*)ns,(void*)old,op*4096);
        zero_bytes((void*)(ns+(u64)op*4096),(u64)(np-op)*4096);
        for(unsigned j=0;j<op;j++){
            free_frame[available++]=(u32)tab[first+j]&~4095u;tab[first+j]=0;vm_flush(first+j);
            stats.proc[current].privateKB-=4;
        }
        return (s64)ns;
    }
    case 28:
        if((a&4095) || !b || a+b<a || a<VM_BASE || a+b>VM_END)return -22;
        if(!linux_range(a,b,0))return -14;
        return 0;
    case 158: // arch_prctl, FS-based thread-local storage
        if(a==0x1002){
            if(b && !linux_range(b,1,0))return -14;
            linux_fs_base=l->fs=b;return 0;
        }
        if(a==0x1003){
            if(!linux_range(b,8,1))return -14;
            *(u64*)b=l->fs;return 0;
        }
        return -22;
    case 39:case 186:return stats.proc[current].instance;
    case 110:return 1;
    case 102:case 104:case 107:case 108:case 121:case 124:return 1000;
    case 105:case 106:case 113:case 114:case 117:case 119:case 122:case 123:return 0;
    case 115:return 0;
    case 118:case 120:
        if(!linux_range(b,12,1))return -14;
        *(u32*)b=*(u32*)(b+4)=*(u32*)(b+8)=1000;return 0;
    case 95:return 022;
    case 218:{ // set_tid_address
        (void)c;return stats.proc[current].instance;
    }
    case 273: // set_robust_list
        if(b && b<24)return -22;
        return 0;
    case 202:{ // futex: single-threaded process, WAIT behaves as spurious wake
        unsigned op=(unsigned)b&0x7f;
        if(op==1 || op==10){return 0;}
        if(op==0 || op==9){
            if(!linux_range(a,4,0))return -14;
            if(*(u32*)a!=(u32)c)return -11;
            return 0;
        }
        return -22;
    }
    case 96:{ // gettimeofday
        if(!linux_range(a,16,1))return -14;
        u64 now=linux_realtime();
        *(u64*)a=now;*(u64*)(a+8)=0;
        if(b && linux_range(b,8,1)){*(u32*)b=0;*(u32*)(b+4)=0;}
        return 0;
    }
    case 201:return (s64)linux_realtime();
    case 228:{ // clock_gettime
        if(!linux_range(b,16,1))return -14;
        u64 sec;u64 nsec;
        if(a==0){sec=linux_realtime();nsec=0;}
        else if(a<=8){sec=ticks/100;nsec=(u64)(ticks%100)*10000000ull;}
        else return -22;
        *(u64*)b=sec;*(u64*)(b+8)=nsec;return 0;
    }
    case 229:{ // clock_getres
        if(a>8)return -22;
        if(b){if(!linux_range(b,16,1))return -14;*(u64*)b=0;*(u64*)(b+8)=10000000ull;}
        return 0;
    }
    case 35:{ // nanosleep
        if(!linux_range(a,16,1))return -14;
        s64 sec=*(s64*)a,nsec=*(s64*)(a+8);
        if(sec<0 || nsec<0 || nsec>=1000000000ll)return -22;
        if(!l->waiting){
            u64 dt=(u64)sec*100+(u64)(nsec+9999999)/10000000;
            if(!dt)return 0;
            l->waiting=1;l->waitUntil=ticks+(unsigned)dt;
        }
        if(ticks<l->waitUntil)return linux_wait(f,35,l->waitUntil);
        l->waiting=0;
        if(b){if(linux_range(b,16,1)){*(u64*)b=0;*(u64*)(b+8)=0;}}
        return 0;
    }
    case 230:{ // clock_nanosleep
        if(!linux_range(c,16,1))return -14;
        s64 sec=*(s64*)c,nsec=*(s64*)(c+8);
        if(sec<0 || nsec<0 || nsec>=1000000000ll)return -22;
        if(!l->waiting){
            u64 until;
            if(b&1)until=(u64)sec*100+(u64)(nsec+9999999)/10000000; // absolute ticks
            else{
                u64 dt=(u64)sec*100+(u64)(nsec+9999999)/10000000;
                if(!dt)return 0;
                until=ticks+dt;
            }
            if(until<=ticks)return 0;
            l->waiting=1;l->waitUntil=(unsigned)until;
        }
        if(ticks<l->waitUntil)return linux_wait(f,230,l->waitUntil);
        l->waiting=0;
        if(a && f->r10){if(linux_range(f->r10,16,1)){*(u64*)f->r10=0;*(u64*)(f->r10+8)=0;}}
        return 0;
    }
    case 7:case 271:{ // poll / ppoll
        if(f->rax==7)return linux_poll_common(f,7,(int)b,a,0,(int)c,1);
        // ppoll(nfds, fds, timeout*, sigmask, sigsetsize)
        if(a>64)return -22;
        int ms=-1;
        if(c){
            if(!linux_range(c,16,0))return -14;
            s64 sec=*(s64*)c,nsec=*(s64*)(c+8);
            if(sec<0 || nsec<0 || nsec>=1000000000ll)return -22;
            u64 total=(u64)sec*1000+(u64)(nsec+999999)/1000000;
            ms=total>0x7fffffff?0x7fffffff:(int)total;
        }
        return linux_poll_common(f,271,(int)a,b,0,ms,c!=0);
    }
    case 23:{ // select
        u64 deadline=0;
        if(!l->waiting){
            if(f->r8){
                if(!linux_range(f->r8,16,0))return -14;
                s64 sec=*(s64*)f->r8,usec=*(s64*)(f->r8+8);
                if(sec<0 || usec<0 || usec>=1000000)return -22;
                if(!sec && !usec)deadline=ticks;
                else deadline=ticks+(unsigned)((u64)sec*100+(u64)(usec+9999)/10000);
            }
            l->waiting=1;l->waitUntil=(unsigned)deadline;
        }
        return linux_select_common(f,23,(int)a,b,c,f->r10,l->waitUntil);
    }
    case 270:{ // pselect6
        u64 deadline=0;
        if(!l->waiting){
            if(f->r8){
                if(!linux_range(f->r8,16,0))return -14;
                s64 sec=*(s64*)f->r8,nsec=*(s64*)(f->r8+8);
                if(sec<0 || nsec<0 || nsec>=1000000000ll)return -22;
                if(!sec && !nsec)deadline=ticks;
                else deadline=ticks+(unsigned)((u64)sec*100+(u64)(nsec+9999999)/10000000);
            }
            l->waiting=1;l->waitUntil=(unsigned)deadline;
        }
        return linux_select_common(f,270,(int)a,b,c,f->r10,l->waitUntil);
    }
    case 204:{ // sched_getaffinity
        if(b<8)return -22;
        if(!linux_range(c,b,1))return -14;
        zero_bytes((void*)c,b);*(u64*)c=1;return 8;
    }
    case 203:return 0;
    case 143:{
        if(!linux_range(b,4,1))return -14;*(u32*)b=0;return 0;
    }
    case 144:return 0;
    case 145:return 0;
    case 24:return 0;
    case 99:{ // sysinfo
        if(!linux_range(a,112,1))return -14;
        u8 *q=(void*)a;zero_bytes(q,112);
        *(s64*)(q+0)=ticks/100;
        u64 total=(u64)mem_total_kb*1024;
        *(u64*)(q+32)=total;
        u64 used=(u64)stats.memUsedKB*1024;
        *(u64*)(q+40)=used<total?total-used:0;
        unsigned n=0;for(int k=0;k<COUNT;k++)if(tasks[k].alive)n++;
        *(u16*)(q+80)=(u16)n;*(u32*)(q+88)=1;
        return 0;
    }
    case 97:case 160:
        if(f->rax==97){
            if(!linux_range(b,16,1))return -14;
            linux_rlimit((int)a,(u64*)b);return 0;
        }
        return 0;
    case 302:{ // prlimit64
        if(f->r10){
            if(!linux_range(f->r10,16,1))return -14;
            linux_rlimit((int)b,(u64*)f->r10);
        }
        (void)c;return 0;
    }
    case 13:{ // rt_sigaction
        if(c && linux_range(c,32,1))zero_bytes((void*)c,32);
        (void)b;return 0;
    }
    case 14:{ // rt_sigprocmask
        if(c && linux_range(c,8,1))zero_bytes((void*)c,8);
        (void)b;return 0;
    }
    case 131:{ // sigaltstack
        if(b && linux_range(b,24,1))zero_bytes((void*)b,24);
        return 0;
    }
    case 127:{ // rt_sigpending
        if(a && linux_range(a,8,1))zero_bytes((void*)a,8);
        return 0;
    }
    case 157:return 0; // prctl
    case 62:case 200:case 234:return 0; // kill / tkill / tgkill ignored
    case 309:{ // getcpu
        if(a && linux_range(a,4,1))*(u32*)a=0;
        if(b && linux_range(b,4,1))*(u32*)b=0;
        return 0;
    }
    case 318:{ // getrandom
        if(c&~7u)return -22;
        if(!b)return 0;
        if(!linux_range(a,b,1))return -14;
        for(u64 k=0;k<b;k++){unsigned x=linux_rand(l);((u8*)a)[k]=(u8)x;}
        return (s64)b;
    }
    case 79:{ // getcwd
        unsigned n=0;while(l->cwd[n] && n+1<sizeof l->cwd)n++;
        if(b<n+1 || !linux_range(a,b,1))return -34;
        copy((void*)a,l->cwd,n+1);return (s64)n+1;
    }
    case 80:{ // chdir
        unsigned node;
        int rc=linux_resolve(-100,a,0,&node,0);if(rc)return rc;
        if(fs_table(0,node,&listing)<0)return -20;
        char tmp[96];unsigned n=0;int ok=1;
        for(unsigned k=0;k<95;k++){
            if(!linux_range(a+k,1,0)){ok=0;break;}
            char ch=*(char*)(a+k);if(!ch)break;
            if(ch=='\\')ch='/';
            tmp[n++]=ch;
        }
        if(!ok)return -14;
        tmp[n]=0;
        if(!n){tmp[0]='.';tmp[1]=0;n=1;}
        if(tmp[0]=='/'){if(n>=95)return -36;for(unsigned k=0;k<=n;k++)l->cwd[k]=tmp[k];}
        else{
            unsigned cl=0;while(l->cwd[cl])cl++;
            if(cl+n+(cl>1?1:0)>=95)return -36;
            if(cl==1)l->cwd[0]='/';
            if(cl>1)l->cwd[cl++]='/';
            for(unsigned k=0;k<n;k++)l->cwd[cl++]=tmp[k];
            l->cwd[cl]=0;
        }
        l->cwdNode=node;return 0;
    }
    case 81:{ // fchdir
        if(!fd || !fd->dir)return -20;
        l->cwdNode=fd->inode;return 0;
    }
    case 89:case 267:{ // readlink / readlinkat
        u64 path= f->rax==89?a:b, buf= f->rax==89?b:c, size= f->rax==89?c:f->r10;
        char target[96];unsigned n=0;int ok=0;
        const char *exe=images[current].path;
        // /proc/self/exe and /proc/self/cwd are synthesized.
        char pth[64];unsigned pn=0;
        if(!linux_range(path,1,0))return -14;
        for(;pn<63;pn++){if(!linux_range(path+pn,1,0))return -14;pth[pn]=*(char*)(path+pn);if(!pth[pn])break;}
        pth[pn]=0;
        if(device_path(pth,"/proc/self/exe")){for(;exe[n];n++)target[n]=exe[n];ok=1;}
        else if(device_path(pth,"/proc/self/cwd")){for(;l->cwd[n];n++)target[n]=l->cwd[n];ok=1;}
        if(!ok)return -22;
        if(n>size)n=(unsigned)size;
        if(!linux_range(buf,n,1))return -14;
        copy((void*)buf,target,n);return (s64)n;
    }
    case 137:case 138:{ // statfs / fstatfs
        u64 out=b;
        if(!linux_range(out,120,1))return -14;
        Volume v;zero_bytes((void*)out,120);
        if(fs_stat(0,&v)<0)return -5;
        u64 *q=(u64*)out;
        q[0]=0x2011BAB0ull;q[1]=v.sectorSize?4096:4096;
        q[2]=v.dataSectors;q[3]=v.freeSectors;q[4]=v.freeSectors;
        q[5]=v.inodes;q[6]=v.inodes>v.usedInodes?v.inodes-v.usedInodes:0;
        q[8]=255;q[9]=4096;
        return 0;
    }
    case 82:case 83:case 84:case 87:case 258:case 263:case 264:case 316:
    case 76:case 77:case 88:case 90:case 91:case 92:case 93:case 94:
        (void)b;(void)c;return -30;
    case 63:{
        if(!linux_range(a,390,1))return -14;
        static const char *v[]={"Statky","statky","0.5","Linux ABI","x86_64",""};
        for(int j=0;j<6;j++){
            char *q=(void*)(a+65*j);
            for(int k=0;k<65;k++)q[k]=0;
            for(int k=0;v[j][k];k++)q[k]=v[j][k];
        }
        return 0;
    }
    case 16:return fd && fd->device==1?fb_ioctl(b,c):-25;
    default:return -38;
    }
}
