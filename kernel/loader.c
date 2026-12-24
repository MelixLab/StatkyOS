#include "drivers.h"
#include "../drivers/io.h"
// Read-only boot volume. Sector 1024 holds a fixed directory of contiguous files.

static File directory[16];
static u8 image[1024*1024];
unsigned sectors;
unsigned payload_base(void){
    unsigned b;
    asm volatile("movl 0x504,%0":"=r"(b));
    return b?b:0x4000000u;
}
// 从 ISO 引导时，引导程序把 BOOT.IMG 的 0x80000 起载入 E820 选定的高地址内存，并在 0x500 写入魔数。
// 内核页目录第 14/15 项把虚拟 0x3800000..0x4000000 映射到该物理地址起的 8MB。
static void read_disk(unsigned lba,void *dst,unsigned count){
    unsigned iso;
    asm volatile("movl 0x500,%0":"=r"(iso));
    if(iso==0x314f5349u){
        unsigned cr0;
        asm volatile("mov %%cr0,%0":"=r"(cr0));
        const u8 *base=(cr0&0x80000000u)?(const u8*)0x3780000u:(const u8*)(payload_base()-0x80000u);
        const u8 *src=base+lba*512u;
        u8 *out=dst;
        unsigned bytes=count*512u;
        for(unsigned i=0;i<bytes;i++)out[i]=src[i];
        sectors+=count;
        return;
    }
    u16 *p=dst;
    while(count){
        unsigned block=count>128?128:count;
        outb(0x1f6,0xe0|(lba>>24));
        for(int i=0;i<4;i++)inb(0x3f6);
        outb(0x1f2,block);outb(0x1f3,lba);outb(0x1f4,lba>>8);
        outb(0x1f5,lba>>16);outb(0x1f7,0x20);
        for(unsigned i=0;i<block;i++){
            unsigned n=1000000;
            while(n--){
                unsigned s=inb(0x1f7);
                if(s&128)continue;
                if(s&33)panic("IDE read failed");
                if(s&8)break;
            }
            if(n==~0u)panic("IDE timeout");
            unsigned words=256;
            asm volatile("rep insw":"+D"(p),"+c"(words):"d"(0x1f0):"memory");
            sectors++;
        }
        count-=block;lba+=block;
    }
}
void mount(void){read_disk(1024,directory,1);}
static unsigned fetch(const char *name){
    for(int i=0;i<16;i++){
        File *f=directory+i;
        int j=0;
        while(j<23 && name[j] && name[j]==f->name[j])j++;
        if(name[j] || f->name[j])continue;
        if(f->bytes<128 || f->bytes>sizeof image || f->lba<1025 ||
           f->lba>32768-(f->bytes+511)/512)panic("Bad directory");
        read_disk(f->lba,image,(f->bytes+511)/512);return f->bytes;
    }
    panic("Missing module");
}
static u32 word(unsigned i){return *(u32*)(image+i);}
static u16 half(unsigned i){return *(u16*)(image+i);}
u32 load_pe(const char *name,u32 dest,u32 base,u32 limit,u32 *pt){
    unsigned size=fetch(name),h=word(60);
    if(half(0)!=0x5a4d || h>size-136 || word(h)!=0x4550 || half(h+4)!=0x14c ||
       half(h+24)!=0x10b || word(h+52)!=base || word(h+56)!=4096 ||
       word(h+80)>limit || word(h+116)<2 || word(h+128)!=0)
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
        if(pt && !(flags&0x80000000))for(unsigned j=rva;j<end;j+=4096)pt[j>>12]&=~2u;
        for(unsigned j=0;j<mem;j++)*(u8*)(dest+rva+j)=j<len?image[raw+j]:0;
    }
    if(!ok)panic("Bad PE entry");
    logline(name);
    return base+entry;
}


// The primary slave is a separate, explicitly formatted document volume.
// Never issue writes to the boot device or an unrecognized disk.
static int wait_ata(int drq){
    for(int n=0;n<200000;n++){
        u8 s=inb(0x1f7);
        if(!s || s==255)return 0;
        if(s&128)continue;
        if(s&33)return 0;
        if(!drq || (s&8))return 1;
    }
    return 0;
}
static int document_sector(unsigned lba,void *buffer,int write){
    if(lba>128 || (write && !lba))return 0;
    outb(0x1f6,0xf0);
    for(int j=0;j<4;j++)inb(0x3f6);
    outb(0x1f2,1);outb(0x1f3,lba);outb(0x1f4,0);outb(0x1f5,0);
    outb(0x1f7,write?0x30:0x20);
    if(!wait_ata(1))return 0;
    unsigned n=256;
    if(write){
        asm volatile("rep outsw":"+S"(buffer),"+c"(n):"d"(0x1f0):"memory");
        if(!wait_ata(0))return 0;
        outb(0x1f7,0xe7);
        return wait_ata(0);
    }
    asm volatile("rep insw":"+D"(buffer),"+c"(n):"d"(0x1f0):"memory");
    sectors++;return 1;
}
static int mounted(void){
    char header[512];
    const char *id="STATKY-ATLAS-01";
    if(!document_sector(0,header,0))return 0;
    for(int i=0;i<16;i++)if(header[i]!=id[i])return 0;
    return 1;
}
int catalog(Catalog *out){
    for(unsigned i=0;i<sizeof *out;i++)((u8*)out)[i]=0;
    for(int i=0;i<16;i++){
        out->files[i]=directory[i];out->files[i].name[23]=0;
    }
    if(!mounted())return 0;
    for(unsigned i=0;i<128;i++){
        Document *d=&out->docs[i];
        if(!document_sector(i+1,d,0))return -1;
        if(d->tag!=0x534b5954)d->name[0]=d->text[0]=0;
        if(d->parent>128 || d->parent==i+1)d->parent=0;
        d->slot=i;d->name[23]=d->text[475]=0;
        for(int j=0;d->name[j];j++)if((u8)d->name[j]>126 || d->name[j]<32)d->name[j]='?';
        for(int j=0;d->text[j];j++)if((u8)d->text[j]>126)d->text[j]='?';
    }
    out->writable=1;return 0;
}
int save_document(const Document *doc){
    if(doc->slot>=128 || doc->parent>128 || doc->parent==doc->slot+1 || !mounted())return -1;
    Document temp;
    for(unsigned i=0;i<sizeof temp;i++)((u8*)&temp)[i]=((const u8*)doc)[i];
    temp.tag=0x534b5954;temp.name[23]=temp.text[475]=0;
    if(!document_sector(temp.slot+1,&temp,1))return -1;
    logline("Atlas saved");return 0;
}

