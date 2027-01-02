// Linux x86-64 user ABI. Compiled inside core.c to share task and scheduler state.
// The initial single-CPU implementation uses one terminal ring and a private,
// read-only /Linux tree. It grants no native capabilities to the ELF process.
typedef struct { unsigned inode,pos; u8 open,dir,device,writable,nonblock,lock; unsigned description; } LinuxFile;
static unsigned linux_description;
typedef struct { u64 hash; unsigned used,size,seals,anon,maps,fdless,unlinked; } LinuxShm;
typedef struct { unsigned used,peer,head,tail; } LinuxSock;
typedef struct { u32 fd,events; u64 data; } LinuxEpItem;
typedef struct { u8 used,n; LinuxEpItem it[16]; } LinuxEpoll;
enum { LINUX_FILES=128, SOCK_COUNT=64, SOCK_CAP=8192, EFD_COUNT=64, EPOLL_COUNT=8 };
static LinuxSock sockets[SOCK_COUNT];
static u8 linux_sockbuf[SOCK_COUNT][SOCK_CAP] __attribute__((section(".linuxvm")));
enum { X_CLIENTS=8 };
typedef struct { u32 id,selected[X_CLIENTS]; u16 w,h,border; u8 cls,mapped,owner,painted; } XWin;
typedef struct { unsigned slot,have,start,end,ready,seq,win,gc,w,h,mapped,mask,qi; u32 gcs[4]; u8 ngc; } XClient;
typedef struct { unsigned userns,sid,pgid,nullstdio,nnp; XClient x[X_CLIENTS]; XWin wins[12]; u8 nwin,pointer_inside; u16 pointer_x,pointer_y; u32 input_win; u64 mask,ignored; unsigned brk,heap,map,fs,base,click,remaining,closed_stdio; LinuxFile files[LINUX_FILES]; u8 cloexec[LINUX_FILES]; u64 sigact[65]; LinuxShm shm[16]; unsigned shm_seq; u32 efd[EFD_COUNT]; u8 efd_used[EFD_COUNT]; LinuxEpoll ep[EPOLL_COUNT]; unsigned bundle,libs,libTable; } LinuxState;
static LinuxState linux_state[COUNT] __attribute__((section(".linuxvm")));
enum { SHM_SLOTS=16, SHM_MAX_PAGES=1024 };
static u64 shm_pages[SHM_SLOTS][SHM_MAX_PAGES] __attribute__((section(".linuxvm")));
static int linux_epoll_eval(LinuxState*,unsigned,u64,unsigned);
// Per-thread scheduler wait state. kind: 0 runnable, 1 futex, 2 nanosleep,
// 3 sched_yield. Futex words belong to the thread's address-space owner.
static u64 linux_tid[COUNT],clear_tid[COUNT],wait_addr[COUNT],robust_head[COUNT];
static u32 wait_bits[COUNT];
static unsigned wait_deadline[COUNT];
static unsigned poll_deadline[COUNT],ep_deadline[COUNT],retry_nr[COUNT];
static void socket_collect(void);
static void ln_service(void);
static u8 wait_kind[COUNT];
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
static int linux_random(u8 *out,unsigned n){
    unsigned a,b,c,d;
    asm volatile("cpuid":"=a"(a),"=b"(b),"=c"(c),"=d"(d):"a"(1));
    if(!(c&(1u<<30)))return 0;
    while(n){
        u64 value;u8 ok;
        for(unsigned tries=0;;tries++){
            asm volatile("rdrand %0; setc %1":"=&r"(value),"=qm"(ok)::"cc");
            if(ok)break;
            if(tries==9)return 0;
        }
        unsigned len=n<8?n:8;copy(out,&value,len);out+=len;n-=len;
    }
    return 1;
}
// Copied before staging an exec image. Only one syscall runs at a time.
static struct { unsigned active,argc,envc,size,off[64];char data[900]; } exec_args;
static s64 linux_exec(u64 path,u64 argv,u64 env);
static struct {unsigned size;char text[900];} proc_args[COUNT] VM_DATA;
static void linux_start(unsigned i,Task *p,Frame *f,u32 dst){
    linux_install_vm(i);
    bundle_start(i);
    LinuxState *l=&linux_state[i];
    linux_fs[i]=0;
    linux_tid[i]=stats.proc[i].instance;
    l->sid=l->pgid=1;
    image_directory(i,l->base,(l->map-l->base)/4096,1);
    // The last MiB of the native slab backs the stack above a guard page.
    for(unsigned j=0;j<=SLAB_PAGES;j++)p->pt[j]=0;
    for(unsigned j=SLAB_PAGES+1;j<1024;j++)p->pt[j]=(slab_base(i)+4096*j)|7ull|vm_nx;
    l->heap=l->brk=l->base+loaded_linux;
    char *text=(char*)(dst+SIZE-1024);
    u64 *stack=(u64*)(dst+SIZE-2048);
    unsigned pos=0,argc=0;
    unsigned a;
    if(exec_args.active){
        copy(text,exec_args.data,exec_args.size);
        stack[0]=argc=exec_args.argc;
        a=1;
        for(unsigned k=0;k<argc;k++)stack[a++]=BASE+SIZE-1024+exec_args.off[k];
        stack[a++]=0;
        for(unsigned k=0;k<exec_args.envc;k++)stack[a++]=BASE+SIZE-1024+exec_args.off[argc+k];
    }else{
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
        a=argc+1;
        stack[a++]=0; // argv terminator
        static const char *const envs[]={
            "HOME=/home/user","TMPDIR=/tmp","XDG_RUNTIME_DIR=/tmp",
            "XDG_CONFIG_HOME=/home/user/.config","XDG_CACHE_HOME=/home/user/.cache",
            "DISPLAY=:0","PATH=/usr/bin:/bin","LANG=C","USER=user"
        };
        for(unsigned e=0;e<sizeof envs/sizeof envs[0];e++){
            stack[a++]=BASE+SIZE-1024+pos;
            for(const char *q=envs[e];*q && pos<900;)text[pos++]=*q++;
            text[pos++]=0;
        }
    }
    unsigned size=0;
    for(unsigned k=1;k<=argc;k++){
        const char *arg=text+(stack[k]-(BASE+SIZE-1024));
        do{proc_args[i].text[size++]=*arg;}while(*arg++);
    }
    proc_args[i].size=size;
    stack[a++]=0; // envp terminator
    extern u64 linux_phdr,linux_entry_va;
    extern unsigned linux_phnum,linux_at_base;
    if(linux_phdr){
        stack[a++]=3;stack[a++]=linux_phdr;stack[a++]=4;stack[a++]=56;
        stack[a++]=5;stack[a++]=linux_phnum;
    }
    if(linux_random((u8*)text+960,16)){
        stack[a++]=25;stack[a++]=BASE+SIZE-64;
    }
    char *plat=text+944; // BASE+SIZE-80
    static const char plat_s[]="x86_64";
    for(int k=0;k<7;k++)plat[k]=plat_s[k];
    stack[a++]=15;stack[a++]=BASE+SIZE-80;   // AT_PLATFORM
    stack[a++]=16;stack[a++]=0;              // AT_HWCAP
    stack[a++]=23;stack[a++]=0;
    stack[a++]=17;stack[a++]=100;
    stack[a++]=31;stack[a++]=stack[1];
    for(unsigned k=11;k<=14;k++){stack[a++]=k;stack[a++]=1000;}
    stack[a++]=6;stack[a++]=4096;stack[a++]=9;stack[a++]=linux_entry_va;
    stack[a++]=7;stack[a++]=linux_at_base;
    stack[a++]=0;stack[a]=0;
    f->cs=0x3b;f->usp=BASE+SIZE-2048;
    request=10;tasks[0].sleeping=0;
}
static int linux_range(u64 a,u64 n,int write){
    unsigned m=MM(current);
    LinuxState *l=&linux_state[m];u64 *pt,base,top;
    if(a>=HIGH_LO && a<HIGH_HI){
        if(n>HIGH_HI-a)return 0;
        for(u64 j=a&~4095ull;j<a+n;j+=4096)if(!high_touch(j,write,0))return 0;
        return 1;
    }
    if(a>=VM_BASE && a<VM_END){pt=vm_pt[m];base=VM_BASE;top=VM_END;}
    else if(a>=STACK_BOTTOM && a<BASE+SIZE){pt=tasks[m].pt;base=BASE;top=BASE+SIZE;}
    else if(a>=l->base && a<l->map){pt=image_pt[m];base=l->base;top=l->map;}
    else return 0;
    if(n>top-a)return 0;
    unsigned bits=write?7:5;
    for(u64 i=a&~4095ull;i<a+n;i+=4096)
        if((pt[(i-base)>>12]&bits)!=bits){
            if(base!=PIE_BASE || !wide_page(m,(i-base)>>12,0,write?2:0))return 0;
        }
    return 1;
}
static int trace_has(const char *s,unsigned n,const char *t){
    unsigned m=0;while(t[m])m++;
    for(unsigned i=0;i+m<=n;i++){unsigned j=0;while(j<m&&s[i+j]==t[j])j++;if(j==m)return 1;}
    return 0;
}
static s64 linux_write(u64 fd,u64 a,u64 n){
    if((fd!=1 && fd!=2) || (linux_state[MM(current)].closed_stdio&(1u<<fd)))return -9;
    if(linux_state[MM(current)].nullstdio&(1u<<fd))return n;
    if(!linux_range(a,n,0))return -14;
#if 1
    if(fd==2 && n && n<1024){
        char trace[1024];copy(trace,(void*)a,n);trace[n]=0;
        if(!trace_has(trace,n,"render_text_harfbuzz") && !trace_has(trace,n,"TextRunHarfBuzz error"))logline(trace);
    }
#endif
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
    unsigned n=(unsigned)number;
    if(n<3 || n>=3+LINUX_FILES)return 0;
    LinuxFile *file=&linux_state[MM(current)].files[n-3];
    return file->open?file:0;
}
#include "linux_display.h"
#include "linux_x11.h"
#include "linux_ids.h"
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
    unsigned lib=bundle_find(path);if(lib){*result=lib;return 0;}
    if(fs_lookup(0,"/Linux",&root)<0)return -2;
    unsigned node=root;
    if(*path!='/' && dirfd!=-100){
        LinuxFile *f=linux_fd((unsigned)dirfd);
        if(!f)return -9;
        if(!f->dir && n)return -20;
        node=f->inode;
        // glibc checks an already opened library with newfstatat(AT_EMPTY_PATH).
        // Only that descriptor may bypass the ordinary /Linux subtree walk.
        if(!n && empty && !f->device && (node&BUNDLE_FILE)){
            if(!linux_disk_size(node))return -9;
            *result=node;return 0;
        }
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
static int linux_path_read(u64 ptr,char *buf,unsigned max){
    for(unsigned i=0;i<max;i++){
        if(!linux_range(ptr+i,1,0))return -14;
        char ch=*(volatile char*)(ptr+i);buf[i]=ch;
        if(!ch)return (int)i;
    }
    return -36;
}
static u64 linux_strhash(const char *s){
    u64 h=1469598103934665603ull;
    while(*s){h^=(u8)*s++;h*=1099511628211ull;}
    return h?h:1;
}
static int linux_shm_open(int dirfd,u64 ptr,u64 flags){
    (void)dirfd;
    char path[96];int len=linux_path_read(ptr,path,sizeof path);
    if(len<0)return len;
    if(!(path[0]=='/' && path[1]=='d' && path[2]=='e' && path[3]=='v' && path[4]=='/' &&
         path[5]=='s' && path[6]=='h' && path[7]=='m'))return -2;
    if(!path[8] || (path[8]=='/' && !path[9]))return -21;
    if(path[8]!='/')return -2;
    LinuxState *L=&linux_state[MM(current)];
    u64 h=linux_strhash(path);int slot=-1;
    for(unsigned k=0;k<16;k++)if(L->shm[k].used && L->shm[k].hash==h){slot=(int)k;break;}
    if(slot<0){
        if(!(flags&64))return -2;
        for(unsigned k=0;k<16;k++)if(!L->shm[k].used){slot=(int)k;break;}
        if(slot<0)return -24;
        L->shm[slot]=(LinuxShm){h,1,0,1,0,0,0,0};
    }
    if((flags&3)==3)return -22;
    LinuxFile *files=L->files;
    for(int k=0;k<LINUX_FILES;k++)if(!files[k].open){
        files[k]=(LinuxFile){(unsigned)slot,0,1,0,3,!!(flags&3),!!(flags&2048),0,0};
        return k+3;
    }
    return -24;
}
// Tiny writable ramfs for Chrome's profile/temp directories. Read-only files
// still come from the mounted /Linux tree; only user-writable roots live here.
enum { RAMFS_NODES=256, RAMFS_BLOCKS=1800, RAMFS_BS=254 };
typedef struct { u32 parent,first,size; u8 used,type; u16 mode; char name[48]; } RamNode;
typedef struct { u16 next; u8 data[RAMFS_BS]; } RamBlock;
static RamNode ramfs_nodes[RAMFS_NODES] __attribute__((section(".linuxvm")));
static RamBlock ramfs_blocks[RAMFS_BLOCKS] __attribute__((section(".linuxvm")));
static u16 ramfs_free,ramfs_new_mode=0755;
static u8 ramfs_ready;
static void ramfs_init(void){
    if(ramfs_ready)return;
    for(unsigned i=0;i<RAMFS_NODES;i++)ramfs_nodes[i].used=0;
    for(unsigned i=0;i<RAMFS_BLOCKS;i++)ramfs_blocks[i].next=0;
    for(unsigned i=1;i<RAMFS_BLOCKS;i++)ramfs_blocks[i].next=(u16)(i+1<RAMFS_BLOCKS?i+1:0);
    ramfs_free=1;
    ramfs_nodes[0].parent=0;ramfs_nodes[0].first=0;ramfs_nodes[0].size=0;ramfs_nodes[0].used=1;ramfs_nodes[0].type=1;ramfs_nodes[0].mode=0755;
    ramfs_nodes[0].name[0]='/';ramfs_nodes[0].name[1]=0;
    static const char *const names[4]={"homeuser","tmp","run","vartmp"};
    for(unsigned r=1;r<=4;r++){
        ramfs_nodes[r].used=1;ramfs_nodes[r].type=1;ramfs_nodes[r].parent=0;ramfs_nodes[r].size=0;ramfs_nodes[r].first=0;ramfs_nodes[r].mode=(u16)(r==2?01777:0755);
        unsigned j=0;for(;names[r-1][j];j++)ramfs_nodes[r].name[j]=names[r-1][j];ramfs_nodes[r].name[j]=0;
    }
    ramfs_ready=1;
}
static int ramfs_starts(const char *p,const char *r){
    while(*r && *p==*r){p++;r++;}
    return !*r && (*p==0 || *p=='/');
}
static unsigned ramfs_root_for(const char *p,const char **sub){
    if(ramfs_starts(p,"/home/user")){*sub=p+10;return 1;}
    if(ramfs_starts(p,"/tmp")){*sub=p+4;return 2;}
    if(ramfs_starts(p,"/run")){*sub=p+4;return 3;}
    if(ramfs_starts(p,"/var/tmp")){*sub=p+8;return 4;}
    return 0;
}
static unsigned ramfs_alloc_block(void){
    if(!ramfs_free)return 0;
    unsigned k=ramfs_free;ramfs_free=ramfs_blocks[k].next;
    ramfs_blocks[k].next=0;
    for(unsigned i=0;i<RAMFS_BS;i++)ramfs_blocks[k].data[i]=0;
    return k;
}
static void ramfs_free_chain(unsigned k){
    while(k){
        unsigned n=ramfs_blocks[k].next;
        ramfs_blocks[k].next=ramfs_free;ramfs_free=(u16)k;k=n;
    }
}
static unsigned ramfs_block_at(RamNode *rn,unsigned off,int alloc){
    if(off>=RAMFS_BLOCKS-1)return 0;
    if(!rn->first){
        if(!alloc)return 0;
        rn->first=ramfs_alloc_block();if(!rn->first)return 0;
    }
    unsigned k=rn->first;
    for(unsigned i=0;i<off;i++){
        if(!ramfs_blocks[k].next){
            if(!alloc)return 0;
            unsigned nb=ramfs_alloc_block();if(!nb)return 0;
            ramfs_blocks[k].next=(u16)nb;
        }
        k=ramfs_blocks[k].next;
    }
    return k;
}
static int ramfs_name_eq(const RamNode *n,const char *s,unsigned len){
    unsigned i=0;
    for(;i<len;i++)if(n->name[i]!=s[i])return 0;
    return n->name[i]==0;
}
static int ramfs_make_node(unsigned parent,const char *s,unsigned len,u8 type,unsigned *out){
    if(len>=48)return -36;
    unsigned idx=RAMFS_NODES;
    for(unsigned i=1;i<RAMFS_NODES;i++)if(!ramfs_nodes[i].used){idx=i;break;}
    if(idx==RAMFS_NODES)return -28;
    RamNode *n=&ramfs_nodes[idx];n->parent=parent;n->first=0;n->size=0;n->used=1;n->type=type;
    n->mode=(u16)((ramfs_new_mode&0777)?(ramfs_new_mode&0777):(type==3||type==4?0777:type==1?0755:0644));
    for(unsigned i=0;i<len;i++)n->name[i]=s[i];n->name[len]=0;
    *out=idx;return 0;
}
static int ramfs_path(const char *path,int create,u8 leaf_type,unsigned *out){
    const char *sub;unsigned root=ramfs_root_for(path,&sub);
    if(!root)return -2;
    ramfs_init();
    unsigned cur=root;const char *p=sub;
    if(!*p){*out=cur;return 0;}
    for(;;){
        while(*p=='/')p++;
        if(!*p){*out=cur;return 0;}
        const char *s=p;while(*p && *p!='/')p++;unsigned len=(unsigned)(p-s);
        if(len==1 && s[0]=='.')continue;
        if(len==2 && s[0]=='.' && s[1]=='.'){
            if(cur>4)cur=ramfs_nodes[cur].parent;
            continue;
        }
        unsigned found=RAMFS_NODES;
        for(unsigned i=1;i<RAMFS_NODES;i++)if(ramfs_nodes[i].used && ramfs_nodes[i].parent==cur && ramfs_name_eq(&ramfs_nodes[i],s,len)){found=i;break;}
        int last=1;const char *q=p;while(*q=='/')q++;if(*q)last=0;
        if(found==RAMFS_NODES){
            if(!create)return -2;
            int rc=ramfs_make_node(cur,s,len,last?leaf_type:1,&found);
            if(rc)return rc;
        }else if(!last && ramfs_nodes[found].type!=1)return -20;
        cur=found;
        if(last){*out=cur;return 0;}
    }
}
static unsigned ramfs_node_size(unsigned idx){return idx<RAMFS_NODES && ramfs_nodes[idx].used?ramfs_nodes[idx].size:0;}
static s64 linux_ramfs_read(LinuxFile *fd,u64 ptr,u64 len,u64 pos){
    if(fd->inode>=RAMFS_NODES || !ramfs_nodes[fd->inode].used)return -9;
    RamNode *n=&ramfs_nodes[fd->inode];
    if(pos>=n->size)return 0;
    if(len>n->size-pos)len=n->size-pos;
    if(len>16384)len=16384;
    if(!linux_range(ptr,len,1))return -14;
    for(u64 i=0;i<len;){
        u64 at=pos+i;unsigned bi=(unsigned)(at/RAMFS_BS),bo=(unsigned)(at%RAMFS_BS);
        unsigned k=ramfs_block_at(n,bi,0);
        u64 chunk=len-i;if(chunk>RAMFS_BS-bo)chunk=RAMFS_BS-bo;
        if(k)copy((void*)(ptr+i),ramfs_blocks[k].data+bo,chunk);
        else for(u64 j=0;j<chunk;j++)((u8*)ptr)[i+j]=0;
        i+=chunk;
    }
    return (s64)len;
}
static s64 linux_ramfs_write(LinuxFile *fd,u64 ptr,u64 len){
    if(fd->inode>=RAMFS_NODES || !ramfs_nodes[fd->inode].used)return -9;
    RamNode *n=&ramfs_nodes[fd->inode];
    if(n->type!=2 || !fd->writable)return -9;
    if(len>16384)len=16384;
    if(!linux_range(ptr,len,0))return -14;
    u64 pos=fd->pos;u64 done=0;
    while(done<len){
        u64 at=pos+done;unsigned bi=(unsigned)(at/RAMFS_BS),bo=(unsigned)(at%RAMFS_BS);
        unsigned k=ramfs_block_at(n,bi,1);if(!k)return done?(s64)done:-28;
        u64 chunk=len-done;if(chunk>RAMFS_BS-bo)chunk=RAMFS_BS-bo;
        for(u64 j=0;j<chunk;j++)ramfs_blocks[k].data[bo+j]=((const u8*)ptr)[done+j];
        done+=chunk;
    }
    if(pos+done>n->size)n->size=(u32)(pos+done);
    fd->pos=(u32)(pos+done);
    return (s64)done;
}
static int ramfs_set_bytes(unsigned idx,const char *s,unsigned len){
    if(idx>=RAMFS_NODES || !ramfs_nodes[idx].used)return -9;
    RamNode *n=&ramfs_nodes[idx];
    if(n->first){ramfs_free_chain(n->first);n->first=0;}
    n->size=0;
    for(unsigned done=0;done<len;){
        unsigned bi=done/RAMFS_BS,bo=done%RAMFS_BS;
        unsigned k=ramfs_block_at(n,bi,1);if(!k)return -28;
        unsigned chunk=len-done;if(chunk>RAMFS_BS-bo)chunk=RAMFS_BS-bo;
        for(unsigned j=0;j<chunk;j++)ramfs_blocks[k].data[bo+j]=(u8)s[done+j];
        done+=chunk;
    }
    n->size=len;return 0;
}
static void ramfs_truncate(unsigned idx,u32 size){
    if(idx>=RAMFS_NODES || !ramfs_nodes[idx].used || ramfs_nodes[idx].type!=2)return;
    RamNode *n=&ramfs_nodes[idx];
    if(size<n->size && n->first){ramfs_free_chain(n->first);n->first=0;}
    n->size=size;
}
static void ramfs_stat_fill(unsigned idx,u64 b){
    RamNode *n=&ramfs_nodes[idx];
    for(unsigned i=0;i<144;i++)((u8*)b)[i]=0;
    *(u64*)b=1;*(u64*)(b+8)=0x40000000ull+idx;*(u64*)(b+16)=1;
    *(u32*)(b+24)=n->type==1?(0040000u|n->mode):n->type==3?0120777:n->type==4?(0140000u|n->mode):(0100000u|n->mode);
    *(u32*)(b+28)=visible_id(linux_state+MM(current),0);*(u32*)(b+32)=visible_id(linux_state+MM(current),1);
    *(u64*)(b+48)=n->size;*(u64*)(b+56)=4096;*(u64*)(b+64)=(n->size+511)/512;
}
static s64 ramfs_getdents(LinuxFile *fd,u64 b,u64 c){
    if(fd->inode>=RAMFS_NODES || ramfs_nodes[fd->inode].type!=1)return -20;
    if(!linux_range(b,c,1))return -14;
    unsigned done=0;
    for(unsigned idx=fd->pos;idx<RAMFS_NODES;idx++){
        RamNode *e=&ramfs_nodes[idx];
        if(!e->used || e->parent!=fd->inode)continue;
        unsigned n=0;while(e->name[n])n++;
        unsigned len=(20+n+7)&~7u;
        if(len>c-done){if(!done)return -22;break;}
        u8 *q=(void*)(b+done);
        for(unsigned j=0;j<len;j++)q[j]=0;
        *(u64*)q=0x40000000ull+idx;*(u64*)(q+8)=idx+1;*(u16*)(q+16)=len;
        q[18]=e->type==1?4:e->type==3?10:e->type==4?12:8;copy(q+19,e->name,n);
        done+=len;fd->pos=idx+1;
    }
    return (s64)done;
}
// Defer reuse of an unlinked inode until the last open descriptor closes.
static void ramfs_collect(unsigned idx){
    if(idx<=4 || idx>=RAMFS_NODES || !ramfs_nodes[idx].used || ramfs_nodes[idx].parent!=RAMFS_NODES)return;
    for(unsigned m=0;m<COUNT;m++)if(linux_state[m].brk){
        LinuxFile *files=linux_state[m].files;
        for(unsigned j=0;j<LINUX_FILES;j++)if(files[j].open && files[j].device==6 && files[j].inode==idx)return;
    }
    if(ramfs_nodes[idx].first)ramfs_free_chain(ramfs_nodes[idx].first);
    ramfs_nodes[idx]=(RamNode){0};
}
static int ramfs_unlink(unsigned idx,int dir){
    if(idx<1 || idx>=RAMFS_NODES || !ramfs_nodes[idx].used)return -2;
    if(idx<=4)return -16;
    if(dir && ramfs_nodes[idx].type!=1)return -20;
    if(!dir && ramfs_nodes[idx].type==1)return -21;
    if(ramfs_nodes[idx].type==1){
        for(unsigned i=1;i<RAMFS_NODES;i++)if(ramfs_nodes[i].used && ramfs_nodes[i].parent==idx)return -39;
    }
    ramfs_nodes[idx].parent=RAMFS_NODES;
    ramfs_collect(idx);
    return 0;
}
static int ramfs_rename_node(unsigned oldidx,unsigned newparent,const char *name,unsigned len,int flags){
    if(oldidx<=4 || oldidx>=RAMFS_NODES || !ramfs_nodes[oldidx].used)return -2;
    if(newparent>=RAMFS_NODES || !ramfs_nodes[newparent].used || ramfs_nodes[newparent].type!=1)return -20;
    if(!len || len>=48)return len?-36:-22;
    if(name[0]=='.' && (len==1 || (len==2 && name[1]=='.')))return -22;
    if(ramfs_nodes[oldidx].parent==newparent && ramfs_name_eq(&ramfs_nodes[oldidx],name,len))return 0;
    if(ramfs_nodes[oldidx].type==1){
        unsigned cur=newparent;
        while(cur>4 && cur<RAMFS_NODES && ramfs_nodes[cur].used){
            if(cur==oldidx)return -22;
            cur=ramfs_nodes[cur].parent;
        }
    }
    unsigned dst=0;
    for(unsigned i=1;i<RAMFS_NODES;i++)if(ramfs_nodes[i].used && ramfs_nodes[i].parent==newparent && ramfs_name_eq(&ramfs_nodes[i],name,len)){dst=i;break;}
    if(dst && (flags&1))return -17;
    if(dst && dst!=oldidx){
        if(ramfs_nodes[oldidx].type==1){
            if(ramfs_nodes[dst].type!=1)return -20;
            int rc=ramfs_unlink(dst,1);if(rc)return rc;
        }else{
            if(ramfs_nodes[dst].type==1)return -21;
            int rc=ramfs_unlink(dst,0);if(rc)return rc;
        }
    }
    RamNode *src=&ramfs_nodes[oldidx];
    src->parent=newparent;
    for(unsigned i=0;i<len;i++)src->name[i]=name[i];
    src->name[len]=0;
    return 0;
}
static int ramfs_rename_paths(const char *oldp,const char *newp,u64 flags){
    if(flags&~1ull)return -22;
    unsigned oi;int rc=ramfs_path(oldp,0,2,&oi);if(rc)return rc;
    int slash=-1;for(int i=0;newp[i];i++)if(newp[i]=='/')slash=i;
    if(slash<0)return -22;
    char parent[96];
    if(slash==0){parent[0]='/';parent[1]=0;}
    else{
        if(slash>=(int)sizeof parent)return -36;
        for(int i=0;i<slash;i++)parent[i]=newp[i];parent[slash]=0;
    }
    const char *leaf=newp+slash+1;unsigned ll=0;while(leaf[ll])ll++;
    if(!ll)return -22;
    unsigned pi;rc=ramfs_path(parent,0,1,&pi);if(rc)return rc;
    if(ramfs_nodes[pi].type!=1)return -20;
    return ramfs_rename_node(oi,pi,leaf,ll,(int)flags);
}
static int ramfs_node_path(unsigned idx,char *out,unsigned max){
    char parts[8][48];unsigned np=0,cur=idx;
    while(cur>4 && np<8 && cur<RAMFS_NODES && ramfs_nodes[cur].used){
        unsigned l=0;while(l<47 && ramfs_nodes[cur].name[l]){parts[np][l]=ramfs_nodes[cur].name[l];l++;}parts[np][l]=0;
        np++;cur=ramfs_nodes[cur].parent;
    }
    if(cur>4)return -2;
    const char *base=cur==1?"/home/user":cur==2?"/tmp":cur==3?"/run":cur==4?"/var/tmp":"";
    unsigned pos=0;for(unsigned i=0;base[i];i++){if(pos>=max-1)return -36;out[pos++]=base[i];}
    while(np){np--;if(pos>=max-1)return -36;out[pos++]='/';for(unsigned i=0;parts[np][i];i++){if(pos>=max-1)return -36;out[pos++]=parts[np][i];}}
    out[pos]=0;return (int)pos;
}
static int ramfs_at_path(int dirfd,const char *path,char *out,unsigned max){
    if(path[0]=='/' || dirfd<3)return 0;
    LinuxState *L=&linux_state[MM(current)];
    int fi=dirfd-3;if(fi<0 || fi>=LINUX_FILES || !L->files[fi].open || L->files[fi].device!=6)return 0;
    unsigned ino=L->files[fi].inode;if(ino>=RAMFS_NODES || !ramfs_nodes[ino].used || ramfs_nodes[ino].type!=1)return 0;
    char base[80];int bl=ramfs_node_path(ino,base,sizeof base);if(bl<0)return 0;
    unsigned pos=0;for(int i=0;i<bl && pos<max-1;i++)out[pos++]=base[i];
    if(pos && out[pos-1]!='/'){if(pos>=max-1)return 0;out[pos++]='/';}
    unsigned i=0;for(;path[i];i++){if(pos>=max-1)return 0;out[pos++]=path[i];}
    out[pos]=0;return 1;
}
#include "linux_proc.h"
static int linux_open_impl(int dirfd,u64 ptr,u64 flags,u64 mode){
    char full[96];int n=linux_path_read(ptr,full,sizeof full);
    if(n<0)return n;
    if(device_path(full,"/dev/null")){
        LinuxFile *files=linux_state[MM(current)].files;
        for(unsigned j=0;j<LINUX_FILES;j++)if(!files[j].open){
            files[j]=(LinuxFile){0,0,1,0,10,!!(flags&3),0,0,0};return j+3;
        }
        return -24;
    }
    if(device_path(full,"/proc/self/cmdline") || device_path(full,"/proc/self/status")){
        if(flags&3)return -13;
        LinuxState *l=linux_state+MM(current);
        for(unsigned j=0;j<LINUX_FILES;j++)if(!l->files[j].open){
            l->files[j]=(LinuxFile){device_path(full,"/proc/self/status"),0,1,0,12,0,0,0,0};return j+3;
        }
        return -24;
    }
    if(device_path(full,"/proc/self/ns/user")){
        if(flags&3)return -13;
        LinuxState *l=&linux_state[MM(current)];
        for(unsigned j=0;j<LINUX_FILES;j++)if(!l->files[j].open){
            l->files[j]=(LinuxFile){l->userns,0,1,0,11,0,0,0,0};return j+3;
        }
        return -24;
    }
    unsigned proc=proc_dir(dirfd,full);
    if(proc){
        if(flags&3)return -21;
        LinuxFile *files=linux_state[MM(current)].files;
        for(int j=0;j<LINUX_FILES;j++)if(!files[j].open){
            files[j]=(LinuxFile){proc,0,1,1,9,0,0,0,0};return j+3;
        }
        return -24;
    }
    if(linux_state[MM(current)].userns){int r=id_open(full,flags);if(r!=-2)return r;}
    if(full[0]!='/' && dirfd>=3){char rel[96];copy(rel,full,(u64)n+1);if(ramfs_at_path(dirfd,rel,full,sizeof full))n=0;}
    const char *sub=0;
    if(ramfs_root_for(full,&sub)){
        ramfs_init();
        unsigned idx=0;int exist=ramfs_path(full,0,2,&idx)==0;
        if(!exist && !(flags&64))return -2;
        if(exist && (flags&64) && (flags&128))return -17;
        if(!exist){
            if(flags&65536)return -20;
            ramfs_new_mode=(u16)(mode&0777);
            int rc=ramfs_path(full,1,2,&idx);ramfs_new_mode=0755;if(rc)return rc;
        }
        RamNode *rn=&ramfs_nodes[idx];
        if((flags&3)==3)return -22;
        int dir=rn->type==1;
        if(dir && ((flags&3) || (flags&512)))return -21;
        if(!dir && rn->type!=2)return -40;
        if((flags&65536) && !dir)return -20;
        if((flags&512) && !dir)ramfs_truncate(idx,0);
        LinuxFile *files=linux_state[MM(current)].files;
        for(int k=0;k<LINUX_FILES;k++)if(!files[k].open){
            unsigned pos=((flags&1024)&&!dir)?rn->size:0;
            files[k]=(LinuxFile){idx,pos,1,dir,6,!!(flags&3),!!(flags&2048),0,0};
            return k+3;
        }
        return -24;
    }
    if(n>=8 && full[0]=='/' && full[1]=='d' && full[2]=='e' && full[3]=='v' &&
       full[4]=='/' && full[5]=='s' && full[6]=='h' && full[7]=='m' && (n==8 || full[8]=='/'))
        return linux_shm_open(dirfd,ptr,flags);
    unsigned node,dev=0;
    int rc=linux_resolve(dirfd,ptr,0,&node,&dev);if(rc)return rc;
    if(dev!=1 && (flags&(3|64|512|1024)))return -30;
    if((flags&3)==3)return -22;
    LinuxFile *files=linux_state[MM(current)].files;
    for(int k=0;k<LINUX_FILES;k++)if(!files[k].open){
        int dir=!dev && fs_table(0,node,&listing)==0;
        if((flags&65536) && !dir)return -20;
        files[k]=(LinuxFile){node,0,1,dir,dev,!!(flags&3),!!(flags&2048),0,0};
        return k+3;
    }
    return -24;
}
static int linux_open(int dirfd,u64 ptr,u64 flags,u64 mode){
    char dbg[96];int dn=linux_path_read(ptr,dbg,sizeof dbg);
    int rc=linux_open_impl(dirfd,ptr,flags,mode);
    if(rc>=3){
        LinuxState *l=linux_state+MM(current);
        l->files[rc-3].description=++linux_description;
        l->cloexec[rc-3]=!!(flags&0x80000);
    }
#ifdef LINUX_TRACE
    if(dn>0 && dbg[0]=='/' && (dbg[1]!='l'||dbg[2]!='i')){logline(dbg);loghex("proc dirfd/flags/ret",dirfd,flags,rc);}
#endif
    int interest=(flags&(64|512|1024)) || rc<0;
    int rp=dn>0 && ((dbg[0]=='/' && (dbg[1]=='h'||dbg[1]=='t'||dbg[1]=='r'||dbg[1]=='v')) || dbg[0]!='/');
    if(interest && rp){logline(dbg);loghex("OPENR d/f/rc",(u64)(s64)dirfd,flags,(u64)(s64)rc);}
    return rc;
}
// The emulated PC RTC uses UTC. Anchor once to the 100 Hz tick counter;
// an NTP correction supersedes that anchor without changing monotonic time.
static int linux_wall(u64 *seconds,unsigned *ns){
    static u64 anchor;
    static unsigned start;
    if(netSynced){
        *seconds=(u64)netBase+ticks/100;*ns=ticks%100*10000000;return 1;
    }
    if(!anchor){
        Clock c;read_rtc(&c);
        static const unsigned before[]={0,31,59,90,120,151,181,212,243,273,304,334};
        if(c.year<1970 || c.year>2099 || !c.month || c.month>12 ||
           !c.day || c.day>31 || c.hour>23 || c.minute>59 || c.second>59)return 0;
        unsigned days=(c.year-1970)*365+(c.year-1969)/4+before[c.month-1]+c.day-1;
        if(c.month>2 && !(c.year%4))days++;
        anchor=(u64)days*86400+c.hour*3600+c.minute*60+c.second;start=ticks;
    }
    unsigned elapsed=ticks-start;
    *seconds=anchor+elapsed/100;*ns=elapsed%100*10000000;return 1;
}
static u64 linux_mono_ns(void){return (u64)ticks*10000000ull;}
static int linux_futex_deadline(u64 sec,u64 nsec,int absolute,int realtime,unsigned *deadline){
    if((s64)sec<0 || nsec>=1000000000ull)return -22;
    u64 now=linux_mono_ns(),target;
    if(absolute){
        if(realtime){
            u64 ws;unsigned wns;
            if(!linux_wall(&ws,&wns))return -5;
            u64 nowr=ws*1000000000ull+wns,want=sec*1000000000ull+nsec;
            if(want<=nowr)return -110;
            u64 d=want-nowr;target=now+(d>0x7fffffffffffffffull?0x7fffffffffffffffull:d);
        }else target=sec*1000000000ull+nsec;
    }else{
        u64 d=sec*1000000000ull+nsec;
        if(!d)return -110;
        target=now+(d>0x7fffffffffffffffull?0x7fffffffffffffffull:d);
    }
    if(target<=now)return -110;
    u64 d=target-now,dt=(d+9999999ull)/10000000ull;
    if(!dt)dt=1;if(dt>0x7fffffffu)dt=0x7fffffffu;
    *deadline=ticks+(unsigned)dt;
    return 0;
}
// Wake up to nr waiters of address space m at futex word addr. The word must
// match woken waiters' bitset mask (0xffffffff for ordinary FUTEX_WAKE).
static int linux_futex_wake(unsigned m,u64 addr,u32 mask,int nr){
    int n=0;
    if(nr<=0)return 0;
    for(unsigned t=0;t<COUNT && n<nr;t++){
        if(!tasks[t].alive || !tasks[t].sleeping || wait_kind[t]!=1)continue;
        if(MM(t)!=m || wait_addr[t]!=addr || !(wait_bits[t]&mask))continue;
        wait_kind[t]=0;wait_deadline[t]=0;tasks[t].sleeping=0;
        if(tasks[t].saved)tasks[t].saved->rax=0;
        n++;
    }
    return n;
}
// Called from the timer path; completes timed futex waits and sleeps.
static void linux_expire_waits(void){
    for(unsigned t=0;t<COUNT;t++){
        if(!wait_kind[t] || (wait_kind[t]>3 && wait_kind[t]!=8) || !wait_deadline[t])continue;
        if((int)(ticks-wait_deadline[t])<0)continue;
        tasks[t].sleeping=0;
        if(tasks[t].saved && wait_kind[t]!=8)tasks[t].saved->rax=wait_kind[t]==1?(u64)-110ll:0;
        wait_kind[t]=0;wait_deadline[t]=0;
    }
}
static void linux_poll_expire(void){
    ln_service();
    for(unsigned t=0;t<COUNT;t++){
        if(!tasks[t].alive || !tasks[t].sleeping)continue;
        if(wait_kind[t]==4){
            if(!poll_deadline[t] || (int)(ticks-poll_deadline[t])<0)continue;
            tasks[t].sleeping=0;wait_kind[t]=0;poll_deadline[t]=0;
            if(tasks[t].saved)tasks[t].saved->rax=0;
        }else if(wait_kind[t]==5){
            if(ep_deadline[t] && (int)(ticks-ep_deadline[t])>=0){
                tasks[t].sleeping=0;wait_kind[t]=0;ep_deadline[t]=0;
                if(tasks[t].saved)tasks[t].saved->rax=0;
            }
        }
    }
}
#include "linux_process.h"
#include "linux_spawn.h"
static void linux_thread_cleanup(unsigned t){
    loghex("LTHREADEXIT",t,MM(t),wait_kind[t]);
    if(clear_tid[t]){
        unsigned m=MM(t);u64 a=clear_tid[t];clear_tid[t]=0;
        if(linux_range(a,4,1)){*(volatile u32*)a=0;linux_futex_wake(m,a,~0u,1);}
    }
    wait_kind[t]=0;wait_deadline[t]=0;tasks[t].sleeping=0;
    tasks[t].alive=0;
    if(MM(t)<COUNT && stats.proc[t].alive)stats.proc[t].alive=0;
}
// Exit one thread or every thread sharing the address space. The last one
// releases the unified mappings exactly once.
static void linux_exit_threads(unsigned t,int group,int code){
    unsigned m=MM(t);
    for(unsigned u=0;u<COUNT;u++)
        if(MM(u)==m && tasks[u].alive && (group || u==t))linux_thread_cleanup(u);
    int any=0;
    for(unsigned u=0;u<COUNT;u++)if(MM(u)==m && tasks[u].alive)any=1;
    if(!any){
        int child=linux_parent(m)!=1;
        child_finish(m,((unsigned)code&255)<<8);
        for(unsigned j=0;j<LINUX_FILES;j++){
            LinuxFile *file=&linux_state[m].files[j];
            file->open=0;if(file->device==6)ramfs_collect(file->inode);
        }
        if(m==current||MM(current)==m)linux_release(m);
        socket_collect();
        stats.proc[m].alive=0;
        pending[m]=0;stats.late&=~(1u<<m);
        for(unsigned u=0;u<COUNT;u++)if(MM(u)==m&&!tasks[u].alive)MM(u)=u;
        if(child){loghex("Linux child exit",stats.proc[m].instance,(unsigned)code,0);return;}
        if(code){
            char msg[]="ELF exit 000";
            unsigned v=(unsigned)code;
            msg[11]='0'+v%10;v/=10;msg[10]='0'+v%10;v/=10;msg[9]='0'+v%10;
            logline(msg);
        }else logline("ELF exit 0");
    }else for(unsigned u=0;u<COUNT;u++)if(u!=m && MM(u)==m && !tasks[u].alive)MM(u)=u;
    ready_pos=in_pos;tasks[10].sleeping=tasks[0].sleeping=0;
}
static s64 linux_clone(Frame *f){
    u64 flags=f->rdi,stack=f->rsi,ptid=f->rdx,ctid=f->r10,tls=f->r8;
    loghex("CLONEP",flags,stack,ptid);loghex("CLONEQ",ctid,tls,f->ip);
    if(spawning())return -11;
    if(flags==0x4111)return linux_spawn(f);
    if(!(flags&0x100))return linux_fork(f,flags);
    if((flags&0x10100ull)!=0x10100ull || (flags&0x7e020000ull))return -38;
    if(!stack)return -22;
    if(stack && (stack&7))return -22;
    if((flags&0x100000ull) && (!ptid || !linux_range(ptid,4,1)))return -14;
    if((flags&0x200000ull) && (!ctid || !linux_range(ctid,4,1)))return -14;
    unsigned m=MM(current),t=0;
    for(unsigned j=1;j<COUNT;j++){
        if(j==SVC_SLOT || j==BROWSER_SLOT)continue;
        if(!tasks[j].alive && !linux_state[j].brk && MM(j)==j){t=j;break;}
    }
    if(!t){u64 bm=0;for(unsigned j=0;j<COUNT;j++)if(tasks[j].alive)bm|=1ull<<j;loghex("CLONEFULL mask/cur/ip",bm,current,f->ip);return -11;}
    Task *p=tasks+t;
    for(unsigned j=0;j<sizeof p->fx;j++)((u8*)p->fx)[j]=((u8*)tasks[current].fx)[j];
    for(unsigned j=0;j<sizeof p->stack;j++)p->stack[j]=0;
    Frame *nf=(Frame*)(p->stack+sizeof p->stack)-1;
    for(unsigned j=0;j<sizeof(Frame);j++)((u8*)nf)[j]=((u8*)f)[j];
    nf->rax=0;if(stack)nf->usp=stack;
    p->saved=nf;p->caps=0;p->alive=1;p->sleeping=0;p->priv=tasks[current].priv;
    MM(t)=m;linux_fs[t]=(flags&0x80000ull)?tls:linux_fs[current];
    wait_kind[t]=0;wait_deadline[t]=0;robust_head[t]=0;clear_tid[t]=0;
    linux_tid[t]=stats.proc[m].instance*64u+t;
    if(flags&0x200000ull)clear_tid[t]=ctid;
    if((flags&0x100000ull) && ptid)*(volatile u32*)ptid=(u32)linux_tid[t];
    if((flags&0x1000000ull) && ctid)*(volatile u32*)ctid=(u32)linux_tid[t];
    return (s64)linux_tid[t];
}
static int linux_fd_install(unsigned m,LinuxFile f){
    for(int k=0;k<LINUX_FILES;k++)if(!linux_state[m].files[k].open){
        linux_state[m].files[k]=f;return k+3;
    }
    return -24;
}
#include "linux_net.h"
static int linux_poll_eval(LinuxState *l,u64 a,u64 b){
    int ready=0;
    for(u64 k=0;k<b;k++){
        u64 e=a+8*k;int num=*(int*)e;u16 ev=*(u16*)(e+4),rev=0;
        if(num<0){*(u16*)(e+6)=0;continue;}
        LinuxFile *q=0;
        if(num>=3 && num<3+LINUX_FILES && l->files[num-3].open)q=&l->files[num-3];
        if(!q && num>=3)rev=0x20;
        else if(num<3)rev=ev&0x5;
        else if(q->device==11){LnSock *ns=ln_get(q->inode);if(ns){if(ln_readable(ns))rev|=1;if(ln_writable(ns))rev|=4;if(ns->eof||ns->state==LN_FAIL)rev|=0x18;}}
        else if(q->device==4 && q->inode<SOCK_COUNT && sockets[q->inode].used){
            LinuxSock *s=&sockets[q->inode];
            if(s->peer==SOCK_COUNT)rev|=0x10;
        XClient *xc=x_lookup(l,q->inode);
            if(s->tail!=s->head || (xc && (xc->start!=xc->end || x_input_ready(l,xc))))rev|=0x1;
            unsigned peer=s->peer;if(peer<SOCK_COUNT && sockets[peer].used)rev|=0x4;
        }else if(q->device==4)rev|=0x10;
        else if(q->device==5 && q->inode<EFD_COUNT){rev|=0x4;if(l->efd[q->inode])rev|=0x1;}
        else rev|=(ev&0x5);
        rev&=ev|0x18|0x20;*(u16*)(e+6)=rev;if(rev)ready++;
    }
    return ready;
}
static u32 linux_ep_revents(LinuxState *l,int fd,u32 ev){
    u32 rev=0;
    if(fd<0)return 0;
    LinuxFile *q=0;
    if(fd>=3 && fd<3+LINUX_FILES && l->files[fd-3].open)q=&l->files[fd-3];
    if(!q)return 0x8; // EPOLLERR
    if(q->device==11){LnSock *ns=ln_get(q->inode);if(!ns)return 0x8;if(ln_readable(ns))rev|=0x1;if(ln_writable(ns))rev|=0x4;if(ns->eof||ns->state==LN_FAIL)rev|=0x18;return rev&(ev|0x2008u);}
    if(q->device==4 && q->inode<SOCK_COUNT && sockets[q->inode].used){
        LinuxSock *s=&sockets[q->inode];
        if(s->peer==SOCK_COUNT)rev|=0x10;
        XClient *xc=x_lookup(l,q->inode);
            if(s->tail!=s->head || (xc && (xc->start!=xc->end || x_input_ready(l,xc))))rev|=0x1;
        unsigned peer=s->peer;
        if(x_lookup(l,q->inode) || (peer!=q->inode && peer<SOCK_COUNT && sockets[peer].used))rev|=0x4;
    }else if(q->device==4)rev|=0x8;
    else if(q->device==5 && q->inode<EFD_COUNT){rev|=0x4;if(l->efd[q->inode])rev|=0x1;}
    else if(q->device==7)rev=0;
    else rev|=0x5;
    return rev&(ev|0x2008u);
}
static int linux_epoll_eval(LinuxState *l,unsigned idx,u64 out,unsigned max){
    if(idx>=EPOLL_COUNT || !l->ep[idx].used)return -22;
    if(!max)return 0;
    LinuxEpoll *e=&l->ep[idx];int n=0;
    for(unsigned i=0;i<e->n && n<(int)max;i++){
        LinuxEpItem *it=&e->it[i];
        u32 rev=linux_ep_revents(l,(int)it->fd,it->events);
        if(!rev)continue;
        u8 *p=(u8*)out+12*n;*(u32*)p=rev;copy(p+4,&it->data,8);n++;
    }
    return n;
}
// Wake sleepers by retrying SYSCALL in the original address space. Never
// dereference the waiting process's iovecs or output pointers in its peer.
// An X11 click belongs to the address space, not necessarily its leader.
// Retry poll/epoll in each waiter's own context without waking unrelated futexes.
static void linux_input_wake(unsigned m){
    for(unsigned t=0;t<COUNT;t++){
        if(!tasks[t].alive || MM(t)!=m || !tasks[t].sleeping || !tasks[t].saved)continue;
        if(wait_kind[t]!=4 && wait_kind[t]!=5)continue;
        tasks[t].saved->ip-=2;tasks[t].saved->rax=retry_nr[t];
        tasks[t].sleeping=0;wait_kind[t]=0;
    }
}
static void linux_poll_retry(void){
    for(unsigned t=0;t<COUNT;t++){
        if(!tasks[t].alive || !tasks[t].sleeping || !tasks[t].saved)continue;
        if(wait_kind[t]<4 || wait_kind[t]>6)continue;
        tasks[t].saved->ip-=2;tasks[t].saved->rax=retry_nr[t];
        tasks[t].sleeping=0;wait_kind[t]=0;
    }
}
static void socket_collect(void){
    u64 live=0;
    for(unsigned m=APP_FIRST;m<=LINUX_OWNERS;m++){
        LinuxState *l;
        if(m==LINUX_OWNERS){
            if(!spawn_parent.slot)continue;
            l=&spawn_parent.state;
        }else l=linux_state+m;
        if(!l->brk)continue;
        for(unsigned j=0;j<LINUX_FILES;j++){
            LinuxFile *q=l->files+j;
            if(q->open && q->device==4 && q->inode<SOCK_COUNT)live|=1ull<<q->inode;
        }
    }
    unsigned changed=0;
    for(unsigned k=0;k<SOCK_COUNT;k++)if(sockets[k].used && !(live&(1ull<<k))){
        unsigned peer=sockets[k].peer;
        if(peer<SOCK_COUNT && sockets[peer].peer==k)sockets[peer].peer=SOCK_COUNT;
        sockets[k]=(LinuxSock){0};changed=1;
    }
    if(changed)linux_poll_retry();
}
static s64 linux_sock_send(LinuxState *L,LinuxFile *fd,u64 ptr,u64 len){
    XClient *xc=x_lookup(L,fd->inode);
    if(xc)return x_send(xc,ptr,len);
    if(fd->inode>=SOCK_COUNT || !sockets[fd->inode].used)return -9;
    unsigned peer=sockets[fd->inode].peer;
    if(peer>=SOCK_COUNT || !sockets[peer].used)return -32;
    LinuxSock *p=&sockets[peer];
    if(!linux_range(ptr,len,0))return -14;
    unsigned free=SOCK_CAP-(p->tail-p->head);
    if(!free)return fd->nonblock?-11:-11;
    unsigned n=len<free?(unsigned)len:free;
    for(unsigned i=0;i<n;i++)linux_sockbuf[peer][(p->tail+i)%SOCK_CAP]=((u8*)ptr)[i];
    p->tail+=n;linux_poll_retry();return n;
}
static s64 linux_sock_recv(LinuxState *L,LinuxFile *fd,u64 ptr,u64 len){
    XClient *xc=x_lookup(L,fd->inode);
    if(xc)return x_recv(xc,ptr,len);
    if(fd->inode>=SOCK_COUNT || !sockets[fd->inode].used)return -9;
    LinuxSock *s=&sockets[fd->inode];
    unsigned avail=s->tail-s->head;
    if(!avail)return s->peer==SOCK_COUNT?0:-11;
    if(!len)return 0;
    if(!linux_range(ptr,len,1))return -14;
    unsigned n=len<avail?(unsigned)len:avail;
    for(unsigned i=0;i<n;i++)((u8*)ptr)[i]=linux_sockbuf[fd->inode][(s->head+i)%SOCK_CAP];
    s->head+=n;return n;
}
static int linux_sock_pair(int type){
    LinuxState *L=linux_state+MM(current);
    socket_collect();
    unsigned a=SOCK_COUNT,b=SOCK_COUNT;
    for(unsigned k=0;k<SOCK_COUNT;k++)if(!sockets[k].used){if(a==SOCK_COUNT)a=k;else{b=k;break;}}
    if(b==SOCK_COUNT)return -24;
    sockets[a]=(LinuxSock){1,b,0,0};sockets[b]=(LinuxSock){1,a,0,0};
    int fa=linux_fd_install(MM(current),(LinuxFile){a,0,1,0,4,1,!!(type&2048),0,0});
    int fb=linux_fd_install(MM(current),(LinuxFile){b,0,1,0,4,1,!!(type&2048),0,0});
    if(fa<3 || fb<3){sockets[a].used=sockets[b].used=0;if(fa>=3)L->files[fa-3].open=0;if(fb>=3)L->files[fb-3].open=0;return -24;}
    sockets[a].head=sockets[b].head=0;
    return (fa&0xffff)|(fb<<16);
}
static void linux_rlimit(int res,u64 *v){
    if(res==7)v[0]=v[1]=1024;                 // RLIMIT_NOFILE
    else if(res==3)v[0]=v[1]=8ull<<20;        // RLIMIT_STACK
    else if(res==4 || res==5 || res==6)v[0]=v[1]=0;
    else if(res==1)v[0]=v[1]=0;               // RLIMIT_FSIZE (read-only fs)
    else v[0]=v[1]=~0ull;
}
static s64 linux_statx(LinuxState *l,u64 dirfd,u64 ptr,u64 flags,u64 mask,u64 out){
    (void)l;(void)mask;
    if(!linux_range(out,256,1))return -14;
    char ppath[96];int plen=linux_path_read(ptr,ppath,sizeof ppath);
    unsigned node=0;unsigned size=0;int dir=0;
    if(plen>=0){
        const char *sub=0;
        if(ramfs_root_for(ppath,&sub)){
            unsigned idx;int rc=ramfs_path(ppath,0,2,&idx);if(rc)return rc;
            node=idx;dir=ramfs_nodes[idx].type==1;size=dir?0:ramfs_node_size(idx);
            goto fill;
        }
    }
    {int rc=linux_resolve((int)dirfd,ptr,((s64)dirfd!=-100)&&(flags&0x1000),&node,0);if(rc)return rc;}
    dir=fs_table(0,node,&listing)==0;
    size=linux_disk_size(node);
fill:
    {
        u8 *q=(void*)out;for(unsigned i=0;i<256;i++)q[i]=0;
        u64 now=0;unsigned ns=0;if(linux_wall(&now,&ns)){}
        *(u32*)(q+0)=0x7ff;              // STATX_BASIC_STATS
        *(u32*)(q+4)=4096;
        *(u32*)(q+16)=1;*(u32*)(q+20)=1000;*(u32*)(q+24)=1000;
        *(u16*)(q+28)=(u16)(dir?0040555:0100555);
        *(u64*)(q+32)=node;*(u64*)(q+40)=size;*(u64*)(q+48)=(size+511)/512;
        *(u32*)(q+80)=1;*(u32*)(q+88)=1;
        for(int k=0;k<4;k++)*(u64*)(q+0x40+k*16)=now;
    }
    return 0;
}
static s64 linux_call(Frame *f){
    u64 a=f->rdi,b=f->rsi,c=f->rdx;
    LinuxState *l=linux_state+MM(current);
    LinuxFile *fd=linux_fd(a);
    if(a<3 && (l->closed_stdio&(1u<<a))){
        switch(f->rax){
        case 0:case 1:case 3:case 5:case 8:case 16:case 17:case 19:case 20:case 295:return -9;
        }
    }
    switch(f->rax){
    case 60:case 231:{
        if(spawning()){child_finish(current,((unsigned)a&255)<<8);return spawn_return(f);}
        int group=f->rax==231;
        unsigned m=MM(current);
        int last=1;
        for(unsigned u=0;u<COUNT;u++)if(u!=current && MM(u)==m && tasks[u].alive)last=0;
        linux_exit_threads(current,group,(int)a);
        (void)last;return 0;
    }
    case 1:if((fd && fd->device==10) || (a<3 && (l->nullstdio&(1u<<a))))return c;
        if(fd && fd->device==8)return id_write(l,fd,b,c);
        if(fd && fd->device==1)return fb_write(fd,b,c);
        if(fd && fd->device==6)return linux_ramfs_write(fd,b,c);
        if(fd && fd->device==5 && fd->inode<EFD_COUNT){
            if(c!=8 || !linux_range(b,8,0))return -22;
            u64 v;copy(&v,(void*)b,8);if(v==~0ull||l->efd[fd->inode]+v<l->efd[fd->inode])return -11;
            l->efd[fd->inode]+=(u32)v;linux_poll_retry();return 8;
        }
        if(fd && fd->device==11)return ln_sendto(fd,b,c,0,0,0);
        if(fd && fd->device==4)return linux_sock_send(l,fd,b,c);
        return linux_write(a,b,c);
    case 32:case 33:case 292:{
        if(!fd)return -9;
        int target=-1;
        if(f->rax!=32 && b<3 && fd->device==10){
            l->closed_stdio&=~(1u<<b);l->nullstdio|=1u<<b;return b;
        }
        if(f->rax==32) {
            if(f->rax==32)target=-1;
            for(int k=0;k<LINUX_FILES;k++)if(!l->files[k].open){target=k+3;break;}
            if(target<0)return -24;
        }else{
            if(b<3 || b>=3+LINUX_FILES)return -9;
            if(f->rax==33 && b==a)return (s64)b;
            target=(int)b;
        }
        if(f->rax==292 && (a==b || (c&~0x80000ull)))return -22;
        l->files[target-3]=*fd;l->cloexec[target-3]=f->rax==292 && (c&0x80000);return target;
    }
    case 53:{ // socketpair(AF_UNIX, SOCK_STREAM, 0, sv)
        if(a!=1 || (b&0xf)<1 || (b&0xf)>5 || c)return -97;
        if(!linux_range(f->r10,8,1))return -14;
        int r=linux_sock_pair((int)b);
        if(r<0)return r;
        ((u32*)f->r10)[0]=(u32)(r&0xffff);((u32*)f->r10)[1]=(u32)(r>>16);
        return 0;
    }
    case 41:{ // socket: AF_UNIX or IPv4 TCP/UDP
        if(a==2){if(c && c!=6 && c!=17)return -93;return ln_socket((unsigned)b);}
        if(a!=1 || (b&0xf)<1 || (b&0xf)>5)return -97;
        socket_collect();
        unsigned k=SOCK_COUNT;for(unsigned j=0;j<SOCK_COUNT;j++)if(!sockets[j].used){k=j;break;}
        if(k==SOCK_COUNT)return -24;
        sockets[k]=(LinuxSock){1,k,0,0};linux_sockbuf[k][0]=0;
        int fdn=linux_fd_install(MM(current),(LinuxFile){k,0,1,0,4,1,!!(b&2048),0,0});
        if(fdn<0)sockets[k].used=0;
        return fdn;
    }
    case 284:case 290:{ // eventfd / eventfd2
        if(f->rax==290 && (b&~0x80801u))return -22;
        unsigned k=EFD_COUNT;for(unsigned j=0;j<EFD_COUNT;j++)if(!l->efd_used[j]){k=j;break;}
        if(k==EFD_COUNT)return -24;
        int fdn=linux_fd_install(MM(current),(LinuxFile){k,0,1,0,5,1,!!(b&2048),0,0});
        if(fdn<3)return -24;
        l->efd_used[k]=1;l->efd[k]=(u32)a;return fdn;
    }
    case 22:case 293:{ // pipe / pipe2 via unidirectional AF_UNIX buffer pair
        if(f->rax==293 && (b&~0x80800u))return -22;
        if(!linux_range(a,8,1))return -14;
        int r=linux_sock_pair(1|(int)(b&2048));
        if(r<0)return r;
        ((u32*)a)[0]=(u32)(r&0xffff);((u32*)a)[1]=(u32)(r>>16);
        return 0;
    }
    case 99:{ // sysinfo: report 512MiB RAM so sysconf(_SC_PHYS_PAGES) works
        if(!linux_range(a,112,1))return -14;
        for(unsigned i=0;i<112;i++)((u8*)a)[i]=0;
        *(u64*)(a+0)=100;*(u64*)(a+32)=512ull*1024*1024;*(u64*)(a+40)=384ull*1024*1024;
        *(u16*)(a+80)=16;*(u32*)(a+104)=1;
        return 0;
    }
    case 49:{ // bind: AF_UNIX path node or AF_INET local port
        loghex("BIND fd/addr/len",a,b,c);
        if(!fd || (fd->device!=4 && fd->device!=11))return -9;
        if(c<3 || c>110 || !linux_range(b,c,0))return -22;
        if(*(u16*)b==2 && fd->device==11){
            LnSock *ns=ln_get(fd->inode);if(!ns)return -9;
            if(c<16)return -22;u16 p=ln_be16((u8*)b+2);if(p)ns->lport=p;return 0;
        }
        if(fd->device!=4)return -97;
        if(*(u16*)b!=1)return -97;
        char path[96];unsigned n=0;
        while(n+2<c && n<95){char ch=((char*)b)[2+n];path[n]=ch;if(!ch)break;n++;}
        if(n==0 || path[0]!='/')return -22;
        path[n]=0;
        u64 pw=0;for(unsigned i=0;i<8&&path[i];i++)pw|=(u64)(u8)path[i]<<(8*i);
        loghex("BIND path8/len",pw,c,0);
        const char *sub=0;if(!ramfs_root_for(path,&sub))return -30;
        unsigned idx;int rc=ramfs_path(path,0,4,&idx);
        if(!rc)return -98;
        if(rc!=-2)return rc;
        rc=ramfs_path(path,1,4,&idx);if(rc)return rc;
        return 0;
    }
    case 50:return (fd && fd->device==4)?0:(fd && fd->device==11?-95:-9); // listen
    case 52:case 51:{ // getpeername / getsockname
        if(!fd)return -9;
        if(fd->device==11){
            LnSock *ns=ln_get(fd->inode);if(!ns)return -9;
            if(!linux_range(c,4,1) || *(u32*)c<16 || !linux_range(b,16,1))return -22;
            u8 *p=(u8*)b;for(unsigned i=0;i<16;i++)p[i]=0;
            ln_put16(p,2);ln_put16(p+2,f->rax==52?ns->rport:ns->lport);ln_put32(p+4,f->rax==52?ns->rip:LN_IP);*(u32*)c=16;return 0;
        }
        if(fd->device!=4)return -9;
        if(!linux_range(c,4,1) || *(u32*)c<2 || !linux_range(b,2,1))return -22;
        *(u16*)b=1;*(u32*)c=2;return 0;
    }
    case 42:{if(fd && fd->device==11)return ln_connect(fd,b,c);return x_connect(l,fd,b,c);}
    case 48:{ // shutdown
        if(fd && fd->device==11){LnSock *ns=ln_get(fd->inode);if(ns && ns->type==1 && ns->state==LN_EST){ln_tcp_out(ns,0x11,0,0);ns->seq++;ns->state=LN_SHUT;ln_wake();}return 0;}
        return 0; // unused/ENOTCONN is harmless for local sockets
    }
    case 54:case 55:{ // setsockopt/getsockopt
        if(!fd)return -9;
        if(fd->device==11 && f->rax==55 && f->r10 && linux_range(f->r10,4,1)){
            LnSock *ns=ln_get(fd->inode);u32 v=0;
            if(b==1 && c==4)v=ns?ns->err:0;        // SO_ERROR
            else if(b==1 && c==3)v=ns?ns->type:0;  // SO_TYPE
            else if(b==1 && c==7)v=16;             // SO_SNDBUF
            else if(b==1 && c==8)v=32;             // SO_RCVBUF
            *(u32*)f->r10=v;
        }
        if(fd->device==4 && f->rax==55 && f->r10 && linux_range(f->r10,4,1))*(u32*)f->r10=0;
        return 0;
    }
    case 44:case 45:{ // stream/datagram send/recv
        if(!fd)return -9;
        if(fd->device==11){
            if(f->rax==44)return ln_sendto(fd,b,c,f->r10,f->r8,f->r9);
            return ln_recv(fd,b,c,f->r10,f->r8,f->r9,f->rax);
        }
        if(fd->device!=4)return -88;
        if(f->rax==44){
            if(f->r8)return -106;
            if(f->r10&~0x4040ull)return -95;
            return linux_sock_send(l,fd,b,c);
        }
        if(f->r10&~0x40ull)return -95;
        if(f->r8){
            if(!linux_range(f->r9,4,1))return -14;
            *(u32*)f->r9=0;
        }
        return linux_sock_recv(l,fd,b,c);
    }
    case 46:case 47:{ // sendmsg/recvmsg over AF_UNIX stream buffers
        if(!fd)return -9;
        if(fd->device==11){
            if(!linux_range(b,56,f->rax==47))return -14;
            if(f->rax==47){((u64*)b)[5]=0;*(u32*)(b+48)=0;}
            u64 *h=(u64*)b;u64 iov=h[2],niov=h[3];if(!niov)return 0;
            if(niov>64 || !linux_range(iov,niov*16,0))return -22;
            s64 total=0;
            for(u64 i=0;i<niov;i++){
                u64 ptr=((u64*)iov)[2*i],len=((u64*)iov)[2*i+1];
                s64 n=f->rax==46?ln_sendto(fd,ptr,len,c&0x40,0,0):ln_recv(fd,ptr,len,c&0x40,0,0,47);
                if(n==0 && wait_kind[current]==9 && !total)return 0;
                if(n<0){if(total)break;return n;}
                total+=n;if(f->rax==46 && (u64)n<len)break;
                if(f->rax==47)break;
            }
            return total;
        }
        if(fd->device!=4)return -9;
        if(f->rax==47 && !(c&0x40) && !fd->nonblock && !x_lookup(l,fd->inode) &&
           sockets[fd->inode].peer!=SOCK_COUNT && sockets[fd->inode].head==sockets[fd->inode].tail){
            retry_nr[current]=47;wait_kind[current]=6;tasks[current].sleeping=1;return 0;
        }
        if(!linux_range(b,56,f->rax==47))return -14;
        if(f->rax==47){((u64*)b)[5]=0;*(u32*)(b+48)=0;}
        u64 *h=(u64*)b;u64 iov=h[2],niov=h[3];
        if(!niov)return 0;
        if(niov>64 || !linux_range(iov,niov*16,0))return -22;
        s64 total=0;
        for(u64 i=0;i<niov;i++){
            u64 ptr=((u64*)iov)[2*i],len=((u64*)iov)[2*i+1];
            s64 n=f->rax==46?linux_sock_send(l,fd,ptr,len):linux_sock_recv(l,fd,ptr,len);
            if(n<0){if(total)break;return n;}
            total+=n;if((u64)n<len)break;
        }
        return total;
    }
    case 20:{
        if(c>64 || !linux_range(b,c*16,0))return -14;
        u64 *vec=(void*)b;s64 sum=0;
        for(unsigned i=0;i<c;i++){
            s64 n=fd && fd->device==11?ln_sendto(fd,vec[2*i],vec[2*i+1],0,0,0):fd && fd->device==4?linux_sock_send(l,fd,vec[2*i],vec[2*i+1]):linux_write(a,vec[2*i],vec[2*i+1]);
            if(n<0)return sum?sum:n;
            sum+=n;if((u64)n<vec[2*i+1])break;
        }
        return sum;
    }
    case 2:return linux_open(-100,a,b,c);
    case 257:return linux_open((int)a,b,c,f->r10);
    case 83:case 258:{ // mkdir / mkdirat
        u64 pptr=f->rax==83?a:b;
        char path[96],raw[96];int plen=linux_path_read(pptr,raw,sizeof raw);
        if(plen<0)return plen;
        if(raw[0]!='/' && f->rax==258 && (int)a>=3 && ramfs_at_path((int)a,raw,path,sizeof path)){}
        else copy(path,raw,(u64)plen+1);
        const char *sub=0;
        if(ramfs_root_for(path,&sub)){
            unsigned idx;int rc=ramfs_path(path,0,1,&idx);
            if(!rc)return ramfs_nodes[idx].type==1?-17:-20;
            if(rc!=-2)return rc;
            u64 mode=f->rax==83?b:c;
            ramfs_new_mode=(u16)(mode&0777);
            rc=ramfs_path(path,1,1,&idx);
            ramfs_new_mode=0755;
            { unsigned uc=0;for(unsigned z=0;z<RAMFS_NODES;z++)if(ramfs_nodes[z].used)uc++; logline(path);loghex("MKDR rc/mode/used",(u64)(s64)rc,mode,uc); }
            return rc;
        }
        return -30;
    }
    case 84:{ // rmdir
        char path[96];int plen=linux_path_read(a,path,sizeof path);if(plen<0)return plen;
        const char *sub=0;if(ramfs_root_for(path,&sub)){unsigned idx;int rc=ramfs_path(path,0,1,&idx);if(rc)return rc;return ramfs_unlink(idx,1);}
        return -2;
    }
    case 82:case 264:case 316:{ // rename / renameat / renameat2
        int plain=f->rax==82;
        u64 oldptr=plain?a:b,newptr=plain?b:f->r10;
        char raw[96],oldpath[96],newpath[96];
        int plen=linux_path_read(oldptr,raw,sizeof raw);if(plen<0)return plen;
        if(raw[0]=='/')copy(oldpath,raw,(u64)plen+1);
        else if(!plain && (int)a>=3 && ramfs_at_path((int)a,raw,oldpath,sizeof oldpath)){}
        else return -2;
        plen=linux_path_read(newptr,raw,sizeof raw);if(plen<0)return plen;
        if(raw[0]=='/')copy(newpath,raw,(u64)plen+1);
        else if(!plain && (int)c>=3 && ramfs_at_path((int)c,raw,newpath,sizeof newpath)){}
        else return -2;
        return ramfs_rename_paths(oldpath,newpath,f->rax==316?f->r8:0);
    }
    case 263:{ // unlinkat
        if(c&~512ull)return -22;
        char path[96],raw[96];int plen=linux_path_read(b,raw,sizeof raw);if(plen<0)return plen;
        if(raw[0]=='/')copy(path,raw,(u64)plen+1);
        else if(!ramfs_at_path((int)a,raw,path,sizeof path))return (int)a==-100?-2:-9;
        const char *sub=0;
        if(ramfs_root_for(path,&sub)){
            unsigned idx;int rc=ramfs_path(path,0,c?1:2,&idx);
            return rc?rc:ramfs_unlink(idx,c!=0);
        }
        return -2;
    }
    case 88:case 266:{ // symlink / symlinkat
        u64 lp=f->rax==88?b:c;
        char target[128],path[96];
        int tl=linux_path_read(a,target,sizeof target);if(tl<0)return tl;
        int pl=linux_path_read(lp,path,sizeof path);if(pl<0)return pl;
        const char *sub=0;
        if(!ramfs_root_for(path,&sub))return -30;
        unsigned idx;
        int rc=ramfs_path(path,0,3,&idx);
        if(!rc)return -17;
        if(rc!=-2)return rc;
        rc=ramfs_path(path,1,3,&idx);if(rc)return rc;
        return ramfs_set_bytes(idx,target,(unsigned)tl);
    }
    case 21:case 269:case 439:{
        int at=f->rax!=21;unsigned node;
        if(f->rax==21 || f->rax==269){
            char path[96];int plen=linux_path_read(at?b:a,path,sizeof path);
            if(plen>=0){const char *sub=0;if(ramfs_root_for(path,&sub)){unsigned idx;int rc=ramfs_path(path,0,2,&idx);return rc?rc:0;}}
        }
        u64 mode=at?c:b;
        if(mode>7 || (f->rax==439 && (f->r10&~0x1300ull)))return -22;
        char path[96];int plen=linux_path_read(at?b:a,path,sizeof path);
#ifdef LINUX_TRACE
        if(plen>0)logline(path);
#endif
        if(plen>0 && device_path(path,"/proc/self/ns/user"))return mode&3?-13:0;
        if(plen>0 && l->userns && (device_path(path,"/proc/self/setgroups") ||
           device_path(path,"/proc/self/uid_map") || device_path(path,"/proc/self/gid_map")))
            return mode&1?-13:0;
        if(plen>0 && path[0]=='/' && path[1]=='d' && path[2]=='e' && path[3]=='v' &&
           path[4]=='/' && path[5]=='s' && path[6]=='h' && path[7]=='m'){
            if(!path[8])return 0;
            if(path[8]=='/'){
                LinuxShm *sh=&linux_state[MM(current)].shm[0];u64 h=linux_strhash(path);
                if(f->rax==439)return (f->r10&0x200)?0:-2;
                if(path[9] && path[9]!='.'){for(unsigned k=0;k<16;k++)if(sh[k].used&&sh[k].hash==h)return (mode&2)?-30:0;}
                return -2;
            }
        }
        int rc=linux_resolve(at?(int)a:-100,at?b:a,f->rax==439 && (f->r10&4096),&node,0);
        return rc?rc:(mode&2)?-30:0;
    }
    case 73:{ // flock: dup and fork preserve the open file description.
        if(!fd)return -9;
        if(fd->device!=6 && fd->device!=0)return -95;
        unsigned mode=b&~4u;
        if(mode!=1 && mode!=2 && mode!=8)return -22;
        for(unsigned m=APP_FIRST;m<LINUX_OWNERS;m++)if(linux_state[m].brk)
            for(int j=0;j<LINUX_FILES;j++){
                LinuxFile *q=linux_state[m].files+j;
                if(!q->open || q->device!=fd->device || q->inode!=fd->inode ||
                   q->description==fd->description || !q->lock || mode==8)continue;
                if(mode==1 && q->lock==1)continue;
                if(b&4)return -11;
                wait_kind[current]=8;wait_deadline[current]=ticks+1;
                tasks[current].sleeping=1;f->ip-=2;return 73;
            }
        for(unsigned m=APP_FIRST;m<LINUX_OWNERS;m++)if(linux_state[m].brk)
            for(int j=0;j<LINUX_FILES;j++){
                LinuxFile *q=linux_state[m].files+j;
                if(q->open && q->description==fd->description)q->lock=mode==8?0:mode;
            }
        return 0;
    }
    case 72:{ // fcntl(fd, cmd, arg)
        if(!fd)return a<3 && b==3?(a?1:0):-9;
        switch((unsigned)b){
        case 0:case 1030:
            if(c>=3+LINUX_FILES)return -22;
            for(unsigned n=c<3?3:(unsigned)c;n<3+LINUX_FILES;n++)if(!l->files[n-3].open){
                l->files[n-3]=*fd;l->cloexec[n-3]=b==1030;return n;
            }
            return -24;
        case 1:return l->cloexec[a-3];
        case 2:l->cloexec[a-3]=c&1;return 0;
        case 3:return (fd->writable?2:0)|(fd->nonblock?2048:0);
        case 4:fd->nonblock=!!(c&2048);return 0;
        case 1033:case 1034:{
            if(fd->device!=3)return -22;
            LinuxShm *sh=&l->shm[fd->inode];
            if(b==1034)return sh->seals;
            if(c&~0x1full)return -22;
            if(!fd->writable || (sh->seals&1))return -1;
            sh->seals|=(unsigned)c;return 0;
        }
        default:return -22;
        }
    }
    case 285:{ // fallocate
        if(!fd)return -9;
        if(fd->device==6)return 0;
        return fd->device==3?0:-30;
    }
    case 77:{ // ftruncate
        if(!fd)return -9;
        if(fd->device==6){if(fd->inode>=RAMFS_NODES || !ramfs_nodes[fd->inode].used)return -9;ramfs_truncate(fd->inode,(u32)b);return 0;}
        if(fd->device==3){
            LinuxShm *sh=&l->shm[fd->inode];
            if(!fd->writable || b>0xffffffffull)return -22;
            if((b<sh->size && (sh->seals&2)) || (b>sh->size && (sh->seals&4)))return -1;
            sh->size=(unsigned)b;return 0;
        }
        return -30;
    }
    case 87:{ // unlink
        char path[96];int plen=linux_path_read(a,path,sizeof path);
        if(plen>=0){const char *sub=0;if(ramfs_root_for(path,&sub)){unsigned idx;int rc=ramfs_path(path,0,2,&idx);if(rc)return rc;return ramfs_unlink(idx,0);}}
        if(plen>0 && path[0]=='/' && path[1]=='d' && path[2]=='e' && path[3]=='v' && path[4]=='/' &&
           path[5]=='s' && path[6]=='h' && path[7]=='m' && path[8]=='/'){
            u64 h=linux_strhash(path);LinuxShm *sh=linux_state[MM(current)].shm;
            for(unsigned k=0;k<16;k++)if(sh[k].used&&sh[k].hash==h){
                sh[k].unlinked=1;sh[k].hash=0;
                unsigned still=0;
                for(int j=0;j<LINUX_FILES;j++)if(linux_state[MM(current)].files[j].open &&
                    linux_state[MM(current)].files[j].device==3 && linux_state[MM(current)].files[j].inode==k){still=1;break;}
                if(!still && !sh[k].maps){
                    shm_free_pages(k);sh[k].used=0;sh[k].size=0;sh[k].seals=0;sh[k].anon=0;sh[k].maps=0;sh[k].fdless=0;sh[k].unlinked=0;
                }
                return 0;
            }
        }
        return -2;
    }
    case 319:{ // memfd_create
        char name[251];int len=linux_path_read(a,name,sizeof name);
        if(len<0)return len;
        if(b&~3ull)return -22;
        logline(name);
        LinuxState *L=linux_state+MM(current);
        for(unsigned k=0;k<16;k++)if(!L->shm[k].used){
            char key[24]="/memfd/";unsigned s=L->shm_seq++;
            for(int j=0;j<4;j++)key[7+j]="0123456789abcdef"[s&15],s>>=4;
            L->shm[k]=(LinuxShm){linux_strhash(key),1,0,(b&2)?0u:1u,1,0,0,0};
            loghex("SHM create slot/seq/used",k,L->shm_seq,0);
            for(int j=0;j<LINUX_FILES;j++)if(!L->files[j].open){
                L->files[j]=(LinuxFile){k,0,1,0,3,1,0,0,0};L->cloexec[j]=b&1;
                return j+3;
            }
            L->shm[k].used=0;return -24;
        }
        return -24;
    }
    case 3:{
        if(a<3){l->closed_stdio|=1u<<a;return 0;}
        if(!fd)return -9;
        fd->open=0;l->cloexec[a-3]=0;
        if(fd->device==6)ramfs_collect(fd->inode);
        if(fd->device==3){
            unsigned k=fd->inode;
            LinuxShm *sh=&l->shm[k];
            int still=0;
            for(int j=0;j<LINUX_FILES;j++)if(l->files[j].open && l->files[j].device==3 && l->files[j].inode==k){still=1;break;}
            if(sh->anon){
                loghex("SHM close slot/maps/anon",k,sh->maps,sh->anon);
                if(still)return 0;
                sh->anon=0;sh->fdless=1;
                if(!sh->maps){shm_free_pages(k);sh->used=0;sh->fdless=0;sh->size=0;sh->seals=0;sh->unlinked=0;sh->hash=0;}
            }else if(sh->unlinked){
                loghex("SHM close unlinked slot/maps",k,sh->maps,0);
                if(!still && !sh->maps){shm_free_pages(k);sh->used=0;sh->fdless=0;sh->size=0;sh->seals=0;sh->unlinked=0;sh->anon=0;sh->hash=0;}
            }
        }
        if(fd->device==11 && fd->inode<LN_SOCKS){
            unsigned k=fd->inode,still=0;
            for(unsigned m=0;m<COUNT;m++)for(int j=0;j<LINUX_FILES;j++){
                LinuxFile *q=&linux_state[m].files[j];
                if(q->open && q->device==11 && q->inode==k)still=1;
            }
            if(!still)ln_socks[k].used=0;
        }
        if(fd->device==4 && fd->inode<SOCK_COUNT){
            unsigned k=fd->inode,still=0;
            for(int j=0;j<LINUX_FILES;j++)if(l->files[j].open && l->files[j].device==4 && l->files[j].inode==k){still=1;break;}
            if(!still){
                XClient *xc=x_lookup(l,k);if(xc){x_forget(l,xc);x_zero(xc,sizeof *xc);}
                socket_collect();
            }
        }else if(fd->device==5 && fd->inode<EFD_COUNT){
            unsigned k=fd->inode,still=0;
            for(int j=0;j<LINUX_FILES;j++)if(l->files[j].open && l->files[j].device==5 && l->files[j].inode==k){still=1;break;}
            if(!still){l->efd[k]=0;l->efd_used[k]=0;}
        }else if(fd->device==7 && fd->inode<EPOLL_COUNT){
            unsigned k=fd->inode,still=0;
            for(int j=0;j<LINUX_FILES;j++)if(l->files[j].open && l->files[j].device==7 && l->files[j].inode==k){still=1;break;}
            if(!still)l->ep[k].used=0;
        }
        return 0;
    }
    case 0:case 17:case 19:case 295:{
        if((fd && fd->device==10) || (a<3 && (l->nullstdio&(1u<<a))))return 0;
        if(fd && fd->device==12 && f->rax==0)return proc_read(fd,b,c);
        if(fd && fd->device==8 && f->rax==0)return id_read(l,fd,b,c);
        int vector=f->rax==19 || f->rax==295;
        int positioned=f->rax==17 || f->rax==295;
        if(!a)return positioned?-29:0; // stdin has no seekable backing
        if(!fd)return -9;
        if(fd->device==11){if(positioned)return -29;return ln_recv(fd,b,c,0,0,0,f->rax);}
        if(fd->device==2 && !f->rax)return pointer_read(f,fd,b,c);
        if(fd->device==6){
            if(fd->dir)return -21;
            u64 pos=positioned?f->r10:fd->pos;
            s64 total=0;
            if(!vector){
                s64 r=linux_ramfs_read(fd,b,c,pos);
                if(r<0)return r;
                if(!positioned)fd->pos+=r;
                return r;
            }
            if(c>1024)return -22;
            if(!c)return 0;
            if(!linux_range(b,c*sizeof(u64)*2,0))return -14;
            u64 *vec=(void*)b;
            for(unsigned i=0;i<c;i++){
                s64 r=linux_ramfs_read(fd,vec[2*i],vec[2*i+1],pos+total);
                if(r<0)return total?total:r;
                total+=r;
                if((u64)r<vec[2*i+1])break;
            }
            if(!positioned)fd->pos+=(u32)total;
            return total;
        }
        if(fd->device==5 && fd->inode<EFD_COUNT){
            if(c!=8 || !linux_range(b,8,1))return -22;
            if(!l->efd[fd->inode])return fd->nonblock?-11:-11;
            u64 v=l->efd[fd->inode];l->efd[fd->inode]=0;copy((void*)b,&v,8);return 8;
        }
        if(fd->device==4){
            if(positioned)return -29;
            XClient *xc=x_lookup(l,fd->inode);
            if(xc){
                if(!vector)return x_recv(xc,b,c);
                if(!c || c>64 || !linux_range(b,16*c,0))return -22;
                return x_recv(xc,*(u64*)b,*(u64*)(b+8));
            }
            if(fd->inode>=SOCK_COUNT || !sockets[fd->inode].used)return -9;
            if(sockets[fd->inode].peer!=SOCK_COUNT && sockets[fd->inode].tail==sockets[fd->inode].head && !fd->nonblock && c>0){
                if(!linux_range(b,c,1))return -14;
                retry_nr[current]=f->rax;
                wait_kind[current]=6;tasks[current].sleeping=1;
                return 0;
            }
            return linux_sock_recv(l,fd,b,c);
        }
        if(fd->device==3)return 0; // shared memory has no byte stream; pread returns EOF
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
        u32 size=linux_disk_size(fd->inode);
        s64 total=0;
        for(unsigned i=0;i<c && pos<size && total<16384;i++){
            u64 n=vec[i].len,ptr=vec[i].ptr;
            if(!n)continue;
            if(n>size-pos)n=size-pos;
            if(n>16384u-(unsigned)total)n=16384u-(unsigned)total;
            if(!linux_range(ptr,n,1))return total?total:-14;
            if(linux_disk_read(fd->inode,pos,(void*)ptr,n)<0)return total?total:-5;
            pos+=n;total+=n;
            if(!positioned)fd->pos=pos;
        }
        return total;
    }
    case 8:{
        if(a<3)return -29;
        if(!fd)return -9;
        if(c>2)return -22;
        if(fd->device==2)return -29;
        if(fd->device==6){
            u64 size=fd->dir?0:ramfs_node_size(fd->inode);
            u64 pos=b+(c==0?0:c==1?fd->pos:size);
            if(pos>0x7fffffff)return -22;
            return fd->pos=pos;
        }
        if(fd->device==1){
            u64 offset=b+(c==0?0:c==1?fd->pos:FB_BYTES);
            if(offset>FB_BYTES)return -22;
            return fd->pos=offset;
        }
        u64 pos=b+(c==0?0:c==1?fd->pos:linux_disk_size(fd->inode));
        if(pos>0x7fffffff)return -22;
        return fd->pos=pos;
    }
    case 4:case 5:case 6:case 262:{
        unsigned node=0;int tty=0;
        if(f->rax==5 && fd && fd->device==11)return user_ns_stat(fd->inode,b);
        if(f->rax==5 && fd && fd->device==9)return proc_stat(fd->inode,b);
        if(f->rax!=5){
            char lookup[96];int at=f->rax==262;
            int n=linux_path_read(at?b:a,lookup,sizeof lookup);
            if(n>0 || (n==0 && at && (f->r10&4096))){
                if(device_path(lookup,"/proc/self/ns/user"))return user_ns_stat(l->userns,at?c:b);
                unsigned dir=proc_dir(at?(int)a:-100,lookup);
                if(dir)return proc_stat(dir,at?c:b);
            }
        }
        if(f->rax==262 && (f->r10&4096) && a<3 && linux_range(b,1,0) && !*(u8*)b){
            if(l->closed_stdio&(1u<<a))return -9;
            tty=1;b=c;
        }
        else if(f->rax==5){
            if(!fd && a>2)return -9;
            if(fd && fd->device==6){
                if(fd->inode>=RAMFS_NODES || !ramfs_nodes[fd->inode].used)return -9;
                if(!linux_range(b,144,1))return -14;
                ramfs_stat_fill(fd->inode,b);return 0;
            }
            if(fd && !fd->device)node=fd->inode;else tty=1;
        }else{
            int at=f->rax==262;
            if(at && (f->r10&~0x1900ull))return -22;
            char ppath[96];int plen=linux_path_read(at?b:a,ppath,sizeof ppath);
            if(plen>=0){const char *sub=0;if(ramfs_root_for(ppath,&sub)){unsigned idx;int rc=ramfs_path(ppath,0,2,&idx);if(rc)return rc;u64 sb=at?c:b;if(!linux_range(sb,144,1))return -14;ramfs_stat_fill(idx,sb);return 0;}}
            int rc=linux_resolve(at?(int)a:-100,at?b:a,at && (f->r10&4096),&node,0);
            if(rc)return rc;
            if(at)b=c;
        }
        if(!linux_range(b,144,1))return -14;
        int dir=!tty && fs_table(0,node,&listing)==0;
        unsigned size=tty?0:linux_disk_size(node);
        for(unsigned i=0;i<144;i++)((u8*)b)[i]=0;
        *(u64*)b=1;*(u64*)(b+8)=tty?1:node;*(u64*)(b+16)=1;
        *(u32*)(b+24)=tty?0020600:dir?0040555:0100555;
        *(u32*)(b+28)=visible_id(linux_state+MM(current),0);*(u32*)(b+32)=visible_id(linux_state+MM(current),1);
        *(u64*)(b+48)=size;*(u64*)(b+56)=4096;*(u64*)(b+64)=(size+511)/512;
        return 0;
    }
    case 137:case 138:{ // statfs / fstatfs
        if(!linux_range(b,120,1))return -14;
        for(unsigned i=0;i<120;i++)((u8*)b)[i]=0;
        Volume v;
        if(fs_stat(0,&v)<0)return -5;
        u64 *q=(void*)b;
        q[0]=0x2011BAB0ull;q[1]=v.sectorSize?4096:4096;
        q[2]=v.dataSectors;q[3]=v.freeSectors;q[4]=v.freeSectors;
        q[5]=v.inodes;q[6]=v.inodes>v.usedInodes?v.inodes-v.usedInodes:0;
        q[8]=255;q[9]=4096;
        return 0;
    }
    case 217:{
        if(!fd || !fd->dir)return -20;
        if(fd->device==9)return proc_list(fd,b,c);
        if(fd->device==6)return ramfs_getdents(fd,b,c);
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
    case 28:return linux_advise(a,b,c);
    case 12:return linux_brk(a);
    case 9:{s64 rc=linux_map(f);if(rc<0&&current==wide_owner){loghex("MMAPFAIL addr/len/flags",f->rdi,f->rsi,f->r10);loghex("MMAPFAIL fd/prot/ret",f->r8,f->rdx,rc);}return rc;}
    case 10:{s64 rc=vm_change(a,b,c,0);if(rc<0&&current==wide_owner)loghex("MPROTFAIL addr/len/prot",a,b,c);return rc;}
    case 11:{s64 rc=vm_change(a,b,0,1);if(rc<0&&current==wide_owner)loghex("MUNMAPFAIL addr/len",a,b,0);return rc;}
    case 158: // arch_prctl, FS-based thread-local storage
        if(a==0x1002){
            if(b && !linux_range(b,1,0))return -14;
            linux_fs[current]=b;set_msr(0xc0000100,b);return 0;
        }
        if(a==0x1003){
            if(!linux_range(b,8,1))return -14;
            *(u64*)b=linux_fs[current];return 0;
        }
        return -22;
    case 318:{
        if(c&~7ull)return -22;
        if(!b)return 0;
        if(b>256)b=256;
        if(!linux_range(a,b,1))return -14;
        return linux_random((u8*)a,b)?(s64)b:-38;
    }
    case 13:{ // rt_sigaction, kernel sigset_t = 8 bytes on x86-64
        if(!a || a>64 || f->r10!=8 || (b && (a==9 || a==19)))return -22;
        if((b && !linux_range(b,32,0)) || (c && !linux_range(c,32,1)))return -14;
        u64 bit=1ull<<(a-1),handler=b?*(u64*)b:0;
        if(c){
            u64 old[4]={l->sigact[a],0,0,0};
            copy((void*)c,old,sizeof old);
        }
        if(b){l->sigact[a]=handler;l->ignored=(l->ignored&~bit)|(handler<2?handler?bit:0:0);}
        return 0;
    }
    case 14:{ // rt_sigprocmask
        if(f->r10!=8 || (b && a>2))return -22;
        if((b && !linux_range(b,8,0)) || (c && !linux_range(c,8,1)))return -14;
        u64 set=b?*(u64*)b:0;
        if(c)*(u64*)c=l->mask;
        if(b)l->mask=(a==0?l->mask|set:a==1?l->mask&~set:set)&~((1ull<<8)|(1ull<<18));
        return 0;
    }
    case 89:case 267:{ // readlink / readlinkat
        if(f->rax==267){a=b;b=c;c=f->r10;}
        if(!c)return -22;
        char path[64];unsigned n=0;
        for(;;){
            if(n==sizeof path)return -36;
            if(!linux_range(a+n,1,0))return -14;
            if(!(path[n]=*(char*)(a+n)))break;
            n++;
        }
        if(device_path(path,"/proc/self/ns/user"))return user_ns_link(l->userns,b,c);
        if(device_path(path,"/proc/self/exe")==0 && device_path(path,"/proc/thread-self/exe")==0){
            const char *sub=0;
            if(ramfs_root_for(path,&sub)){
                unsigned idx;int rc=ramfs_path(path,0,3,&idx);if(rc)return rc;
                RamNode *rn=&ramfs_nodes[idx];if(rn->type!=3)return -22;
                unsigned len=rn->size;if(len>c)len=(unsigned)c;
                if(!linux_range(b,len,1))return -14;
                for(unsigned done=0;done<len;){
                    unsigned bi=done/RAMFS_BS,bo=done%RAMFS_BS;
                    unsigned k=ramfs_block_at(rn,bi,0);
                    unsigned chunk=len-done;if(chunk>RAMFS_BS-bo)chunk=RAMFS_BS-bo;
                    if(k)copy((void*)(b+done),ramfs_blocks[k].data+bo,chunk);
                    else for(unsigned j=0;j<chunk;j++)((u8*)b)[done+j]=0;
                    done+=chunk;
                }
                return (s64)len;
            }
            return -2;
        }
        unsigned m=MM(current);
        const char *name=images[m].path;
        if(!images[m].vol && name[0]=='/' && name[1]=='L' && name[2]=='i' &&
           name[3]=='n' && name[4]=='u' && name[5]=='x' && name[6]=='/')name+=6;
        n=0;while(n<c && name[n])n++;
        if(!linux_range(b,n,1))return -14;
        copy((void*)b,name,n);return n;
    }
    case 202:{ // futex with blocking per-thread wait queues (private words)
        u32 cmd=(u32)(b&127u);
        if(a&3)return -22;
        unsigned m=MM(current);
        if(cmd==0 || cmd==9){ // WAIT / WAIT_BITSET
            int bitset=cmd==9;
            u32 bits=bitset?(u32)f->r9:~0u;
            if(bitset && !bits)return -22;
            if(!linux_range(a,4,0))return -14;
            if(*(volatile u32*)a!=(u32)c)return -11;
            if(wait_kind[current])return -16; // recursive wait is invalid
            unsigned deadline=0;
            if(f->r10){
                if(!linux_range(f->r10,16,0))return -14;
                u64 *ts=(void*)f->r10;
                int rt=bitset && (b&256u);
                int rc=linux_futex_deadline(ts[0],ts[1],bitset,rt,&deadline);
                if(rc)return rc;
            }
            wait_kind[current]=1;wait_addr[current]=a;wait_bits[current]=bits;
            wait_deadline[current]=deadline;tasks[current].sleeping=1;
            return 0;
        }
        if(cmd==1 || cmd==10){ // WAKE / WAKE_BITSET
            u32 mask=cmd==10?(u32)f->r9:~0u;
            if(cmd==10 && !mask)return -22;
            return linux_futex_wake(m,a,mask,(int)c);
        }
        if(cmd==3 || cmd==4){ // REQUEUE / CMP_REQUEUE
            if(cmd==4){if(!linux_range(a,4,0))return -14;if(*(volatile u32*)a!=(u32)f->r9)return -11;}
            u64 addr2=f->r8;
            if((addr2&3) || !linux_range(addr2,4,0))return (addr2&3)?-22:-14;
            int nr_wake=(int)c,nr_req=(int)f->r10,count=0;
            count=linux_futex_wake(m,a,~0u,nr_wake);
            for(unsigned t=0;t<COUNT && nr_req>0;t++){
                if(!tasks[t].alive || !tasks[t].sleeping || wait_kind[t]!=1)continue;
                if(MM(t)!=m || wait_addr[t]!=a)continue;
                wait_addr[t]=addr2;nr_req--;count++;
            }
            return count;
        }
        if(cmd==5){ // WAKE_OP: optionally modify *uaddr2, then wake two words
            u64 addr2=f->r8;u32 val3=(u32)f->r9;
            if((addr2&3) || !linux_range(addr2,4,0))return (addr2&3)?-22:-14;
            volatile u32 *w2=(void*)addr2;u32 old=*w2,op=val3>>28,oparg=(val3>>12)&0xfff,cmparg=val3&0xfff;
            u32 nv=op==0?oparg:op==1?old+oparg:op==2?old|oparg:op==3?old&~oparg:op==4?old^oparg:old;
            *w2=nv;
            int cmp=(val3>>24)&0xf,ok=0;
            switch(cmp){case 0:ok=old==cmparg;break;case 1:ok=old!=cmparg;break;
                case 2:ok=(int)old<(int)cmparg;break;case 3:ok=(int)old<=(int)cmparg;break;
                case 4:ok=(int)old>(int)cmparg;break;case 5:ok=(int)old>=(int)cmparg;break;}
            int n=linux_futex_wake(m,a,~0u,(int)c);
            if(ok)n+=linux_futex_wake(m,addr2,~0u,(int)f->r10);
            return n;
        }
        // PI futexes are not required by the browser UI process; report unsupported.
        loghex("FUTEX unsupported",cmd,a,current);
        return -38;
    }
    case 56:return linux_clone(f);
    case 57:return spawning()?-11:linux_fork(f,17);
    case 59:return linux_exec(a,b,c);
    case 61:return linux_wait4(f);
    case 435:return -38; // clone3: glibc falls back to clone(56)
    case 213:case 291:{ // epoll_create / epoll_create1
        if(f->rax==213 && (int)a<=0)return -22;
        unsigned k=EPOLL_COUNT;
        for(unsigned j=0;j<EPOLL_COUNT;j++)if(!l->ep[j].used){k=j;break;}
        if(k==EPOLL_COUNT)return -24;
        l->ep[k].used=1;l->ep[k].n=0;
        int fdn=linux_fd_install(MM(current),(LinuxFile){k,0,1,0,7,1,0,0,0});
        if(fdn<3){l->ep[k].used=0;return -24;}
        return fdn;
    }
    case 233:{ // epoll_ctl(epfd, op, fd, event)
        if(!fd || fd->device!=7 || fd->inode>=EPOLL_COUNT || !l->ep[fd->inode].used)return -9;
        int target=(int)c;
        if(target<0 || target>=3+LINUX_FILES)return -9;
        u32 ev=0;u64 data=0;
        if(b!=2){
            if(!f->r10 || !linux_range(f->r10,12,0))return -14;
            copy(&ev,(void*)f->r10,4);copy(&data,(void*)(f->r10+4),8);
        }
        LinuxEpoll *ep=&l->ep[fd->inode];
        int at=-1;for(unsigned i=0;i<ep->n;i++)if((int)ep->it[i].fd==target){at=(int)i;break;}
        if(b==1){
            if(at>=0)return -17;
            if(ep->n>=16)return -28;
            at=(int)ep->n++;
        }else if(b==2){
            if(at<0)return -2;
            for(unsigned i=(unsigned)at;i+1<ep->n;i++)ep->it[i]=ep->it[i+1];
            ep->n--;return 0;
        }else if(b==3){
            if(at<0)return -2;
        }else return -22;
        ep->it[at]=(LinuxEpItem){(u32)target,ev,data};
        return 0;
    }
    case 232:case 281:{ // epoll_wait / epoll_pwait
        if(!fd || fd->device!=7 || fd->inode>=EPOLL_COUNT || !l->ep[fd->inode].used)return -9;
        if((int)c<=0 || c>1024 || !linux_range(b,c*12,1))return -22;
        int ready=linux_epoll_eval(l,fd->inode,b,(unsigned)c);
        if(ready)return ready;
        if((s64)f->r10==0)return 0;
        unsigned dl=0;
        if((s64)f->r10>0){
            u64 ms=(u64)(s64)f->r10,dt=(ms*1000000ull+9999999ull)/10000000ull;
            dl=ticks+(unsigned)(dt?dt:1);
        }
        wait_kind[current]=5;retry_nr[current]=f->rax;ep_deadline[current]=dl;
        tasks[current].sleeping=1;return 0;
    }
    case 7:case 271:{ // poll / ppoll (blocking wait, woken by writes or timeout)
        if(b>4096 || !linux_range(a,b*8,1))return -22;
        if(f->rax==271 && c && !linux_range(c,16,0))return -14;
        int ready=linux_poll_eval(l,a,b);
        if(ready)return ready;
        unsigned dl=0;
        if(f->rax==7){
            if(c==0)return 0;
            if((s64)c>0){u64 ms=(u64)(s64)c,dt=(ms*1000000ull+9999999ull)/10000000ull;dl=ticks+(unsigned)(dt?dt:1);}
        }else if(c){
            u64 *ts=(u64*)c;int rc=linux_futex_deadline(ts[0],ts[1],0,0,&dl);
            if(rc==-110)return 0;if(rc)return rc;
        }
        wait_kind[current]=4;retry_nr[current]=f->rax;poll_deadline[current]=dl;
        tasks[current].sleeping=1;return 0;
    }
    case 24: // sched_yield: let peers run, complete on the next tick
        wait_kind[current]=3;wait_deadline[current]=ticks+1;tasks[current].sleeping=1;return 0;
    case 35:case 230:{ // nanosleep / clock_nanosleep
        u64 req=f->rax==230?c:a,rem=f->rax==230?f->r10:b;
        int abs=f->rax==230 && (b&1);
        if(f->rax==230 && a!=0 && a!=1)return -22;
        if(!linux_range(req,16,0))return -14;
        u64 *ts=(void*)req;unsigned deadline=0;
        int rc=linux_futex_deadline(ts[0],ts[1],abs,a==1 && f->rax==230,&deadline);
        if(rc==-110)return abs?0:rc;
        if(rc)return rc;
        if(rem){if(!linux_range(rem,16,1))return -14;*(u64*)rem=0;*(u64*)(rem+8)=0;}
        wait_kind[current]=2;wait_deadline[current]=deadline;tasks[current].sleeping=1;
        return 0;
    }
    case 131:{ // rt_sigaltstack
        if(b && !linux_range(b,24,0))return -14;
        if(c && !linux_range(c,24,1))return -14;
        if(c){*(u64*)c=f->r10?0:0;*(u32*)(c+8)=2;*(u64*)(c+16)=0;}
        return 0;
    }
    case 272:{ // unshare
#ifdef LINUX_TRACE
        loghex("unshare flags/pid/ns",a,stats.proc[MM(current)].instance,l->userns);
#endif
        if(!a)return 0;
        if(a!=0x10000000ull)return -38;
        for(unsigned t=0;t<COUNT;t++)if(t!=current && tasks[t].alive && MM(t)==MM(current))return -22;
        if(l->userns && (user_maps[l->userns].uid==~0u || user_maps[l->userns].gid==~0u))return -1;
        for(int j=0;j<LINUX_FILES;j++)if(l->files[j].open && l->files[j].device==8)return -16;
        unsigned ns=new_user_map();if(!ns)return -28;
        l->userns=ns;return 0;
    }
    case 125:case 126:{ // capget / capset. No Linux task owns any privileged capability.
        if(!linux_range(a,8,0))return -14;
        u32 *hdr=(u32*)a;
        unsigned count=hdr[0]==0x19980330?3:6;
        if(hdr[0]!=0x19980330 && hdr[0]!=0x20071026 && hdr[0]!=0x20080522){
            if(!linux_range(a,4,1))return -14;
            hdr[0]=0x20080522;return f->rax==125 && !b?0:-22;
        }
        if(hdr[1] && hdr[1]!=linux_tid[current])return f->rax==125?-3:-1;
        if(!b && f->rax==125)return 0;
        if(!linux_range(b,4*count,f->rax==125))return -14;
        for(unsigned j=0;j<count;j++){
            if(f->rax==125)((u32*)b)[j]=0;
            else if(((u32*)b)[j])return -1;
        }
        return 0;
    }
    case 157:{ // prctl
        if(a==38){if(b!=1 || c || f->r10 || f->r8)return -22;l->nnp=1;return 0;}
        if(a==39)return l->nnp;
        if(a==22 || a==21)return -38;
        if(a==15 && b){if(!linux_range(b,16,0))return -14;return 0;}
        if(a==16 && b){if(!linux_range(b,16,1))return -14;*(u64*)b=0;return 0;}
        return 0;
    }
    case 234:case 200:{ // tgkill / tkill: threads exist; no pending signal frames yet
        unsigned tid=(unsigned)(f->rax==234?c:a);
        for(unsigned u=0;u<COUNT;u++)if(tasks[u].alive && linux_tid[u]==tid)return 0;
        return -3;
    }
    case 273: // set_robust_list
        if(b!=24 || !a || !linux_range(a,24,0))return -22;
        robust_head[current]=a;return 0;
    case 274:{ // get_robust_list
        if(!c || !linux_range(c,8,1))return -14;
        *(u64*)c=robust_head[current];if(f->r10){if(!linux_range(f->r10,8,1))return -14;*(u64*)f->r10=24;}
        return 0;
    }
    case 324: // membarrier: single CPU, no cross-core barriers needed
        if(a==0)return 1; // QUERY
        return 0;
    case 334:return -38; // rseq registration is optional
    case 218: // set_tid_address: clear this word and wake waiters on thread exit
        if(a && !linux_range(a,4,1))return -14;
        clear_tid[current]=a;return (s64)linux_tid[current];
    case 186:return linux_tid[current];
    case 204:{ // sched_getaffinity: advertise one online CPU
        if(b<8)return -22;
        if(!linux_range(c,b,1))return -14;
        for(u64 i=0;i<b;i++)((u8*)c)[i]=0;
        *(u64*)c=1;return 8;
    }
    case 39:return stats.proc[MM(current)].instance;
    case 110:return linux_parent(MM(current)); // getppid
    case 112:{ // setsid
        unsigned pid=stats.proc[MM(current)].instance;
        if(l->pgid==pid)return -1;
        l->sid=l->pgid=pid;return pid;
    }
    case 111:return l->pgid;
    case 121:case 124:
        if(!a || a==stats.proc[MM(current)].instance)return f->rax==121?l->pgid:l->sid;
        for(unsigned j=APP_FIRST;j<LINUX_OWNERS;j++)if(linux_state[j].brk && stats.proc[j].instance==a)
            return f->rax==121?linux_state[j].pgid:linux_state[j].sid;
        return -3;
    case 102:case 107:return visible_id(l,0);
    case 104:case 108:return visible_id(l,1);
    case 117:case 119:{
        unsigned id=visible_id(l,f->rax==119);
        if(((u32)a!=~0u && a!=id)||((u32)b!=~0u && b!=id)||((u32)c!=~0u && c!=id))return -1;
        return 0;
    }
    case 118:case 120:{ // getresuid / getresgid
        u64 p[3]={a,b,c};
        for(unsigned k=0;k<3;k++)if(p[k]){if(!linux_range(p[k],4,1))return -14;*(u32*)p[k]=visible_id(l,f->rax==120);}
        return 0;
    }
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
    case 96:case 201:case 228:{ // gettimeofday, time, clock_gettime
        u64 sec;unsigned ns;
        if(f->rax==228 && a!=0 && a!=5){
            if(a!=1 && a!=4 && a!=6 && a!=7 && a!=2 && a!=3)return -22;
            sec=ticks/100;ns=ticks%100*10000000;
        }else if(!linux_wall(&sec,&ns))return -5;
        if(f->rax==201){
            if(a){if(!linux_range(a,8,1))return -14;*(u64*)a=sec;}
            return sec;
        }
        if(f->rax==96){
            if(b){if(!linux_range(b,8,1))return -14;*(u64*)b=0;}
            if(!a)return 0;
            b=a;ns/=1000;
        }
        if(!linux_range(b,16,1))return -14;
        *(u64*)b=sec;*(u64*)(b+8)=ns;return 0;
    }
    case 332:return linux_statx(l,a,b,c,f->r10,f->r8);
    case 302:{ // prlimit64
        if(f->r10){
            if(!linux_range(f->r10,16,1))return -14;
            linux_rlimit((int)b,(u64*)f->r10);
        }
        (void)c;return 0;
    }
    case 16:return fd && fd->device==1?fb_ioctl(b,c):-25;
    default:{
        static u64 seen[8];
        unsigned nr=(unsigned)f->rax;
        if(nr<512 && !(seen[nr>>6]&(1ull<<(nr&63)))){
            seen[nr>>6]|=1ull<<(nr&63);
            loghex("LINUX ENOSYS nr/a/b",nr,a,b);
        }
        return -38;
    }
    }
}
