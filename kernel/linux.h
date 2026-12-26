// Linux x86-64 user ABI. Compiled inside core.c to share task and scheduler state.
// The initial single-CPU implementation uses one terminal ring and a private,
// read-only /Linux tree. It grants no native capabilities to the ELF process.
typedef struct { unsigned inode,pos,open,dir,device,writable,nonblock; } LinuxFile;
enum { LINUX_FILES=32 };
typedef struct { unsigned brk,heap,map,fs,base,click,remaining; LinuxFile files[LINUX_FILES]; } LinuxState;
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
static void linux_start(unsigned i,Task *p,Frame *f,u32 dst){
    linux_install_vm(i);
    LinuxState *l=&linux_state[i];
    image_directory(i,l->base,(l->map-l->base)/4096,1);
    // The last MiB of the native slab backs the stack above a guard page.
    for(unsigned j=0;j<=SLAB_PAGES;j++)p->pt[j]=0;
    for(unsigned j=SLAB_PAGES+1;j<1024;j++)p->pt[j]=(slab_base(i)+4096*j)|7ull|vm_nx;
    l->heap=l->brk=l->base+loaded_linux;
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
    stack[a++]=31;stack[a++]=stack[1];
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
        if(device_path(path,"/dev/fb0"))*device=1;
        if(device_path(path,"/dev/input/event0"))*device=2;
        if(*device){*result=0;return 0;}
    }
    if(!n && !empty)return -2;
    if(fs_lookup(0,"/Linux",&root)<0)return -2;
    unsigned node=root;
    if(*path!='/' && dirfd!=-100){
        LinuxFile *f=linux_fd((unsigned)dirfd);
        if(!f)return -9;
        if(!f->dir && n)return -20;
        node=f->inode;
        if(!fs_in_subtree(0,node,root))return -13;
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
    if(dev!=1 && (flags&(3|64|512|1024)))return -30;
    if((flags&3)==3)return -22;
    LinuxFile *files=linux_state[current].files;
    for(int k=0;k<LINUX_FILES;k++)if(!files[k].open){
        int dir=!dev && fs_table(0,node,&listing)==0;
        if((flags&65536) && !dir)return -20;
        files[k]=(LinuxFile){node,0,1,dir,dev,!!(flags&3),!!(flags&2048)};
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
        logline(a?"ELF exit nonzero":"ELF exit 0");return 0;
    case 1:if(fd && fd->device==1)return fb_write(fd,b,c);return linux_write(a,b,c);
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
    case 3:if(!fd)return -9;fd->open=0;return 0;
    case 0:case 17:case 19:case 295:{
        int vector=f->rax==19 || f->rax==295;
        int positioned=f->rax==17 || f->rax==295;
        if(!a)return positioned?-29:0; // stdin has no seekable backing
        if(!fd)return -9;
        if(fd->device==2 && !f->rax)return pointer_read(f,fd,b,c);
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
        for(unsigned i=0;i<144;i++)((u8*)b)[i]=0;
        *(u64*)b=1;*(u64*)(b+8)=tty?1:node;*(u64*)(b+16)=1;
        *(u32*)(b+24)=tty?0020600:dir?0040555:0100555;
        *(u32*)(b+28)=*(u32*)(b+32)=1000;
        *(u64*)(b+48)=size;*(u64*)(b+56)=4096;*(u64*)(b+64)=(size+511)/512;
        return 0;
    }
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
    case 102:case 104:case 107:case 108:return 1000;
    case 79:if(b<2)return -34;if(!linux_range(a,2,1))return -14;copy((void*)a,"/",2);return 2;
    case 63:{
        if(!linux_range(a,390,1))return -14;
        const char *v[]={"Statky","statky","0.5","Linux ABI","x86_64",""};
        for(int j=0;j<6;j++){
            char *q=(void*)(a+65*j);
            for(int k=0;k<65;k++)q[k]=0;
            for(int k=0;v[j][k];k++)q[k]=v[j][k];
        }
        return 0;
    }
    case 228:
        if(a!=1 && a!=7)return -22;
        if(!linux_range(b,16,1))return -14;
        *(u64*)b=ticks/100;*(u64*)(b+8)=ticks%100*10000000;return 0;
    case 16:return fd && fd->device==1?fb_ioctl(b,c):-25;
    default:return -38;
    }
}
