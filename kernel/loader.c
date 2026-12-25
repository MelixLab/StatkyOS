#include "drivers.h"
#include "../drivers/io.h"
// PE32 loader. Modules are read from the StatFS system volume (disk 0).
static u8 *image;
unsigned loaded_kb; // virtual image size of the last loaded module, in KiB
unsigned loaded_pe32; // 1 when the last loaded module is a 32-bit PE32 image
unsigned sectors;
unsigned payload_base(void){
    unsigned b=*(volatile u32*)0x504;
    return b?b:0x4000000u;
}
// 从 ISO 引导时，引导程序把 BOOT.IMG 的 0x80000 起载入 E820 选定的高地址内存，并在 0x500 写入魔数。
// 内核页目录第 14/15 项把虚拟 0x3800000..0x4000000 映射到该物理地址起的 8MB。
static u32 word(unsigned i){return *(u32*)(image+i);}
static u16 half(unsigned i){return *(u16*)(image+i);}
u32 load_pe(const char *path,u32 dest,u32 base,u32 limit,u64 *pt){
    void *buf;
    int len=fs_read_image(0,path,&buf);
    if(len<0)panic("Missing module");
    image=(u8*)buf;
    unsigned size=(unsigned)len,h=word(60);
    unsigned opt=h+24,magic=half(opt);
    int pe64=magic==0x20b;
    loaded_pe32=half(h+4)==0x14c;
    if(half(0)!=0x5a4d || h>size-136 || word(h)!=0x4550 ||
       !(half(h+4)==0x14c || half(h+4)==0x8664) ||
       !(magic==0x10b || pe64) ||
       word(opt+(pe64?24:28))!=base || word(opt+32)!=4096 ||
       word(opt+56)>limit || word(opt+(pe64?108:92))<2 ||
       word(opt+(pe64?108:92)+12)!=0)
        panic("Bad PE32 header");
    unsigned entry=word(h+40),s=h+24+half(h+20),n=half(h+6),end=4096,ok=0;
    if(n>32 || s>size || n*40>size-s)panic("Bad PE table");
    for(unsigned i=0;i<n;i++,s+=40){
        unsigned rva=word(s+12),raw=word(s+20),len=word(s+16),mem=word(s+8),flags=word(s+36);
        if(mem<len)mem=len;
        if(rva<end || (rva&4095) || rva>=limit || mem>limit-rva ||
           raw>size || len>size-raw || (flags&0xa0000000)==0xa0000000)
            panic("Bad PE section");
        end=rva+mem;
        if(entry>=rva && entry-rva<len && (flags&0x20000000))ok=1;
        if(pt && !(flags&0x80000000))for(unsigned j=rva;j<end;j+=4096)pt[j>>12]&=~2ULL;
        for(unsigned j=0;j<mem;j++)*(u8*)(dest+rva+j)=j<len?image[raw+j]:0;
    }
    if(!ok)panic("Bad PE entry");
    loaded_kb=(end+1023)/1024;
    logline(path);
    return base+entry;
}


