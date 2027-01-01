#include "drivers.h"
#include "../drivers/io.h"
// STX / SKD, Linux ELF and older Statky client images from StatFS.

unsigned loaded_kb; // virtual image size of the last loaded module, in KiB
unsigned loaded_pe32; // 1 when the last loaded module is a 32-bit PE32 image
unsigned loaded_x64;  // 1 when the last loaded module is a 64-bit STX2 image
unsigned sectors;
// Load status: 0 ok, 1 missing, 2 invalid module, 3 unsupported ELF.
unsigned load_error;
unsigned payload_base(void){
    unsigned b=*(volatile u32*)0x504;
    return b?b:0x4000000u;
}
// Linux x86-64 static executable, low 4 MiB window at 0x400000.
// Parse every program header before writing to the new task.
unsigned loaded_linux,linux_phdr,linux_phnum;
typedef struct {
    u8 ident[16];u16 type,machine;u32 version;
    u64 entry,phoff,shoff;u32 flags;u16 ehsize,phsize,count,shsize,shnum,shstr;
} ElfHeader;
typedef struct {u32 type,flags;u64 offset,va,pa,file,mem,align;} Segment;
// ---- In-kernel ELF dynamic linker -----------------------------------------
// A dynamic executable (ET_DYN/ET_EXEC with PT_DYNAMIC) is loaded together
// with the shared libraries named by DT_NEEDED. All objects share the task's
// 4 MiB window at 0x400000, so the linker assigns each library its own base
// and resolves PLT/GOT relocations without an external ld.so.
typedef struct {
    u32 dst, bias;          // slab base and runtime-base-minus-min-vaddr
    u32 nsym, symtab, strtab; // physical addresses of .dynsym / .dynstr
    int loaded;
} DynLib;
typedef struct {
    u32 symtab, strtab, rela, relasz, jmprel, pltrelsz;
} DynInfo;
static DynLib dynlib[4];
static unsigned ndynlib;
static u32 rd32(u32 a){return *(volatile u32*)(u64)a;}
static u64 rd64(u32 a){return *(volatile u64*)(u64)a;}
static void wr64(u32 a,u64 v){*(volatile u64*)(u64)a=v;}
static int str_eq(u32 a,const char *b){
    for(;;){char c=*(volatile char*)(u64)a++;if(c!=*b)return 0;if(!c)return 1;b++;}
}
// File vaddr -> physical address in the destination window.
static u32 rv2p(DynLib *l,u64 v){return l->dst+(u32)(v+l->bias-0x400000);}
// Resolve an external symbol by name across the loaded libraries.
static u64 sym_lookup(const char *name){
    for(unsigned k=0;k<ndynlib;k++){
        DynLib *l=dynlib+k;
        if(!l->loaded)continue;
        for(unsigned i=1;i<l->nsym;i++){
            u32 sym=l->symtab+i*24;
            u32 nm=rd32(sym);
            if(!nm)continue;
            if(!str_eq(l->strtab+nm,name))continue;
            u16 shndx=(u16)(rd32(sym+4)>>16);
            if(shndx==0)continue;          // undefined symbol
            return rd64(sym+8)+l->bias;     // st_value + bias
        }
    }
    return 0;
}
// Write the vaddr of undefined-symbol resolution into each relocation slot.
static int do_relocs(DynLib *rec,u32 rela,u32 relasz){
    if(!rela||!relasz)return 1;
    for(u32 o=0;o+24<=relasz;o+=24){
        u32 rp=rela+o;
        u64 off=rd64(rp), info=rd64(rp+8), add=rd64(rp+16);
        u32 type=(u32)(info&0xffffffff), sym=(u32)(info>>32);
        u32 target=rv2p(rec,off);
        if(type==8){                        // R_X86_64_RELATIVE
            wr64(target,add+rec->bias);
        }else if(type==7 || type==6){       // JUMP_SLOT / GLOB_DAT
            u32 nm=rd32(rec->symtab+sym*24);
            u64 v=sym_lookup((const char*)(u64)(rec->strtab+nm));
            if(!v)return 0;
            wr64(target,v);
        }else return 0;                     // relocation type unsupported
    }
    return 1;
}
// Count .dynsym entries via section headers (the only reliable count).
static u32 dynsym_count(unsigned vol,unsigned inode,u32 size,const ElfHeader *e){
    if(!e->shoff||!e->shnum||e->shnum>64||e->shoff>size||(u64)e->shnum*64>size-e->shoff)return 0;
    static u8 sh[64*64];
    if(fs_read_at(vol,inode,(u32)e->shoff,(void*)sh,e->shnum*64)<0)return 0;
    for(unsigned i=0;i<e->shnum;i++){
        u8 *s=sh+i*64;
        if(*(u32*)(s+4)==11)return (u32)(*(u64*)(s+32)/24); // SHT_DYNSYM
    }
    return 0;
}
// Parse the PT_DYNAMIC table: fill pointers and collect DT_NEEDED names.
static void parse_dyn(DynLib *rec,u32 dynp,DynInfo *di,char needed[][48],unsigned *nneed){
    u32 strtab=0;
    for(u32 p=dynp;p<dynp+4096;p+=16){u64 tag=rd64(p),val=rd64(p+8);if(tag==0)break;if(tag==5)strtab=rv2p(rec,val);}
    di->symtab=di->strtab=di->rela=di->relasz=di->jmprel=di->pltrelsz=0;
    rec->strtab=strtab;
    for(u32 p=dynp;p<dynp+4096;p+=16){
        u64 tag=rd64(p),val=rd64(p+8);
        if(tag==0)break;
        if(tag==6)di->symtab=rv2p(rec,val);
        else if(tag==5)di->strtab=rv2p(rec,val);
        else if(tag==7)di->rela=rv2p(rec,val);
        else if(tag==8)di->relasz=(u32)val;
        else if(tag==23)di->jmprel=rv2p(rec,val);
        else if(tag==2)di->pltrelsz=(u32)val;
        else if(tag==1 && strtab && *nneed<4){
            char *d=needed[(*nneed)++];
            u32 sp=strtab+(u32)val;unsigned j=0;
            while(j<47){char c=*(volatile char*)(u64)(sp+j);d[j]=c;if(!c)break;j++;}
            d[j]=0;
        }
    }
    rec->symtab=di->symtab;
}
// Load one ELF's LOAD segments at runtime `base` into the shared window.
static int load_segments(unsigned vol,unsigned inode,u32 size,const ElfHeader *e,u32 dst,u64 *pt,u32 base,DynLib *rec,u32 *outend){
    Segment seg[24];
    if(e->ident[4]!=2||e->ident[5]!=1||e->ident[6]!=1||(e->type!=2&&e->type!=3)||
       e->machine!=62||e->version!=1||e->ehsize!=64||e->phsize!=56||
       !e->count||e->count>24||e->phoff>size||e->count*56u>size-e->phoff)return 0;
    if(fs_read_at(vol,inode,e->phoff,(void*)seg,e->count*56)<0)return 0;
    u64 minva=~0ull;
    for(unsigned i=0;i<e->count;i++){Segment *p=seg+i;if(p->type==1&&p->mem&&p->va<minva)minva=p->va;}
    if(minva==~0ull)return 0;
    u32 bias=(u32)(base-minva);
    unsigned end=0;
    for(unsigned i=0;i<e->count;i++){
        Segment *p=seg+i;
        if(p->type!=1||!p->mem)continue;
        u64 rv=p->va+bias;
        if(rv<0x400000||rv+p->mem>0x7e0000||p->offset>size||p->file>size-p->offset||
           p->file>p->mem||((p->va^p->offset)&4095)||(p->flags&3)==3)return 0;
        unsigned off=(u32)(rv-0x400000);
        if(off+p->mem>end)end=off+(u32)p->mem;
    }
    for(unsigned i=0;i<e->count;i++){
        Segment *p=seg+i;
        if(p->type!=1||!p->mem)continue;
        unsigned off=(u32)(p->va+bias-0x400000);
        if(p->file&&fs_read_at(vol,inode,p->offset,(void*)(dst+off),p->file)<0)return 0;
        for(u32 j=0;j<(u32)(p->mem-p->file);j++)*(u8*)(dst+off+p->file+j)=0;
        if(pt&&!(p->flags&2))for(unsigned j=off&~4095u;j<off+p->mem;j+=4096)pt[j>>12]&=~2ULL;
    }
    rec->dst=dst;rec->bias=bias;rec->loaded=1;rec->nsym=0;rec->symtab=0;rec->strtab=0;
    if(outend)*outend=(end+4095)&~4095u;
    return 1;
}
static u32 load_elf(unsigned vol,unsigned inode,u32 size,const ElfHeader *e,u32 dst,u64 *pt){
    DynLib main; u32 end=0;
    if(!load_segments(vol,inode,size,e,dst,pt,0x400000,&main,&end))return 0;
    // Entry must lie in an executable LOAD segment.
    int exec=0;
    {
        Segment seg[24];
        if(fs_read_at(vol,inode,e->phoff,(void*)seg,e->count*56)>=0){
            u32 bias=main.bias;
            for(unsigned i=0;i<e->count;i++){
                Segment *p=seg+i;
                if(p->type!=1||!p->mem)continue;
                u64 rv=p->va+bias;
                if(rv<=e->phoff && e->phoff+56u*e->count<=rv+p->file)linux_phdr=(u32)(rv+e->phoff-p->offset),linux_phnum=e->count;
                if((p->flags&1)&&e->entry+bias>=rv&&e->entry+bias-rv<p->file)exec=1;
            }
        }
    }
    if(!exec)return 0;
    // Locate PT_DYNAMIC, if any.
    u32 dynp=0;
    {
        Segment seg[24];
        if(fs_read_at(vol,inode,e->phoff,(void*)seg,e->count*56)>=0)
            for(unsigned i=0;i<e->count;i++){
                Segment *p=seg+i;
                if(p->type==2){dynp=dst+(u32)(p->va+main.bias-0x400000);break;}
            }
    }
    if(!dynp){
        loaded_linux=end;loaded_kb=end/1024;loaded_pe32=0;load_error=0;
        return (u32)(e->entry+main.bias);
    }
    // Resolve DT_NEEDED libraries, then relocate everything.
    DynInfo di; char needed[4][48]; unsigned nneed=0;
    main.nsym=0; parse_dyn(&main,dynp,&di,needed,&nneed);
    ndynlib=0;
    u32 cursor=0x400000+((end+0xffff)&~0xffffu);
    for(unsigned n=0;n<nneed;n++){
        char path[96]="/Linux/lib/"; unsigned j=11;
        for(unsigned k=0;needed[n][k]&&j<sizeof path-1;k++)path[j++]=needed[n][k];
        path[j]=0;
        u32 li; if(fs_lookup(0,path,&li)<0)return 0;
        u32 lsz=fs_size(0,li); static u8 lhdr[64];
        if(lsz<64||fs_read_at(0,li,0,lhdr,64)<0)return 0;
        ElfHeader *le=(ElfHeader*)lhdr;
        DynLib *lib=dynlib+ndynlib;
        u32 lend=0;
        if(!load_segments(0,li,lsz,le,dst,0,cursor,lib,&lend))return 0;
        lib->nsym=dynsym_count(0,li,lsz,le);
        // The library's own dynamic table.
        Segment seg[24]; u32 ldynp=0;
        if(fs_read_at(0,li,le->phoff,(void*)seg,le->count*56)>=0)
            for(unsigned i=0;i<le->count;i++){Segment *p=seg+i;if(p->type==2){ldynp=dst+(u32)(p->va+lib->bias-0x400000);break;}}
        unsigned nn2=0; DynInfo ldi; char lneed[4][48];
        if(ldynp)parse_dyn(lib,ldynp,&ldi,lneed,&nn2);
        ndynlib++;
        if(ldynp && !do_relocs(lib,ldi.rela,ldi.relasz))return 0;
        cursor=0x400000+((lend+0xffff)&~0xffffu);
    }
    main.nsym=dynsym_count(vol,inode,size,e);
    if(!do_relocs(&main,di.jmprel,di.pltrelsz))return 0;
    if(!do_relocs(&main,di.rela,di.relasz))return 0;
    loaded_linux=end;loaded_kb=end/1024;loaded_pe32=0;loaded_x64=0;load_error=0;
    return (u32)(e->entry+main.bias);
}
u32 load_module(const char *path,u32 dest,u32 base,u32 limit,u64 *pt){
    return load_volume(0,path,dest,base,limit,pt);
}
u32 load_volume(unsigned vol,const char *path,u32 dest,u32 base,u32 limit,u64 *pt){
    loaded_linux=0;loaded_x64=0;load_error=1;
    u32 inode;
    if(fs_lookup(vol,path,&inode)<0)return 0;
    u32 size=fs_size(vol,inode);
    static u8 hdr[64];
    // Existing file with an invalid or unsupported image.
    load_error=2;
    if(size<64 || size>16u*1024*1024)return 0;
    if(fs_read_at(vol,inode,0,hdr,64)<0)return 0;
    const u32 *h=(const u32*)hdr;
    if(h[0]==0x464c457f && pt && limit==0x200000){
        load_error=3;
        u32 entry=load_elf(vol,inode,size,(void*)hdr,dest,pt);
        if(entry)logline(path);
        return entry;
    }
    if(h[0]==0x31585453 || h[0]==0x32585453 || h[0]==0x31444b53){
        // STX1/STX2 user image or SKD1 kernel driver. All offsets are relative to base.
        u32 entry=h[3],code=h[4],rw=h[5],file=h[6],mem=h[7];
        u32 want=pt?(h[0]==0x32585453?0x32585453u:0x31585453u):0x31444b53u;
        if(h[0]!=want || h[1]!=1 || h[2]!=base)return 0;
        if(entry<4096 || entry>=code || code>rw || (rw&4095) || rw>file)return 0;
        if(file!=size)return 0;
        if(file>mem || mem>limit)return 0;
        if(fs_read_at(vol,inode,4096,(void*)(dest+4096),file-4096)<0)return 0;
        for(unsigned i=file;i<mem;i++)*(u8*)(dest+i)=0;
        if(pt)for(unsigned i=0;i<rw;i+=4096)pt[i>>12]&=~2ULL;
        loaded_kb=(mem+1023)/1024;loaded_pe32=0;loaded_x64=(h[0]==0x32585453);load_error=0;
        logline(path);return base+entry;
    }
    // Compatibility for previously distributed Statky client binaries only.
    if(!pt)return 0;
    u32 pe=*(u32*)(hdr+60);
    if(hdr[0]!='M' || hdr[1]!='Z' || pe>size-24 || (pe&3))return 0;
    // Header copy: DOS header + PE header + optional header + section table.
    // 2 KiB is far more than any module here needs and still O(1).
    static u8 buf[2048];
    u32 head=size<sizeof buf?size:sizeof buf;
    if(pe+26>head)return 0;
    if(fs_read_at(vol,inode,0,buf,head)<0)return 0;
    if(*(u32*)(buf+pe)!=0x4550)return 0;
    u16 mach=*(u16*)(buf+pe+4);
    unsigned opt=pe+24,magic=*(u16*)(buf+opt);
    int pe64=magic==0x20b;
    unsigned optional=*(u16*)(buf+pe+20);
    if(optional<(pe64?128u:112u) || optional>head-opt)return 0;
    if(pe64!=(mach==0x8664) || (mach!=0x14c && mach!=0x8664) || !(magic==0x10b || pe64))return 0;
    if(*(u32*)(buf+opt+(pe64?24:28))!=base || *(u32*)(buf+opt+32)!=4096 ||
       *(u32*)(buf+opt+56)>limit || *(u32*)(buf+opt+60)<2 ||
       *(u32*)(buf+opt+(pe64?108:92))<2 || *(u32*)(buf+opt+(pe64?108:92)+12)!=0)
        return 0;
    unsigned entry=*(u32*)(buf+opt+16),n=*(u16*)(buf+pe+6),s=pe+24+*(u16*)(buf+pe+20),end=4096,ok=0;
    if(n>32 || s>head || n*40>head-s)return 0;
    for(unsigned i=0;i<n;i++,s+=40){
        u8 *sh=buf+s;
        unsigned rva=*(u32*)(sh+12),raw=*(u32*)(sh+20),len=*(u32*)(sh+16),mem=*(u32*)(sh+8),flags=*(u32*)(sh+36);
        if(mem<len)mem=len;
        if(rva<end || (rva&4095) || rva>=limit || mem>limit-rva ||
           raw>size || len>size-raw || (flags&0xa0000000)==0xa0000000)
            return 0;
        end=rva+mem;
        if(entry>=rva && entry-rva<len && (flags&0x20000000))ok=1;
        if(pt && !(flags&0x80000000))for(unsigned j=rva;j<end;j+=4096)pt[j>>12]&=~2ULL;
        u8 *out=(u8*)(dest+rva);
        if(len && fs_read_at(vol,inode,raw,out,len)<0)return 0;
        for(unsigned j=len;j<mem;j++)out[j]=0;
    }
    if(!ok)return 0;
    load_error=0;
    loaded_kb=(end+1023)/1024;
    loaded_pe32=(mach==0x14c);
    logline(path);
    return base+entry;
}
