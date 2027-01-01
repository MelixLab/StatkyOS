// Linux private mappings. Page tables are supervisor-only in every address
// space. A task sees its own frames through a separate 64 MiB user window.
// Single-CPU syscall/exit paths run with interrupts masked.
enum { VM_BASE=0x60000000, VM_PAGES=16384, VM_END=VM_BASE+VM_PAGES*4096,
       FRAME_BASE=0x10000000, FRAME_COUNT=65536 };
#define VM_DATA __attribute__((section(".linuxvm"),aligned(4096)))
// ET_EXEC uses low addresses up to the supervisor tables at 16 MiB.
// PIE and its dependencies have a distinct 32 MiB range. The loader only
// sees a temporary supervisor alias while constructing the new task.
enum { IMAGE_PAGES=8192, IMAGE_ALIAS=0x48000000, PIE_BASE=0x40000000,
       SLAB_PAGES=768, STACK_BOTTOM=BASE+(SLAB_PAGES+1)*4096 };
static u64 image_pt[COUNT][IMAGE_PAGES] VM_DATA;
static unsigned linux_build_slot;
static u64 vm_pt[COUNT][VM_PAGES] VM_DATA;
static u32 free_frame[FRAME_COUNT] VM_DATA;
static unsigned available;
static u64 vm_nx;
static void linux_vm_init(void){
    unsigned count=*(volatile u32*)0x600;
    if(!count || count>64)return;
    // The lower 256 MiB contain the kernel, DMA, native slabs and surfaces.
    // Never recycle reserved firmware ranges or a RAM-backed ISO image.
    u64 iso=*(volatile u32*)0x500==0x314f5349u?*(volatile u32*)0x504:0;
    for(unsigned i=0;i<FRAME_COUNT;i++){
        u64 pa=FRAME_BASE+4096*i;
        if(iso && pa>=iso && pa<iso+0x4000000)continue;
        int usable=0;
        for(unsigned j=0;j<count;j++){
            volatile u64 *r=(volatile u64*)(0x610UL+24*j);
            u64 start=r[0],size=r[1];
            if(!size || start>pa+4095 || (start<=pa && pa-start>=size))continue;
            if((u32)r[2]!=1){usable=0;break;}
            if(start<=pa && size-(pa-start)>=4096)usable=1;
        }
        if(usable)free_frame[available++]=pa;
    }
    unsigned a,b,c,d;
    asm volatile("cpuid":"=a"(a),"=b"(b),"=c"(c),"=d"(d):"a"(0x80000001u));
    if(d&(1u<<20)){
        asm volatile("rdmsr":"=a"(a),"=d"(d):"c"(0xc0000080u));
        asm volatile("wrmsr"::"a"(a|0x800u),"d"(d),"c"(0xc0000080u));
        vm_nx=1ull<<63;
    }
}
static void vm_flush(unsigned page){
    asm volatile("invlpg (%0)"::"r"((u64)VM_BASE+4096ull*page):"memory");
}
static void image_flush(u64 addr){
    asm volatile("invlpg (%0)"::"r"(addr):"memory");
}
static void image_free(unsigned i,unsigned first,unsigned end){
    for(unsigned j=first;j<end;j++){
        u64 *pte=&image_pt[i][j];
        if(*pte && j>=SLAB_PAGES)free_frame[available++]=(u32)*pte&~4095u;
        *pte=0;
    }
}
static void image_directory(unsigned i,unsigned va,unsigned pages,int install){
    for(unsigned j=0;j<pages;j+=512){
        unsigned addr=va+j*4096;
        tasks[i].pd[addr>>30][(addr>>21)&511]=install?((u64)&image_pt[i][j]|7):0;
    }
}
unsigned linux_image_begin(unsigned base){
    unsigned i=linux_build_slot;
    if(!paging || i<APP_FIRST || i==SVC_SLOT || i>=COUNT)return 0;
    LinuxState *l=&linux_state[i];
    l->base=base;l->map=base==PIE_BASE?PIE_BASE+IMAGE_PAGES*4096:0x1000000;
    for(unsigned j=0;j<IMAGE_PAGES;j++)image_pt[i][j]=0;
    for(unsigned j=0;j<IMAGE_PAGES;j+=512)
        tasks[current].pd[1][64+j/512]=(u64)&image_pt[i][j]|3;
    return IMAGE_ALIAS;
}
static int image_allocate(unsigned i,unsigned first,unsigned end,unsigned alias){
    if(end>IMAGE_PAGES)return 0;
    unsigned need=0;
    for(unsigned j=first;j<end;j++)if(!image_pt[i][j] && j>=SLAB_PAGES)need++;
    if(need>available)return 0;
    for(unsigned j=first;j<end;j++){
        if(image_pt[i][j])continue;
        unsigned pa=j<SLAB_PAGES?slab_base(i)+4096*j:free_frame[--available];
        image_pt[i][j]=pa|7ull|vm_nx;
        u64 ptr=alias+4096*j;image_flush(ptr);
        unsigned n=512;
        asm volatile("rep stosq":"+D"(ptr),"+c"(n):"a"(0):"memory");
    }
    return 1;
}
int linux_image_segment(unsigned offset,unsigned size,unsigned flags){
    unsigned i=linux_build_slot,first=offset>>12,end=(offset+size+4095)>>12;
    if(!image_allocate(i,first,end,IMAGE_ALIAS))return 0;
    for(unsigned j=first;j<end;j++){
        // The kernel alias stays writable until relocation completes.
        u64 *e=&image_pt[i][j];
        if((flags&1) && (*e&0x400))return 0;
        if((flags&2) && (*e&0x200))return 0;
        if(flags&1)*e|=0x200;
        if(flags&2)*e|=0x400;
    }
    return 1;
}
static void linux_image_finish(unsigned i,int success){
    LinuxState *l=&linux_state[i];
    if(!l->base)return;
    for(unsigned j=0;j<IMAGE_PAGES/512;j++)tasks[current].pd[1][64+j]=0;
    for(unsigned j=0;j<IMAGE_PAGES;j++){
        u64 *pte=&image_pt[i][j];
        if(!*pte)continue;
        image_flush(IMAGE_ALIAS+4096*j);
        if(*pte&0x200)*pte&=~vm_nx;
        if(!(*pte&0x400))*pte&=~2ull;
        *pte&=~0x600ull;
    }
    if(!success){image_free(i,0,IMAGE_PAGES);l->base=0;}
}
static unsigned linux_brk(u64 addr){
    LinuxState *l=&linux_state[current];
    if(addr<l->heap || addr>l->map)return l->brk;
    unsigned before=(l->brk-l->base+4095)/4096,after=(addr-l->base+4095)/4096;
    if(after>before && !image_allocate(current,before,after,l->base))return l->brk;
    if(after<before){
        image_free(current,after,before);
        for(unsigned j=after;j<before;j++)image_flush(l->base+j*4096);
    }
    stats.proc[current].privateKB+=4*(after-before);
    return l->brk=addr;
}
static void linux_release(unsigned i){
    LinuxState *l=&linux_state[i];
    if(!l->brk)return;
    image_directory(i,l->base,(l->map-l->base)/4096,0);
    image_free(i,0,IMAGE_PAGES);
    l->base=0;
    for(unsigned j=0;j<VM_PAGES;j++){
        u64 *pte=&vm_pt[i][j];
        if(!*pte)continue;
        free_frame[available++]=(u32)*pte&~4095u;
        *pte=0;
        if(current==i)vm_flush(j);
    }
    for(unsigned j=0;j<VM_PAGES/512;j++)tasks[i].pd[1][256+j]=0;
    linux_state[i].brk=0;
}
static void linux_install_vm(unsigned i){
    for(unsigned j=0;j<VM_PAGES;j++)vm_pt[i][j]=0;
    for(unsigned j=0;j<VM_PAGES/512;j++)
        tasks[i].pd[1][256+j]=(u64)&vm_pt[i][512*j]|7;
}
static s64 vm_change(u64 addr,u64 len,u64 prot,int release){
    if(addr<VM_BASE || addr>=VM_END || (addr&4095) || !len || len>VM_END-addr)return -22;
    unsigned first=(addr-VM_BASE)/4096,end=first+(len+4095)/4096;
    u64 *tab=vm_pt[current];
    if(!release){
        if(prot!=0 && prot!=1 && prot!=3)return -22;
        for(unsigned j=first;j<end;j++)if(!tab[j])return -12;
    }
    for(unsigned j=first;j<end;j++){
        if(!tab[j])continue;
        unsigned pa=(u32)tab[j]&~4095u;
        if(release){
            free_frame[available++]=pa;tab[j]=0;
            stats.proc[current].privateKB-=4;
        }else tab[j]=pa|vm_nx|(prot==3?7:prot==1?5:0);
        vm_flush(j);
    }
    return 0;
}
static s64 linux_map(Frame *f){
    u64 length=f->rsi,prot=f->rdx,flags=f->r10;
    if(!length || (prot!=0 && prot!=1 && prot!=3) || (flags!=2 && flags!=34))return -22;
    if(length>VM_END-VM_BASE)return -12;
    unsigned pages=(length+4095)/4096,bytes=0,node=0;
    if(flags==2){
        if(f->r8<3 || f->r8>=3+LINUX_FILES)return -9;
        LinuxFile *file=&linux_state[current].files[f->r8-3];
        if(!file->open)return -9;
        if(file->dir || file->device)return -19;
        node=file->inode;
        unsigned size=fs_size(0,node);
        if((f->r9&4095) || f->r9>=size || (pages-1)*4096>=size-f->r9)return -22;
        bytes=size-f->r9;if(bytes>pages*4096)bytes=pages*4096;
    }
    if(pages>available)return -12;
    u64 *tab=vm_pt[current];unsigned run=0,first=0;
    for(unsigned j=0;j<VM_PAGES;j++){
        run=tab[j]?0:run+1;
        if(run==pages){first=j+1-pages;break;}
    }
    if(run!=pages)return -12;
    for(unsigned j=first;j<first+pages;j++){
        tab[j]=free_frame[--available]|vm_nx|7;vm_flush(j);
    }
    stats.proc[current].privateKB+=pages*4;
    u64 start=VM_BASE+4096*first;
    if(bytes && fs_read_at(0,node,f->r9,(u8*)start,bytes)<0){
        vm_change(start,length,0,1);return -5;
    }
    void *dst=(void*)(start+bytes);u64 n=pages*4096-bytes;
    asm volatile("rep stosb":"+D"(dst),"+c"(n):"a"(0):"memory");
    if(prot!=3)vm_change(start,length,prot,0);
    return start;
}

static unsigned linux_private_kb(unsigned i){
    unsigned pages=1024-SLAB_PAGES-1;
    for(unsigned j=0;j<IMAGE_PAGES;j++)if(image_pt[i][j])pages++;
    for(unsigned j=0;j<VM_PAGES;j++)if(vm_pt[i][j])pages++;
    return pages*4+sizeof tasks[i].stack/1024;
}
