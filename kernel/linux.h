// Linux x86-64 user ABI. Compiled inside core.c to share task and scheduler state.
// The initial single-CPU implementation uses one terminal ring and a private,
// read-only /Linux tree. It grants no native capabilities to the ELF process.
typedef struct { unsigned inode,pos,open,dir; } LinuxFile;
typedef struct { unsigned brk,heap,map,fs; LinuxFile files[8]; } LinuxState;
static LinuxState linux_state[COUNT];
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
    p->pd[0][2]=(u64)p->pt|7;p->pd[0][3]=(u64)(p->pt+512)|7;
    linux_state[i].heap=linux_state[i].brk=0x400000+loaded_linux;
    linux_state[i].map=0x7e0000;
    char *text=(char*)(dst+SIZE-1024);
    u64 *stack=(u64*)(dst+SIZE-2048);
    unsigned pos=0,argc=0;
    const char *s=images[i].path;
    for(const char *q=s;*q;q++)if(*q=='/')s=q+1;
    stack[++argc]=0x800000-1024;
    while(*s)text[pos++]=*s++;
    text[pos++]=0;
    s=images[i].args;
    while(*s && argc<64){
        while(*s==' ')s++;
        if(!*s)break;
        stack[++argc]=0x800000-1024+pos;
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
    f->cs=0x3b;f->usp=0x800000-2048;
    request=10;tasks[0].sleeping=0;
}
static int linux_range(u64 a,u64 n,int write){
    if(a<0x400000 || a>=0x800000 || n>0x800000-a)return 0;
    unsigned bits=write?7:5;
    for(u64 i=a&~4095ull;i<a+n;i+=4096)
        if((tasks[current].pt[(i-0x400000)>>12]&bits)!=bits)return 0;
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
static int linux_open(u64 ptr,u64 flags){
    if(flags&(3|64|512|1024))return -30;
    char path[144];copy(path,"/Linux/",8);
    unsigned j=7;
    for(;;ptr++){
        if(!linux_range(ptr,1,0))return -14;
        char ch=*(char*)ptr;
        if(!ch)break;
        if(j>=sizeof path-1)return -36;
        if(ch=='\\' || (ch=='.' && path[j-1]=='.'))return -13;
        if(ch=='/' && path[j-1]=='/')continue;
        path[j++]=ch;
    }
    if(j>7 && path[j-1]=='/')j--;
    path[j]=0;
    u32 node;
    if(fs_lookup(0,path,&node)<0)return -2;
    LinuxFile *files=linux_state[current].files;
    for(int k=0;k<8;k++)if(!files[k].open){
        int dir=fs_table(0,node,&listing)==0;
        if((flags&65536) && !dir)return -20;
        files[k]=(LinuxFile){node,0,1,dir};
        return k+3;
    }
    return -24;
}
static s64 linux_call(Frame *f){
    u64 a=f->rdi,b=f->rsi,c=f->rdx;
    LinuxState *l=linux_state+current;
    LinuxFile *fd=a>=3 && a<11 && l->files[a-3].open?l->files+a-3:0;
    switch(f->rax){
    case 60:case 231:
        tasks[current].alive=stats.proc[current].alive=0;
        pending[current]=0;stats.late&=~(1u<<current);
        ready_pos=in_pos;tasks[10].sleeping=tasks[0].sleeping=0;
        logline(a?"ELF exit nonzero":"ELF exit 0");return 0;
    case 1:return linux_write(a,b,c);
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
    case 2:return linux_open(a,b);
    case 257:return (int)a==-100?linux_open(b,c):-9;
    case 3:if(!fd)return -9;fd->open=0;return 0;
    case 0:case 17:{
        if(!a)return 0; // no interactive stdin yet
        if(!fd)return -9;
        if(fd->dir)return -21;
        if(!linux_range(b,c,1))return -14;
        u64 pos=f->rax==17?f->r10:fd->pos;
        u32 size=fs_size(0,fd->inode);
        if(pos>=size || !c)return 0;
        if(c>size-pos)c=size-pos;
        if(c>16384)c=16384;
        if(fs_read_at(0,fd->inode,pos,(void*)b,c)<0)return -5;
        if(!f->rax)fd->pos+=c;
        return c;
    }
    case 8:{
        if(!fd || c>2)return -22;
        u64 pos=b+(c==0?0:c==1?fd->pos:fs_size(0,fd->inode));
        if(pos>0x7fffffff)return -22;
        return fd->pos=pos;
    }
    case 5:{
        if(!fd && a>2)return -9;
        if(!linux_range(b,144,1))return -14;
        for(unsigned i=0;i<144;i++)((u8*)b)[i]=0;
        *(u64*)(b+8)=fd?fd->inode:1;*(u64*)(b+16)=1;
        *(u32*)(b+24)=fd?(fd->dir?0040555:0100444):0020600;
        *(u64*)(b+48)=fd?fs_size(0,fd->inode):0;*(u64*)(b+56)=4096;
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
    case 12:if(a>=l->heap && a<=l->map)l->brk=a;return l->brk;
    case 9:{ // private anonymous or file-backed mapping, eagerly populated
        if(a || !b || b>SIZE || (c!=1 && c!=3) || (f->r10!=2 && f->r10!=34))return -22;
        unsigned n=(b+4095)&~4095ull;
        if(n>l->map-l->brk)return -12;
        unsigned start=l->map-n;
        if(!linux_range(start,n,1))return -12;
        unsigned bytes=0;
        if(f->r10==2){
            if(f->r8<3 || f->r8>=11)return -9;
            LinuxFile *file=&l->files[f->r8-3];
            if(!file->open)return -9;
            if(file->dir)return -19;
            u32 length=fs_size(0,file->inode);
            if((f->r9&4095) || f->r9>=length || n-4096>=length-f->r9)return -22;
            bytes=length-f->r9;
            if(bytes>n)bytes=n;
            if(fs_read_at(0,file->inode,f->r9,(u8*)(u64)start,bytes)<0)return -5;
        }
        for(unsigned j=bytes;j<n;j++)*(u8*)(u64)(start+j)=0;
        if(c==1)for(unsigned p=start;p<l->map;p+=4096){
            tasks[current].pt[(p-0x400000)>>12]&=~2ULL;
            asm volatile("invlpg (%0)"::"r"((u64)p):"memory");
        }
        return l->map=start;
    }
    case 11:{
        if(a!=l->map || !b || b>0x7e0000-a)return -22;
        unsigned end=a+((b+4095)&~4095ull);
        for(unsigned p=l->map;p<end;p+=4096){
            tasks[current].pt[(p-0x400000)>>12]|=2;
            asm volatile("invlpg (%0)"::"r"((u64)p):"memory");
        }
        l->map=end;return 0;
    }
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
    case 16:return -25;
    default:return -38;
    }
}
