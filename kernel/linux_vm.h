// Linux private mappings. Page tables are supervisor-only in every address
// space. Small fixed 32-bit mappings use a 128 MiB window; ordinary anonymous
// mmap requests use the sparse 64-bit branch, so no artificial per-process
// memory ceiling is imposed by the compositor/loader window.
enum { VM_BASE=0x60000000, VM_PAGES=32768, VM_END=VM_BASE+VM_PAGES*4096 };
#define VM_DATA __attribute__((section(".linuxvm"),aligned(4096)))
#define VM_BIG __attribute__((section(".bigmem"),aligned(4096)))
// ET_EXEC uses low addresses up to the supervisor tables at 16 MiB.
// Small PIEs use private tables. A large PIE and its children share segment metadata, never page tables. The loader only
// sees a temporary supervisor alias while constructing the new task.
enum { IMAGE_PAGES=8192, WIDE_PAGES=131072, IMAGE_ALIAS=0x20000000, PIE_BASE=0x40000000,
       SLAB_PAGES=768, STACK_BOTTOM=BASE+(SLAB_PAGES+1)*4096 };
enum { LINUX_OWNERS=32 };
enum { WIDE_TABLES=3 };
static u64 small_pt[LINUX_OWNERS-APP_FIRST][IMAGE_PAGES] VM_DATA;
static u64 wide_pt[WIDE_TABLES][WIDE_PAGES] VM_DATA;
static unsigned wide_slot[COUNT]; // one-based table index or zero
static u64 *image_pt[COUNT];
static unsigned wide_owner;
// Address-space owner for a task slot. Linux threads created with CLONE_VM
// share their leader's tables and state; ordinary tasks own their slot.
static unsigned mm_owner[COUNT];
#define MM(i) (mm_owner[i])
static u64 linux_fs[COUNT];
static unsigned image_count(unsigned i){return wide_slot[i]?WIDE_PAGES:IMAGE_PAGES;}
typedef struct {unsigned vol,node,offset,start,file,end,flags;} FileSegment;
typedef struct {FileSegment seg[192];unsigned count,resident;} WideImage;
static WideImage wide_meta[WIDE_TABLES];
#include "linux_bundle.h"
int linux_pinned(unsigned vol,unsigned node){
    if(vol==1 && node)for(unsigned i=APP_FIRST;i<LINUX_OWNERS;i++)
        if(tasks[i].alive && linux_state[i].bundle==node)return 1;
    for(unsigned i=APP_FIRST;i<LINUX_OWNERS;i++)if(wide_slot[i]){
        WideImage *meta=wide_meta+wide_slot[i]-1;
        for(unsigned j=0;j<meta->count;j++)if(meta->seg[j].vol==vol && meta->seg[j].node==node)return 1;
    }
    return 0;
}
static unsigned linux_build_slot;
static u64 vm_store[LINUX_OWNERS-APP_FIRST][VM_PAGES] VM_BIG;
static u64 *vm_pt[COUNT];
static void wide_drop(unsigned i){
    wide_slot[i]=0;
    if(wide_owner==i){
        wide_owner=0;
        for(unsigned j=APP_FIRST;j<LINUX_OWNERS;j++)if(wide_slot[j]){wide_owner=j;break;}
    }
}
// Dynamic 64-bit physical frame pool. Every E820-usable range above the
// kernel's reserved blocks feeds a bump cursor; returned pages are chained in
// place (their first 8 bytes hold the next physical address), so capacity is
// the firmware-reported RAM instead of a compiled-in page array or 2 GiB cap.
typedef struct { u64 lo,hi; } PoolRange;
enum { POOL_RANGES=64 };
static PoolRange pool_ranges[POOL_RANGES];
static unsigned pool_range_n,pool_range_cur;
static u64 pool_bump,pool_head,available;
static void pool_add_range(u64 lo,u64 hi,u64 frame_base,u64 iso){
    if(lo<frame_base)lo=frame_base;
    lo=(lo+4095)&~4095ull;hi&=~4095ull;
    if(hi<=lo)return;
    if(iso && lo<iso+0x4000000 && hi>iso){
        if(lo<iso && pool_range_n<POOL_RANGES){
            pool_ranges[pool_range_n].lo=lo;pool_ranges[pool_range_n].hi=iso;
            available+=(iso-lo)>>12;pool_range_n++;
        }
        lo=iso+0x4000000;
        if(hi<=lo)return;
    }
    if(pool_range_n<POOL_RANGES){
        pool_ranges[pool_range_n].lo=lo;pool_ranges[pool_range_n].hi=hi;
        available+=(hi-lo)>>12;pool_range_n++;
    }
}
static u64 frame_alloc(void){
    if(!available)return 0;
    if(pool_head){
        u64 pa=pool_head;
        void *p=kmap_phys64(pa);
        pool_head=*(volatile u64*)p;
        unmap_scratch();
        available--;return pa;
    }
    while(pool_range_cur<pool_range_n){
        PoolRange *r=&pool_ranges[pool_range_cur];
        if(!pool_bump || pool_bump<r->lo || pool_bump>=r->hi)pool_bump=r->lo;
        if(pool_bump+4096<=r->hi){
            u64 pa=pool_bump;pool_bump+=4096;available--;return pa;
        }
        pool_range_cur++;pool_bump=0;
    }
    available=0;return 0;
}
static void frame_free(u64 pa){
    if(!pa)return;
    void *p=kmap_phys64(pa);
    *(volatile u64*)p=pool_head;
    unmap_scratch();
    pool_head=pa;available++;
}
static u64 vm_nx;
static void linux_vm_init(void){
    for(unsigned i=APP_FIRST;i<LINUX_OWNERS;i++)vm_pt[i]=vm_store[i-APP_FIRST];
    unsigned count=*(volatile u32*)0x600;
    if(!count || count>64)return;
    // Lower addresses hold the kernel, DMA and the original native slabs.
    // The 36 MiB block at high_base adds five more native slots and their
    // surfaces. Every remaining firmware-usable 4 KiB page (including RAM
    // above 4 GiB) is managed by the 64-bit range/free-list allocator above.
    // Never recycle reserved firmware ranges or a RAM-backed ISO image.
    u64 iso=*(volatile u32*)0x500==0x314f5349u?*(volatile u32*)0x504:0;
    high_base=iso?0x14000000u:0x10000000u;
    u64 frame_base=(u64)high_base+0x2400000u;
    pool_range_n=pool_range_cur=0;pool_bump=pool_head=0;available=0;
    for(unsigned j=0;j<count && pool_range_n<POOL_RANGES;j++){
        volatile u64 *r=(volatile u64*)(0x610UL+24*j);
        if((u32)r[2]!=1 || !r[1])continue;
        u64 lo=r[0],hi=r[0]+r[1];
        if(hi<frame_base || lo>=hi)continue;
        pool_add_range(lo,hi,frame_base,iso);
    }
    loghex("Linux frames/owners/windowKB",(u32)(available>0xffffffffu?0xffffffffu:available),LINUX_OWNERS,VM_PAGES*4/1024);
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
#include "linux_sparse.h"
static void image_free(unsigned i,unsigned first,unsigned end){
    for(unsigned j=first;j<end;j++){
        u64 *pte=&image_pt[i][j];
        if(*pte && j>=SLAB_PAGES)frame_free(*pte&~4095ull);
        *pte=0;
    }
}
static void image_directory(unsigned i,unsigned va,unsigned pages,int install){
    for(unsigned j=0;j<pages;j+=512){
        unsigned addr=va+j*4096;
        tasks[i].pd[addr>>30][(addr>>21)&511]=install?((u64)&image_pt[i][j]|7):0;
    }
}
unsigned linux_image_begin(unsigned base,int wide){
    unsigned i=linux_build_slot;
    if(!paging || i<APP_FIRST || i==SVC_SLOT || i>=COUNT || i>=LINUX_OWNERS)return 0;
    if(wide && base!=PIE_BASE)return 0;
    unsigned count=wide?WIDE_PAGES:IMAGE_PAGES;
    for(unsigned j=0;j<count/512;j++)
        if(tasks[current].pd[0][256+j] || (base==PIE_BASE && tasks[i].pd[1][j]))return 0;
    if(wide){
        unsigned mask=0,k=1;
        for(unsigned j=APP_FIRST;j<LINUX_OWNERS;j++)mask|=1u<<wide_slot[j];
        while(k<=WIDE_TABLES && (mask&(1u<<k)))k++;
        if(k>WIDE_TABLES)return 0;
        if(!wide_owner)wide_owner=i;
        wide_slot[i]=k;wide_meta[k-1].count=wide_meta[k-1].resident=0;
    }
    image_pt[i]=wide?wide_pt[wide_slot[i]-1]:small_pt[i-APP_FIRST];
    LinuxState *l=&linux_state[i];
    l->base=base;l->map=base==PIE_BASE?PIE_BASE+count*4096:0x1000000;
    for(unsigned j=0;j<count;j++)image_pt[i][j]=0;
    for(unsigned j=0;j<count;j+=512)
        tasks[current].pd[0][256+j/512]=(u64)&image_pt[i][j]|3;
    return IMAGE_ALIAS;
}
static int image_allocate(unsigned i,unsigned first,unsigned end,unsigned alias){
    if(end>image_count(i))return 0;
    unsigned need=0;
    for(unsigned j=first;j<end;j++)if(!image_pt[i][j] && j>=SLAB_PAGES)need++;
    if(need>available)return 0;
    for(unsigned j=first;j<end;j++){
        if(image_pt[i][j])continue;
        u64 pa=j<SLAB_PAGES?slab_base(i)+4096ull*j:frame_alloc();
        image_pt[i][j]=pa|7ull|vm_nx;
        u64 ptr=alias+4096*j;image_flush(ptr);
        unsigned n=512;
        asm volatile("rep stosq":"+D"(ptr),"+c"(n):"a"(0):"memory");
    }
    return 1;
}
// Wide images retain only PT_LOAD metadata. Populate a page through either
// the temporary supervisor alias (relocations) or a faulting user's mapping.
int linux_record_segment(unsigned vol,unsigned node,unsigned offset,unsigned start,
                         unsigned file,unsigned size,unsigned flags){
    if(!wide_slot[linux_build_slot])return 0;
    WideImage *meta=&wide_meta[wide_slot[linux_build_slot]-1];
    FileSegment *regions=meta->seg;
    if(meta->count>=192 || size>WIDE_PAGES*4096 ||
       start>WIDE_PAGES*4096-size || file>size)return 0;
    for(unsigned j=0;j<meta->count;j++){
        FileSegment *r=regions+j;
        if(start<r->end && r->start<start+size)return 0;
        if((start>>12)<=((r->end-1)>>12) && (r->start>>12)<=((start+size-1)>>12)
           && ((r->flags|flags)&3)==3)return 0;
    }
    regions[meta->count++]=(FileSegment){vol,node,offset,start,file,start+size,flags};
    return 1;
}
static int wide_page(unsigned i,unsigned page,int loading,unsigned access){
    if(!wide_slot[i] || page>=WIDE_PAGES)return 0;
    WideImage *meta=&wide_meta[wide_slot[i]-1];
    FileSegment *regions=meta->seg;
    u64 *pte=image_pt[i]+page;
    if(*pte)return loading;
    unsigned lo=page*4096,hi=lo+4096,flags=0;
    for(unsigned j=0;j<meta->count;j++){
        FileSegment *r=regions+j;
        if(lo<r->end && hi>r->start)flags|=r->flags;
    }
    if(!flags || (access&~flags))return 0;
    unsigned base=loading?IMAGE_ALIAS:PIE_BASE;
    if(!image_allocate(i,page,page+1,base))return 0;
    for(unsigned j=0;j<meta->count;j++){
        FileSegment *r=regions+j;
        unsigned a=lo>r->start?lo:r->start,b=hi<r->start+r->file?hi:r->start+r->file;
        if(a<b && fs_read_at(r->vol,r->node,r->offset+(a-r->start),(void*)(u64)(base+a),b-a)<0){
            image_free(i,page,page+1);image_flush(base+lo);return 0;
        }
    }
    if(loading){
        if(flags&1)*pte|=0x200;
        if(flags&2)*pte|=0x400;
    }else{
        if(flags&1)*pte&=~vm_nx;
        if(!(flags&2))*pte&=~2ull;
        image_flush(base+lo);
        if(!meta->resident++)logline("ELF demand page ready");
        stats.proc[i].privateKB+=4;
    }
    return 1;
}
int linux_prefetch(unsigned offset,unsigned bytes){
    if(!wide_slot[linux_build_slot])return 1;
    for(unsigned p=offset/4096;p<(offset+bytes+4095)/4096;p++)
        if(!wide_page(linux_build_slot,p,1,0))return 0;
    return 1;
}
static int linux_page_fault(u64 error,u64 ip){
    u64 va;asm volatile("mov %%cr2,%0":"=r"(va));
    unsigned m=MM(current);
    if((error&7)==7 && va>=HIGH_LO && va<HIGH_HI && linux_state[m].brk && high_watch(va,ip))
        return 1;
    if((error&13)==4 && va>=HIGH_LO && va<HIGH_HI && linux_state[m].brk)
        return high_touch(va,error&2,error&16);
    if((error&13)!=4 || va<PIE_BASE || va>=VM_BASE || !linux_state[m].brk)return 0;
    return wide_page(m,(va-PIE_BASE)>>12,0,(error&2?2:0)|(error&16?1:0));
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
    for(unsigned j=0;j<image_count(i)/512;j++)tasks[current].pd[0][256+j]=0;
    for(unsigned j=0;j<image_count(i);j++){
        u64 *pte=&image_pt[i][j];
        if(!*pte)continue;
        image_flush(IMAGE_ALIAS+4096*j);
        if(*pte&0x200)*pte&=~vm_nx;
        if(!(*pte&0x400))*pte&=~2ull;
        *pte&=~0x600ull;
    }
    if(!success){image_free(i,0,image_count(i));wide_drop(i);l->base=0;}
}
static unsigned linux_brk(u64 addr){
    unsigned m=MM(current);
    LinuxState *l=&linux_state[m];
    if(addr<l->heap || addr>l->map)return l->brk;
    unsigned before=(l->brk-l->base+4095)/4096,after=(addr-l->base+4095)/4096;
    if(after>before && !image_allocate(m,before,after,l->base))return l->brk;
    if(after<before){
        image_free(m,after,before);
        for(unsigned j=after;j<before;j++)image_flush(l->base+j*4096);
    }
    stats.proc[m].privateKB+=4*(after-before);
    return l->brk=addr;
}
static void linux_release(unsigned i){
    LinuxState *l=&linux_state[i];
    if(i>=LINUX_OWNERS){l->brk=0;l->base=0;return;}
    if(!l->brk)return;
    l->bundle=l->libs=0;
    high_release(i);
    for(unsigned s=0;s<SHM_SLOTS;s++)if(l->shm[s].used||l->shm[s].maps){
        shm_free_pages(s);l->shm[s].used=0;l->shm[s].maps=0;l->shm[s].fdless=0;l->shm[s].anon=0;l->shm[s].size=0;l->shm[s].seals=0;
    }
    image_directory(i,l->base,(l->map-l->base)/4096,0);
    image_free(i,0,image_count(i));wide_drop(i);
    l->base=0;
    for(unsigned j=0;j<VM_PAGES;j++){
        u64 *pte=&vm_pt[i][j];
        if(!*pte)continue;
        frame_free(*pte&~4095ull);
        *pte=0;
        if(MM(current)==i)vm_flush(j);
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
    if((addr&4095) || !len)return -22;
    unsigned m=MM(current);
    LinuxState *l=&linux_state[m];
    if(addr>=HIGH_LO && addr<HIGH_HI){
        if(!release && prot!=0 && prot!=1 && prot!=3 && prot!=5)return -22;
        return high_change(addr,len,prot,!release);
    }
    // GNU_RELRO only needs to remove write access from the image.
    if(!release && prot==1 && addr>=l->base && addr<l->map && len<=l->map-addr){
        for(u64 p=addr;p<addr+len;p+=4096){
            unsigned j=(p-l->base)/4096;
            if(!image_pt[m][j] && !wide_page(m,j,0,0))return -12;
        }
        for(u64 p=addr;p<addr+len;p+=4096){
            image_pt[m][(p-l->base)/4096]&=~2ull;image_flush(p);
        }
        return 0;
    }
    if(addr<VM_BASE || addr>=VM_END || len>VM_END-addr)return -22;
    unsigned first=(addr-VM_BASE)/4096,end=first+(len+4095)/4096;
    u64 *tab=vm_pt[m];
    if(!release){
        if(prot!=0 && prot!=1 && prot!=3 && prot!=5)return -22;
        for(unsigned j=first;j<end;j++)if(!tab[j])return -12;
    }
    for(unsigned j=first;j<end;j++){
        if(!tab[j])continue;
        u64 pa=tab[j]&~4095ull;
        if(release){
            frame_free(pa);tab[j]=0;
            stats.proc[m].privateKB-=4;
        }else tab[j]=pa|(tab[j]&0x200)|(prot==5?0:vm_nx)|(prot==3?7:prot?5:0);
        vm_flush(j);
    }
    return 0;
}
static s64 linux_map(Frame *f){
    u64 length=f->rsi,prot=f->rdx,flags=f->r10;
    // MAP_PRIVATE with optional FIXED, ANONYMOUS and legacy DENYWRITE.
    if(!length || (prot!=0 && prot!=1 && prot!=3 && prot!=5) ||
       !(flags&3) || (flags&~0x2c833ull) || (f->r9&4095))return -22;
    // Ordinary anonymous mmap uses the 64-bit sparse branch without a 128 MiB
    // aggregate ceiling. Fixed low mappings stay in the 32-bit compatibility
    // window (JITs and legacy MAP_FIXED users); fixed high mappings go high.
    if((flags&32) && ((flags&16)?f->rdi>=HIGH_LO:1))
        return high_map(f->rdi,length,prot,flags&16);
    if(length>VM_END-VM_BASE)return -12;
    unsigned pages=(length+4095)/4096,bytes=0,node=0;
    unsigned m=MM(current);
    if(!(flags&32)){
        unsigned ffd=(unsigned)f->r8;
        if(ffd<3 || ffd>=3+LINUX_FILES)return -9;
        LinuxFile *filep=&linux_state[m].files[ffd-3];
        if(!filep->open)return -9;
        if(filep->device==3){
            unsigned slot=filep->inode,size=linux_state[m].shm[slot].size;
            if(f->r9>=size || !size)return -22;
            bytes=size-f->r9;if(bytes>pages*4096)bytes=pages*4096;
            unsigned start_page=f->r9>>12;
            if(start_page+pages>SHM_MAX_PAGES)return -12;
            loghex("SHM mmap slot/pages/off",((u64)slot<<32)|pages,start_page,size);
            loghex("SHM mmap flags/prot/maps",flags,prot,linux_state[m].shm[slot].maps);
            if(slot==2 && f->usp>=HIGH_LO && f->usp<HIGH_HI-16)loghex("SHM c2 ret/q",*(u64*)f->usp,*(u64*)(f->usp+8),size);
            u64 len=(u64)pages*4096;
            int priv=(flags&2)!=0;
            if(priv){
                s64 haddr;
                if(flags&16){
                    if(f->rdi<HIGH_LO || f->rdi>=HIGH_HI || len>HIGH_HI-f->rdi || (f->rdi&4095))return -22;
                    haddr=high_map(f->rdi,len,prot,1);
                }else haddr=high_map(0,len,prot,0);
                if(haddr<0)return haddr;
                if(prot){
                    for(unsigned j=0;j<pages;j++)
                        if(!high_map_private_page(m,(u64)haddr+4096ull*j,shm_pages[slot][start_page+j],prot)){
                            high_change((u64)haddr,len,0,0);return -12;
                        }
                }
                loghex("SHM private map slot/pages/size",slot,pages,size);
                return haddr;
            }
            u64 tprot=high_tag_prot(prot,slot,start_page);
            s64 haddr;
            if(flags&16){
                if(f->rdi<HIGH_LO || f->rdi>=HIGH_HI || len>HIGH_HI-f->rdi || (f->rdi&4095))return -22;
                haddr=high_map(f->rdi,len,tprot,1);
            }else haddr=high_map(0,len,tprot,0);
            if(haddr<0)return haddr;
            for(unsigned j=0;j<pages;j++)
                if(!high_map_shared_page(m,(u64)haddr+4096ull*j,slot,start_page+j,prot,m==MM(current))){
                    high_change((u64)haddr,len,0,0);return -12;
                }
            linux_state[m].shm[slot].maps++;
            loghex("SHM mapped slot/maps/size",slot,linux_state[m].shm[slot].maps,size);
            return haddr;
        }
        if(filep->dir || filep->device)return -19;
        node=filep->inode;
        unsigned size=linux_disk_size(node);
        if(f->r9>=size)return -22;
        bytes=size-f->r9;if(bytes>pages*4096)bytes=pages*4096;
        // Shared objects and data files are mapped in the large sparse area
        // with committed frames so the 64 MiB small-map window stays free.
        u64 len=(u64)pages*4096;
        s64 haddr;
        if(flags&16){
            if(f->rdi<HIGH_LO || f->rdi>=HIGH_HI || len>HIGH_HI-f->rdi || (f->rdi&4095))return -22;
            if(prot==0)return high_map(f->rdi,len,0,1);
            haddr=high_map(f->rdi,len,3,1);
        }else{
            if(prot==0)return high_map(0,len,0,0);
            haddr=high_map(0,len,3,0);
        }
        if(haddr<0)return haddr;
        u64 start=(u64)haddr;
        for(unsigned j=0;j<pages;j++){
            u64 va=start+4096ull*j;
            if(!high_touch(va,1,0)){high_change(start,len,0,0);return -12;}
            unsigned n=bytes>j*4096?(bytes-j*4096>4096?4096:bytes-j*4096):0;
            if(n && linux_disk_read(node,f->r9+j*4096,(u8*)va,n)<0){
                high_change(start,len,0,0);return -5;
            }
        }
        stats.proc[m].privateKB+=pages*4;
        if(prot!=3){s64 rc=high_change(start,len,prot,1);if(rc){high_change(start,len,0,0);return rc;}}
        return (s64)start;
    }
    u64 *tab=vm_pt[m];unsigned first=0;
    if(flags&16){
        u64 addr=f->rdi;
        if(addr<VM_BASE || addr>=VM_END || (addr&4095) || length>VM_END-addr)return -22;
        first=(addr-VM_BASE)/4096;
        unsigned need=0;
        for(unsigned j=first;j<first+pages;j++)if(!tab[j])need++;
        if(need>available)return -12;
        vm_change(addr,length,0,1);
    }else{
        if(pages>available)return -12;
        unsigned run=0;
        for(unsigned j=0;j<VM_PAGES;j++){
            run=tab[j]?0:run+1;
            if(run==pages){first=j+1-pages;break;}
        }
        if(run!=pages)return -12;
    }
    for(unsigned j=first;j<first+pages;j++){
        u64 pa=frame_alloc();if(!pa){for(unsigned k=first;k<j;k++)if(tab[k]){frame_free(tab[k]&~4095ull);tab[k]=0;vm_flush(k);}return -12;}
        tab[j]=pa|vm_nx|7|((flags&32)?0x200:0);vm_flush(j);
    }
    stats.proc[MM(current)].privateKB+=pages*4;
    u64 start=VM_BASE+4096*first;
    if(bytes && linux_disk_read(node,f->r9,(u8*)start,bytes)<0){
        vm_change(start,length,0,1);return -5;
    }
    void *dst=(void*)(start+bytes);u64 n=pages*4096-bytes;
    asm volatile("rep stosb":"+D"(dst),"+c"(n):"a"(0):"memory");
    if(prot!=3)vm_change(start,length,prot,0);
    return start;
}

// MADV_DONTNEED on private anonymous memory discards contents, not the
// reservation. High mappings fault back in; eager pages retain their flags.
static s64 linux_advise(u64 addr,u64 len,u64 advice){
    if((addr&4095) || (advice!=4 && advice>2))return -22;
    if(!len)return 0;
    unsigned m=MM(current);
    if(addr>=HIGH_LO && addr<HIGH_HI){
        if(len>HIGH_HI-addr)return -12;
        u64 end=addr+((len+4095)&~4095ull),pos=addr;
        for(unsigned j=0;j<high_count[m] && pos<end;j++){
            HighArea *r=high_areas[m]+j;
            if(r->lo>pos)return -12;
            if(r->hi>pos)pos=r->hi;
        }
        if(pos<end)return -12;
        if(advice==4)high_walk_range(m,addr,end,1,0);
        return 0;
    }
    if(addr<VM_BASE || addr>=VM_END || len>VM_END-addr)return -12;
    u64 *tab=vm_pt[m];
    unsigned first=(addr-VM_BASE)>>12,end=first+((len+4095)>>12);
    for(unsigned j=first;j<end;j++){
        if(!tab[j])return -12;
        if(advice==4 && !(tab[j]&0x200))return -22;
    }
    if(advice==4)for(unsigned j=first;j<end;j++){
        u64 saved=tab[j],dst=VM_BASE+4096ull*j,n=512;
        tab[j]=saved|7|vm_nx;vm_flush(j);
        asm volatile("rep stosq":"+D"(dst),"+c"(n):"a"(0):"memory");
        tab[j]=saved;vm_flush(j);
    }
    return 0;
}

static unsigned linux_private_kb(unsigned i){
    unsigned pages=1024-SLAB_PAGES-1+high_pages[i];
    for(unsigned j=0;j<image_count(i);j++)if(image_pt[i][j])pages++;
    for(unsigned j=0;j<VM_PAGES;j++)if(vm_pt[i][j])pages++;
    return pages*4+sizeof tasks[i].stack/1024;
}
