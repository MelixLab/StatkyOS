#include "drivers.h"
#include "../drivers/io.h"
// STX / SKD, Linux ELF and older Statky client images from StatFS.

unsigned loaded_kb; // virtual image size of the last loaded module, in KiB
unsigned loaded_pe32; // 1 when the last loaded module is a 32-bit PE32 image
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
static u32 load_elf(unsigned vol,unsigned inode,u32 size,const ElfHeader *e,u32 dst,u64 *pt){
    Segment seg[24];unsigned end=0,exec=0;
    if(e->ident[4]!=2 || e->ident[5]!=1 || e->ident[6]!=1 || e->type!=2 ||
       e->machine!=62 || e->version!=1 || e->ehsize!=64 || e->phsize!=56 ||
       !e->count || e->count>24 || e->phoff>size || e->count*56u>size-e->phoff)return 0;
    if(fs_read_at(vol,inode,e->phoff,(void*)seg,e->count*56)<0)return 0;
    linux_phdr=linux_phnum=0;
    for(unsigned i=0;i<e->count;i++){
        Segment *p=seg+i;
        if(p->type==2 || p->type==3)return 0;
        if(p->type!=1 || !p->mem)continue;
        if(p->va<0x400000+end || p->va>=0x7e0000 || p->mem>0x7e0000-p->va ||
           p->offset>size || p->file>size-p->offset || p->file>p->mem ||
           ((p->va^p->offset)&4095) || (p->flags&3)==3)return 0;
        if(p->offset<=e->phoff && e->phoff+56*e->count<=p->offset+p->file){
            linux_phdr=p->va+e->phoff-p->offset;linux_phnum=e->count;
        }
        end=(p->va+p->mem-0x400000+4095)&~4095u;
        if((p->flags&1) && e->entry>=p->va && e->entry-p->va<p->file)exec=1;
    }
    if(!exec)return 0;
    for(unsigned i=0;i<e->count;i++){
        Segment *p=seg+i;
        if(p->type!=1 || !p->mem)continue;
        unsigned off=p->va-0x400000;
        if(p->file && fs_read_at(vol,inode,p->offset,(void*)(dst+off),p->file)<0)return 0;
        if(!(p->flags&2))for(unsigned j=off&~4095u;j<off+p->mem;j+=4096)pt[j>>12]&=~2ULL;
    }
    loaded_linux=end;loaded_kb=end/1024;loaded_pe32=0;load_error=0;
    return e->entry;
}
u32 load_module(const char *path,u32 dest,u32 base,u32 limit,u64 *pt){
    return load_volume(0,path,dest,base,limit,pt);
}
u32 load_volume(unsigned vol,const char *path,u32 dest,u32 base,u32 limit,u64 *pt){
    loaded_linux=0;load_error=1;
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
    if(h[0]==0x31585453 || h[0]==0x31444b53){
        // STX1 user image or SKD1 kernel driver. All offsets are relative to base.
        u32 entry=h[3],code=h[4],rw=h[5],file=h[6],mem=h[7];
        if(h[0]!=(pt?0x31585453u:0x31444b53u) || h[1]!=1 || h[2]!=base)return 0;
        if(entry<4096 || entry>=code || code>rw || (rw&4095) || rw>file)return 0;
        if(file!=size)return 0;
        if(file>mem || mem>limit)return 0;
        if(fs_read_at(vol,inode,4096,(void*)(dest+4096),file-4096)<0)return 0;
        for(unsigned i=file;i<mem;i++)*(u8*)(dest+i)=0;
        if(pt)for(unsigned i=0;i<rw;i+=4096)pt[i>>12]&=~2ULL;
        loaded_kb=(mem+1023)/1024;loaded_pe32=0;load_error=0;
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
