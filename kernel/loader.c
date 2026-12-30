#include "drivers.h"
#include "../drivers/io.h"
// STX / SKD, Linux ELF and older Statky client images from exFAT.
unsigned loaded_kb; // virtual image size of the last loaded module, in KiB
unsigned loaded_pe32; // 1 when the last loaded module is a 32-bit PE32 image
unsigned sectors;
// Load status: 0 ok, 1 missing, 2 invalid module, 3 unsupported ELF.
unsigned load_error;
unsigned payload_base(void){
    unsigned b=*(volatile u32*)0x504;
    return b?b:0x4000000u;
}
// Linux x86-64 ET_EXEC and position-independent ET_DYN.
// Parse every program header before writing to the new task.
unsigned loaded_linux,linux_phdr,linux_phnum;
typedef struct {
    u8 ident[16];u16 type,machine;u32 version;
    u64 entry,phoff,shoff;u32 flags;u16 ehsize,phsize,count,shsize,shnum,shstr;
} ElfHeader;
typedef struct {u32 type,flags;u64 offset,va,pa,file,mem,align;} Segment;
// Map ELF segments through a temporary supervisor mapping. Keep addresses
// from the file virtual until validated against their own PT_LOAD segment.
extern unsigned linux_image_begin(unsigned,int);
extern int linux_record_segment(unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned);
extern int linux_prefetch(unsigned,unsigned);
static int wide;
static char interpreter[104];
unsigned linux_entry_va,linux_at_base;
// PT_INTERP is resolved only on the system volume inside /Linux.
static int read_interpreter(unsigned vol,unsigned node,unsigned size,const Segment *ph){
    unsigned n=ph->file;
    if(interpreter[0] || ph->file<3 || ph->file>sizeof interpreter-6 ||
       ph->offset>size || ph->file>size-ph->offset)return 0;
    const char prefix[]="/Linux";
    for(unsigned j=0;j<6;j++)interpreter[j]=prefix[j];
    char *path=interpreter+6;
    if(fs_read_at(vol,node,ph->offset,(u8*)path,n)<0 || path[0]!='/' || path[n-1])return 0;
    for(unsigned j=1;j<n-1;j++){
        if((u8)path[j]<32 || path[j]==92 || path[j]==':' ||
           (path[j-1]=='/' && (path[j]=='.' || path[j]=='/')))return 0;
    }
    return path[n-2]!='/';
}
extern int linux_image_segment(unsigned,unsigned,unsigned);
enum { MAX_OBJECTS=64, MAX_SEGMENTS=48 };
typedef struct {
    u32 bias,nsym,dynamic,ndyn,strtab,strsz,symtab,rela,relasz,plt,pltsz;
    unsigned count;
    Segment seg[MAX_SEGMENTS];
    char name[64];
} Object;
static Object objects[MAX_OBJECTS] __attribute__((section(".linuxvm")));
static unsigned object_count,alias,image_base,image_limit;
static u32 checked(Object *obj,u64 addr,u64 size,unsigned flags){
    if(!size)return 0;
    for(unsigned i=0;i<obj->count;i++){
        Segment *s=obj->seg+i;
        if(s->type!=1 || (s->flags&flags)!=flags || addr<s->va || size>s->mem || addr-s->va>s->mem-size)continue;
        unsigned off=(u32)(addr+obj->bias-image_base);
        if(wide && !linux_prefetch(off,size))return 0;
        return alias+off;
    }
    return 0;
}
static const char *string_at(Object *obj,u64 index){
    if(index>=obj->strsz)return 0;
    const char *p=(const char*)(u64)(obj->strtab+index);
    for(unsigned j=0;j<obj->strsz-index;j++)if(!p[j])return p;
    return 0;
}
static int needed(const char *name){
    if(!name || !*name)return 0;
    unsigned len=0;
    for(;name[len];len++)if(len>=63 || name[len]=='/' || name[len]==92)return 0;
    for(unsigned i=1;i<object_count;i++){
        unsigned k=0;
        while(name[k] && objects[i].name[k]==name[k])k++;
        if(!name[k] && !objects[i].name[k])return 1;
    }
    if(object_count==MAX_OBJECTS)return 0;
    Object *o=objects+object_count++;
    for(unsigned k=0;k<=len;k++)o->name[k]=name[k];
    return 1;
}
static int parse_dynamic(Object *o,unsigned vol,unsigned node,unsigned size,const ElfHeader *e){
    u64 strings=0,symbols=0,rel=0,plt=0,hash=0;
    u64 *dyn=(u64*)(u64)o->dynamic;
    unsigned i=0;
    for(;i<o->ndyn;i++){
        u64 tag=dyn[2*i],value=dyn[2*i+1];
        if(!tag)break;
        switch(tag){
        case 4:hash=value;break;
        case 5:strings=value;break;
        case 6:symbols=value;break;
        case 7:rel=value;break;
        case 8:if(value>size)return 0;o->relasz=value;break;
        case 9:case 11:if(value!=24)return 0;break;
        case 10:if(value>size)return 0;o->strsz=value;break;
        case 20:if(value!=7)return 0;break;
        case 23:plt=value;break;
        case 2:if(value>size)return 0;o->pltsz=value;break;
        }
    }
    if(i==o->ndyn)return 0;
    if(o->relasz && (!(o->rela=checked(o,rel,o->relasz,4)) || o->relasz%24))return 0;
    if(o->pltsz && (!(o->plt=checked(o,plt,o->pltsz,4)) || o->pltsz%24))return 0;
    if(o->strsz && !(o->strtab=checked(o,strings,o->strsz,4)))return 0;
    if(symbols){
        if(hash){
            u32 p=checked(o,hash,8,4);if(!p)return 0;
            o->nsym=((u32*)(u64)p)[1];
        }else if(e->shoff && e->shsize==64 && e->shoff<=size && e->shnum<=512 && e->shnum*64u<=size-e->shoff){
            for(unsigned j=0;j<e->shnum;j++){
                u64 sh[8];
                if(fs_read_at(vol,node,e->shoff+j*64,(u8*)sh,64)<0)return 0;
                if((sh[0]>>32)==11 && sh[2]==symbols && sh[4]<=size && sh[7]==24){o->nsym=sh[4]/24;break;}
            }
        }
        if(o->nsym && !(o->symtab=checked(o,symbols,24ull*o->nsym,4)))return 0;
    }
    for(unsigned j=0;j<i;j++)if(dyn[2*j]==1 && !needed(string_at(o,dyn[2*j+1])))return 0;
    return 1;
}
typedef struct {u32 name;u8 info,other;u16 section;u64 value,size;} Symbol;
static int resolve_symbol(Object *obj,unsigned index,u64 *value){
    if(index>=obj->nsym)return 0;
    Symbol *sym=(Symbol*)(u64)obj->symtab+index;
    if(sym->section){*value=sym->value+obj->bias;return 1;}
    const char *name=string_at(obj,sym->name);if(!name)return 0;
    for(unsigned k=0;k<object_count;k++){
        Object *lib=objects+k;
        for(unsigned n=1;n<lib->nsym;n++){
            Symbol *s=(Symbol*)(u64)lib->symtab+n;
            if(!s->section || !(s->info>>4))continue;
            const char *other=string_at(lib,s->name);if(!other)return 0;
            unsigned j=0;while(name[j] && name[j]==other[j])j++;
            if(!name[j] && !other[j]){*value=s->value+lib->bias;return 1;}
        }
    }
    *value=0;return (sym->info>>4)==2; // unresolved weak symbol
}
static int relocate(Object *o,u32 addr,u32 bytes){
    for(unsigned i=0;i<bytes;i+=24){
        u64 *r=(u64*)(u64)(addr+i),v=0;
        unsigned type=(unsigned)r[1];
        if(!type)continue;
        u32 dest=checked(o,r[0],8,2);if(!dest)return 0;
        if(type==8)v=o->bias+r[2];
        else if(type==1 || type==6 || type==7){
            if(!resolve_symbol(o,r[1]>>32,&v))return 0;
            if(type==1)v+=r[2];
        }else return 0;
        *(u64*)(u64)dest=v;
    }
    return 1;
}
static int load_object(Object *o,unsigned vol,unsigned node,unsigned size,const ElfHeader *e,unsigned *end){
    if(*(const u32*)e!=0x464c457f || e->ident[4]!=2 || e->ident[5]!=1 || e->ident[6]!=1 ||
       (e->type!=3 && (o!=objects || e->type!=2)) || e->machine!=62 || e->version!=1 ||
       e->ehsize!=64 || e->phsize!=56 || !e->count || e->count>MAX_SEGMENTS ||
       e->phoff>size || e->count*56u>size-e->phoff)return 0;
    o->count=e->count;
    if(fs_read_at(vol,node,e->phoff,(u8*)o->seg,e->count*56)<0)return 0;
    unsigned base=(*end+65535)&~65535u;
    o->bias=e->type==3?base:0;
    int exec=0,loaded=0;
    for(unsigned i=0;i<o->count;i++){
        Segment *s=o->seg+i;
        if(s->type==3 && o!=objects)return 0;
        if(s->type!=1)continue;
        if(s->file>s->mem || s->offset>size || s->file>size-s->offset)return 0;
        if(!s->mem)continue;
        if(s->va>=image_limit || (s->flags&3)==3 || ((s->va^s->offset)&4095))return 0;
        u64 va=s->va+o->bias;
        if(va<base || va>=image_limit || s->mem>image_limit-va)return 0;
        if(wide){
            if(!linux_record_segment(vol,node,s->offset,va-image_base,s->file,s->mem,s->flags))return 0;
        }else{
            if(!linux_image_segment(va-image_base,s->mem,s->flags))return 0;
            if(s->file && fs_read_at(vol,node,s->offset,(u8*)(u64)(alias+va-image_base),s->file)<0)return 0;
        }
        if(va+s->mem>*end)*end=va+s->mem;
        if((s->flags&1) && e->entry>=s->va && e->entry-s->va<s->file)exec=1;
        if(o==objects){
            if(s->offset<=e->phoff && e->phoff+56u*e->count<=s->offset+s->file){
                linux_phdr=va+e->phoff-s->offset;linux_phnum=e->count;
            }
        }
        loaded=1;
    }
    if(!loaded || ((o==objects || interpreter[0]) && !exec))return 0;
    // The interpreter performs relocations itself, including its own.
    if(interpreter[0])return 1;
    for(unsigned i=0;i<o->count;i++){
        Segment *s=o->seg+i;
        if(s->type!=2)continue;
        if(s->file%16 || s->file>size || !(o->dynamic=checked(o,s->va,s->file,4)))return 0;
        o->ndyn=s->file/16;
        return parse_dynamic(o,vol,node,size,e);
    }
    return 1;
}
static u32 load_elf(unsigned vol,unsigned inode,u32 size,const ElfHeader *e){
    linux_phdr=linux_phnum=0;
    image_base=e->type==3?0x40000000:0x400000;
    wide=interpreter[0]=linux_at_base=0;
    {
        if(!e->count || e->count>MAX_SEGMENTS || e->phsize!=56 ||
           e->phoff>size || e->count*56u>size-e->phoff)return 0;
        Segment *ph=objects[0].seg;
        if(fs_read_at(vol,inode,e->phoff,(u8*)ph,e->count*56u)<0)return 0;
        for(unsigned j=0;j<e->count;j++){
            if(e->type==3 && ph[j].type==1 && (ph[j].va>=0x2000000 || ph[j].mem>0x2000000-ph[j].va))wide=1;
            if(ph[j].type==3 && !read_interpreter(vol,inode,size,ph+j))return 0;
        }
    }
    image_limit=e->type==3?(wide?0x60000000:0x42000000):0x1000000;
    alias=linux_image_begin(image_base,wide);if(!alias)return 0;
    for(unsigned i=0;i<sizeof objects;i++)((volatile u8*)objects)[i]=0;
    object_count=1;
    unsigned end=image_base;
    if(!load_object(objects,vol,inode,size,e,&end))return 0;
    if(wide)logline("ELF wide segments registered");
    linux_entry_va=e->entry+objects[0].bias;
    if(interpreter[0]){
        logline(interpreter);
        u32 node;ElfHeader h;
        if(fs_lookup(0,interpreter,&node)<0){load_error=4;return 0;}
        if(!linux_phdr || fs_read_at(0,node,0,(u8*)&h,64)<0 ||
           !load_object(objects+1,0,node,fs_size(0,node),&h,&end))return 0;
        linux_at_base=objects[1].bias;
        loaded_linux=((end+4095)&~4095u)-image_base;
        loaded_kb=loaded_linux/1024;loaded_pe32=0;load_error=0;
        return linux_at_base+h.entry;
    }
    for(unsigned i=1;i<object_count;i++){
        char path[80]="/Linux/lib/";unsigned j=0;
        do{path[11+j]=objects[i].name[j];}while(objects[i].name[j++]);
        u32 node;ElfHeader h;
        if(fs_lookup(0,path,&node)<0 || fs_read_at(0,node,0,(u8*)&h,64)<0 ||
           !load_object(objects+i,0,node,fs_size(0,node),&h,&end))return 0;
    }
    for(unsigned i=0;i<object_count;i++){
        Object *o=objects+i;
        if(!relocate(o,o->rela,o->relasz) || !relocate(o,o->plt,o->pltsz))return 0;
    }
    loaded_linux=((end+4095)&~4095u)-image_base;
    loaded_kb=loaded_linux/1024;loaded_pe32=0;load_error=0;
    return e->entry+objects[0].bias;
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
    if(size<64)return 0;
    if(fs_read_at(vol,inode,0,hdr,64)<0)return 0;
    const u32 *h=(const u32*)hdr;
    if(h[0]==0x464c457f && pt && limit==0x3e0000){
        if(size>512u*1024*1024)return 0;
        load_error=3;
        u32 entry=load_elf(vol,inode,size,(void*)hdr);
        if(entry)logline(path);
        return entry;
    }
    if(size>32u*1024*1024)return 0;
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
