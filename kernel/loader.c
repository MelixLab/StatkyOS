#include "drivers.h"
#include "../drivers/io.h"
// PE32 loader. Modules are read from a mounted StatFS volume.
unsigned loaded_kb; // virtual image size of the last loaded module, in KiB
unsigned loaded_pe32; // 1 when the last loaded module is a 32-bit PE32 image
unsigned sectors;
// Why the last load_pe failed: 0 ok, 1 file missing/unreadable, 2 not a valid PE.
unsigned load_error;
unsigned payload_base(void){
    unsigned b=*(volatile u32*)0x504;
    return b?b:0x4000000u;
}
// 从 ISO 引导时，引导程序把 BOOT.IMG 的 0x80000 起载入 E820 选定的高地址内存，并在 0x500 写入魔数。
// 内核页目录第 14/15 项把虚拟 0x3800000..0x4000000 映射到该物理地址起的 8MB。
// PE loader. Section bytes are read straight into their destination, so a
// module of any size is only limited by the mapped image region, not by any
// kernel-side staging buffer.
// Returns 0 when the image is missing or not a valid PE32/PE32+ module for
// this image base: the caller reports it through the system error dialog
// instead of panicking. load_error tells the two cases apart.
u32 load_pe(const char *path,u32 dest,u32 base,u32 limit,u64 *pt){
    return load_volume(0,path,dest,base,limit,pt);
}
u32 load_volume(unsigned vol,const char *path,u32 dest,u32 base,u32 limit,u64 *pt){
    load_error=1;
    u32 inode;
    if(fs_lookup(vol,path,&inode)<0)return 0;
    u32 size=fs_size(vol,inode);
    static u8 hdr[64];
    // The file exists: from here on any failure means "not a valid PE image".
    load_error=2;
    if(size<64 || size>16u*1024*1024)return 0;
    if(fs_read_at(vol,inode,0,hdr,64)<0)return 0;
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
    if((pt && pe64) || optional<(pe64?128u:112u) || optional>head-opt)return 0;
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
