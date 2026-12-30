// Sparse anonymous VMAs. Each task owns its own PML4 branch. Only populated
// subtrees consume page-table pages. Pool and scratch ranges are supervisor-only.
#define HIGH_LO (64ull<<39)
#define HIGH_HI (65ull<<39)
enum { HIGH_TABLES=240, HIGH_AREAS=1536 };
// The sparse branch fits in 48 bits. Pack bounds to leave 80 additional
// page tables in the fixed supervisor mapping without reducing VMA count.
typedef struct __attribute__((packed)) { u64 lo:48,hi:48; u32 prot; } HighArea;
_Static_assert(HIGH_HI<(1ull<<48) && sizeof(HighArea)==16,"sparse VMA bounds");
_Static_assert(SHM_MAX_PAGES<=65536 && SHM_SLOTS<256,"sparse VMA tag");
static HighArea high_areas[LINUX_OWNERS][HIGH_AREAS] VM_DATA, high_work[HIGH_AREAS] VM_DATA;
static unsigned high_count[COUNT], high_pages[COUNT];
static u64 high_tables[HIGH_TABLES][512] VM_DATA;
static u8 high_taken[HIGH_TABLES];

static u64 *high_table(u64 *slot,int create){
    if(!*slot && create){
        for(unsigned j=0;j<HIGH_TABLES;j++)if(!high_taken[j]){
            high_taken[j]=1;
            for(unsigned k=0;k<512;k++)high_tables[j][k]=0;
            *slot=(u64)high_tables[j]|7;
            break;
        }
    }
    if(create && !*slot)loghex("VM sparse tables exhausted",HIGH_TABLES,MM(current),available);
    return (u64*)(*slot&~4095ull);
}
static int high_append(unsigned *n,u64 lo,u64 hi,u64 prot){
    if(lo>=hi)return 1;
    if(*n && high_work[*n-1].hi==lo && high_work[*n-1].prot==prot){
        high_work[*n-1].hi=hi;return 1;
    }
    if(*n==HIGH_AREAS)return 0;
    high_work[(*n)++]=(HighArea){lo,hi,prot};
    return 1;
}
#define HP_PROT(p) ((unsigned)((p)&7))
#define HP_SHM(p) ((unsigned)(((p)>>8)&0xff))
#define HP_OFF(p) ((unsigned)((p)>>16))
static u64 high_tag_prot(unsigned prot,unsigned slot,unsigned page){
    return (u64)(prot&7)|((u64)(slot+1)<<8)|((u64)page<<16);
}
static u64 high_flags(unsigned prot){
    prot=HP_PROT(prot);
    return prot==5?5:vm_nx|(prot==3?7:prot?5:0);
}
static void shm_free_pages(unsigned slot){
    if(slot>=SHM_SLOTS)return;
    loghex("SHM free slot/avail",slot,available,0);
    for(unsigned p=0;p<SHM_MAX_PAGES;p++){
        u32 pa=shm_pages[slot][p];
        if(pa){free_frame[available++]=pa;shm_pages[slot][p]=0;}
    }
}
// Unmap or reprotect resident pages only. Drop empty tables on the way out.
static void high_walk(unsigned i,u64 *slot,unsigned shift,u64 base,u64 lo,u64 hi,int remove,unsigned prot){
    u64 *t=high_table(slot,0);
    if(!t)return;
    unsigned alive=0;
    for(unsigned j=0;j<512;j++){
        if(!t[j])continue;
        u64 addr=base+((u64)j<<shift);
        if(addr<hi && addr+(1ull<<shift)>lo){
            if(shift>12)high_walk(i,t+j,shift-9,addr,lo,hi,remove,prot);
            else{
                u64 old=t[j];unsigned pa=(unsigned)old&~4095u;
                if(remove){
                    if(!(old&0x800))free_frame[available++]=pa;t[j]=0;
                    high_pages[i]--;stats.proc[i].privateKB-=4;
                }else t[j]=pa|(old&0x800ull)|high_flags(prot);
                if(MM(current)==i)image_flush(addr);
            }
        }
        if(t[j])alive=1;
    }
    if(!alive){
        high_taken[((u64)t-(u64)high_tables)>>12]=0;
        *slot=0;
    }
}
static void high_release(unsigned i){
    high_walk(i,&tasks[i].pml4[64],30,HIGH_LO,HIGH_LO,HIGH_HI,1,0);
    high_count[i]=0;
}
// op = 0 unmap, 1 mprotect, 2 replace. Construct the complete new range
// list first so failures do not alter the old mappings.
static s64 high_change(u64 lo,u64 len,unsigned prot,int op){
    if((lo&4095) || lo<HIGH_LO || lo>=HIGH_HI || !len || len>HIGH_HI-lo)return -22;
    unsigned m=MM(current);
    unsigned before[SHM_SLOTS],after[SHM_SLOTS];
    for(unsigned s=0;s<SHM_SLOTS;s++)before[s]=after[s]=0;
    if(op!=1)for(unsigned k=0;k<high_count[m];k++){unsigned sl=HP_SHM(high_areas[m][k].prot);if(sl)before[sl-1]++;}
    u64 hi=lo+((len+4095)&~4095ull),covered=0;
    unsigned n=0;int inserted=0;
    u64 tagbits=0;int tagok=1;
    for(unsigned k=0;k<high_count[m];k++){
        HighArea r=high_areas[m][k];
        if(r.lo<hi && r.hi>lo){
            u64 tb=r.prot&~7ull;
            if(!tagbits)tagbits=tb;else if(tagbits!=tb)tagok=0;
        }
        if(r.lo<lo && !high_append(&n,r.lo,r.hi<lo?r.hi:lo,r.prot))return -12;
        if(r.lo<hi && r.hi>lo)covered+=(r.hi<hi?r.hi:hi)-(r.lo>lo?r.lo:lo);
        if(r.hi>hi){
            if(op && !inserted && !high_append(&n,lo,hi,(op==1 && tagok)?(prot|tagbits):prot))return -12;
            inserted=1;
            if(!high_append(&n,r.lo>hi?r.lo:hi,r.hi,r.prot))return -12;
        }
    }
    if(op==1 && covered!=hi-lo)return -12;
    if(op && !inserted && !high_append(&n,lo,hi,(op==1 && tagok)?(prot|tagbits):prot))return -12;
    if(covered)high_walk(m,&tasks[m].pml4[64],30,HIGH_LO,lo,hi,op!=1,prot);
    copy(high_areas[m],high_work,n*sizeof(HighArea));
    high_count[m]=n;
    if(op!=1){
        for(unsigned k=0;k<n;k++){unsigned sl=HP_SHM(high_work[k].prot);if(sl)after[sl-1]++;}
        for(unsigned s=0;s<SHM_SLOTS;s++)if(after[s]<before[s]){
            LinuxState *l=&linux_state[m];LinuxShm *ss=&l->shm[s];
            unsigned diff=before[s]-after[s];
            loghex("SHM highdec s/b/a",s,before[s],after[s]);
            loghex("SHM highdec maps/diff/fdl",ss->maps,diff,ss->fdless);
            if(ss->maps>diff)ss->maps-=diff;else ss->maps=0;
            if(!ss->maps && ss->used){
                int nofd=ss->fdless;
                if(!nofd && ss->unlinked){
                    nofd=1;
                    for(int j=0;j<LINUX_FILES;j++)if(l->files[j].open && l->files[j].device==3 && l->files[j].inode==s){nofd=0;break;}
                }
                if(nofd){
                    shm_free_pages(s);ss->used=0;ss->fdless=0;ss->size=0;ss->seals=0;ss->unlinked=0;ss->anon=0;ss->hash=0;
                }
            }
        }
    }
    return 0;
}
static s64 high_map(u64 hint,u64 len,unsigned prot,int fixed){
    if(len>HIGH_HI-HIGH_LO)return -12;
    len=(len+4095)&~4095ull;
    u64 addr=hint;
    unsigned m=MM(current);
    if(!fixed){
        addr=HIGH_LO;
        for(unsigned k=0;k<high_count[m];k++){
            HighArea r=high_areas[m][k];
            if(r.lo-addr>=len)break;
            addr=r.hi;
        }
        if(len>HIGH_HI-addr)return -12;
    }
    s64 rc=high_change(addr,len,prot,2);
    return rc?rc:(s64)addr;
}
static u64 *high_pte(unsigned m,u64 va,int create){
    u64 *slot=&tasks[m].pml4[64];
    for(int shift=30;shift>=12;shift-=9){
        u64 *tab=high_table(slot,create);
        if(!tab)return 0;
        slot=tab+((va>>shift)&511);
    }
    return slot;
}
static unsigned shm_watch_count,shm_watch_tid,shm_watch_tf,shm_watch_done=1;
static u64 shm_watch_fault_ip,shm_watch_fault_va;
static u64 shm_watch_vas[16];static unsigned shm_watch_n;
static void high_watch_add(u64 va){
    va&=~4095ull;
    for(unsigned k=0;k<shm_watch_n;k++)if(shm_watch_vas[k]==va)return;
    if(shm_watch_n<16)shm_watch_vas[shm_watch_n++]=va;
}
static void high_watch_rearm(unsigned m){
    for(unsigned k=0;k<shm_watch_n;k++){
        u64 *pe=high_pte(m,shm_watch_vas[k],0);
        if(pe && (*pe&1)){*pe&=~2ull;image_flush(shm_watch_vas[k]);}
    }
}
static int high_watch(u64 va,u64 ip){
    if(shm_watch_done)return 0;
    unsigned m=MM(current);u64 pg=va&~4095ull;
    u64 *pe=high_pte(m,pg,0);
    if(!pe || !(*pe&1) || !shm_pages[2][0] || ((u32)(*pe&~4095ull))!=shm_pages[2][0])return 0;
    *pe|=2ull;image_flush(pg);
    high_watch_add(pg);
    shm_watch_tid=current;shm_watch_fault_ip=ip;shm_watch_fault_va=va;shm_watch_tf=1;
    return 1;
}
static int high_map_shared_page(unsigned m,u64 va,unsigned shm,unsigned page,unsigned prot,int zero){
    if(shm>=SHM_SLOTS || page>=SHM_MAX_PAGES)return 0;
    u64 *pe=high_pte(m,va,1);if(!pe)return 0;
    if(*pe)return 1;
    u32 pa=shm_pages[shm][page];int fresh=0;
    if(!pa){
        if(!available)return 0;
        pa=free_frame[--available];shm_pages[shm][page]=pa;fresh=1;
    }
    if(fresh && zero && m==MM(current)){
        *pe=pa|0x800|7ull|vm_nx;image_flush(va);
        u64 dst=va,n=512;
        asm volatile("rep stosq":"+D"(dst),"+c"(n):"a"(0):"memory");
    }
    *pe=pa|0x800|high_flags(prot);image_flush(va);
    if(shm==2 && page==0 && !shm_watch_done && shm_watch_count<4000){
        high_watch_add(va);*pe&=~2ull;image_flush(va);
    }
    high_pages[m]++;stats.proc[m].privateKB+=4;
    return 1;
}
// MAP_PRIVATE mappings of shared memory are snapshots: give them their own
// frames instead of aliasing the memfd/POSIX-shm backing pages.  Otherwise
// independent mappings (SwiftShader's JIT code buffers, for example) overwrite
// each other's code and data.
static int high_map_private_page(unsigned m,u64 va,u32 src,unsigned prot){
    if(!available)return 0;
    u64 *pe=high_pte(m,va,1);if(!pe)return 0;
    if(*pe)return 1;
    u64 pa=free_frame[--available];
    *pe=pa|7ull|vm_nx;image_flush(va);
    if(src){
        const void *sp=kmap_phys(src);
        copy((void*)va,sp,4096);
        unmap_scratch();
    }else{
        u64 dst=va,n=512;
        asm volatile("rep stosq":"+D"(dst),"+c"(n):"a"(0):"memory");
    }
    *pe=pa|high_flags(prot);image_flush(va);
    high_pages[m]++;stats.proc[m].privateKB+=4;
    return 1;
}
static int high_touch(u64 addr,int write,int exec){
    unsigned m=MM(current);u64 raw=0,alo=0;
    for(unsigned k=0;k<high_count[m];k++){
        HighArea *r=&high_areas[m][k];
        if(addr>=r->lo && addr<r->hi){raw=r->prot;alo=r->lo;break;}
    }
    unsigned prot=HP_PROT(raw);
    if(!prot || (write&&!(prot&2)) || (exec&&!(prot&4)))return 0;
    u64 va=addr&~4095ull;
    u64 *pe=high_pte(m,va,1);if(!pe)return 0;
    if(*pe){
        if(*pe&1)return (*pe&5)==5;
        if(!(*pe&0x800))free_frame[available++]=(unsigned)(*pe)&~4095u;
        *pe=0;
    }
    unsigned sh=HP_SHM(raw);
    if(sh){
        unsigned page=HP_OFF(raw)+(unsigned)((va-alo)>>12);
        return high_map_shared_page(m,va,sh-1,page,prot,1);
    }
    if(!available)return 0;
    u64 pa=free_frame[--available];
    *pe=pa|7ull|vm_nx;image_flush(va);
    u64 dst=va,n=512;
    asm volatile("rep stosq":"+D"(dst),"+c"(n):"a"(0):"memory");
    *pe=pa|high_flags(prot);image_flush(va);
    high_pages[m]++;stats.proc[m].privateKB+=4;
    return 1;
}
