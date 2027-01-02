#include "drivers.h"
#include "../drivers/io.h"
// exFAT filesystem driver. On-disk format is standard exFAT (host-readable by
// Windows/macOS/Linux); the kernel keeps an in-memory inode cache loaded by
// scanning the volume at mount time. Upper layers see inodes as small integers
// (0 = root, slots reused after delete). Files are stored as contiguous
// (NoFatChain) cluster chains with 1 sector/cluster, so byte-offset reads and
// temp-file writes map directly to sectors: sector_of(cluster c) = heapOff+(c-2).

#define PART_TYPE 0x07
#define MAX_INODES 2304
#define MAX_NAME 255
#define NAME_PER 15
#define EOC 0xffffffffu
#define BAD 0xfffffff7u

#define TYPE_FREE 0
#define TYPE_FILE 1
#define TYPE_DIR 2

typedef struct {
    u8 present, type;          // FS_FILE / FS_DIR
    char name[MAX_NAME+1];
    u32 size;                  // file size in bytes
    u32 first;                 // sector index (partition-relative) of first cluster
    u32 blocks;                // number of clusters in the chain
    u32 startClu;              // first cluster number
    u32 entry; // entry index in the parent directory
    u32 parent;                // inode index of the parent directory
    u8 owner, mode, flags;     // account owner, ACL nibbles, IF_* flags
} InodeC;

typedef struct {
    u8 present;
    DiskInfo info;
    u32 start, sectors;        // partition start sector, length in sectors
    u32 fatOff, fatLen, heapOff, cluCount, rootClu;
    u32 spc, spcShift, bps, bpsShift, volLen;
    InodeC inode[MAX_INODES];
    u8 bmp[204800];            // allocation bitmap (up to 1638400 clusters)
    u32 bmpBytes;
    u16 upcase[2918];          // loaded upcase table for name hashing
    u32 bmpClu, upClu, upBytes;
    u8 dirty;
} VolumeState;
static int alloc_inode(VolumeState *v,u32 parent,const char *name,u8 type,u32 clu,u32 size);
static int free_inode(int vol,int idx);

extern int linux_pinned(unsigned,unsigned);
static VolumeState vols[IDE_SLOTS] __attribute__((section(".bigmem"),aligned(4096)));
static DiskList disks;
static unsigned long long capacity[IDE_SLOTS];
static u8 secbuf[512];

static void zero(void *d,unsigned n){for(unsigned i=0;i<n;i++)((u8*)d)[i]=0;}
static void copyb(void *d,const void *s,unsigned n){
    asm volatile("rep movsb":"+D"(d),"+S"(s),"+c"(n)::"memory");
}
static int streq(const char *a,const char *b){while(*a && *a==*b){a++;b++;}return *a==*b;}
static int slen(const char *s){int n=0;while(s[n])n++;return n;}

// ---- ATA PIO / ISO RAM disk ----
// El Torito ISO boot has no IDE disk: the boot loader copies the disk 0 image
// to high memory (physical base at 0x504) and the kernel maps its ISO window
// at virtual 0x10000000 (see core.c task page tables).
#define ISO_MAGIC 0x314f5349u
#define ISO_WINDOW 0x10000000u
static int iso_mode(void){return *(volatile u32*)0x500==ISO_MAGIC;}
static int ata_wait(u16 port,int drq){
    // Host-backed IDE cache flushes can take much longer than a DRQ handshake.
    for(int n=0;n<10000000;n++){
        u8 s=inb(port+7);
        if(!s || s==255)return 0;
        if(s&128)continue;
        if(s&33)return 0;
        if(drq?!!(s&8):!(s&8))return 1;
    }
    logline(drq?"ATA data timeout":"ATA completion timeout");
    return 0;
}
static u8 device(int vol){return (vol&1)?0xf0:0xe0;}
static int ata_sector(int vol,u32 lba,void *buf,int write,u32 count){
    if(iso_mode()){
        if(vol)return 0;
        u32 total=*(volatile u32*)0x508;
        if(lba>=total || count>total-lba)return 0;
        u8 *disk=(u8*)(ISO_WINDOW+lba*512u);
        if(write){
            const u8 *src=(const u8*)buf;
            for(u32 i=0;i<count*512u;i++)disk[i]=src[i];
            sectors+=count;
            return 1;
        }
        const volatile u8 *src=disk;
        u8 *dst=(u8*)buf;
        for(u32 i=0;i<count*512u;i++)dst[i]=src[i];
        sectors+=count;
        return 1;
    }
    if((unsigned)vol>=IDE_SLOTS || lba>=0x10000000u || count>0x10000000u-lba)return 0;
    u16 port=vol<2?0x1f0:0x170;
    while(count){
        unsigned n=count>255?255:count;
        outb(port+6,device(vol)|((lba>>24)&15));
        for(int j=0;j<4;j++)inb(port+0x206);
        outb(port+2,n&255);outb(port+3,lba);outb(port+4,lba>>8);outb(port+5,lba>>16);
        outb(port+7,write?0x30:0x20);
        if(!ata_wait(port,1))return 0;
        for(unsigned s=0;s<n;s++){
            unsigned w=256;
            if(s && !ata_wait(port,1))return 0;
            if(write){
                asm volatile("rep outsw":"+S"(buf),"+c"(w):"d"(port):"memory");
            }else{
                asm volatile("rep insw":"+D"(buf),"+c"(w):"d"(port):"memory");
                sectors++;
            }
        }
        if(write && !ata_wait(port,0))return 0;
        lba+=n;count-=n;
    }
    if(write){outb(port+7,0xe7);if(!ata_wait(port,0))return 0;}
    return 1;
}
static int vol_read(int vol,u32 block,void *buf){return ata_sector(vol,vols[vol].start+block,buf,0,1);}
static int vol_write(int vol,u32 block,const void *buf){return ata_sector(vol,vols[vol].start+block,(void*)buf,1,1);}
int vol_read_many(int vol,u32 block,void *buf,u32 sectors_n){
    return ata_sector(vol,vols[vol].start+block,buf,0,sectors_n);
}
int vol_write_many(int vol,u32 block,const void *buf,u32 sectors_n){
    return ata_sector(vol,vols[vol].start+block,(void*)buf,1,sectors_n);
}
int ata_identify(int vol,DiskInfo *out){
    if((unsigned)vol>=IDE_SLOTS)return 0;
    u16 port=vol<2?0x1f0:0x170;
    zero(out,sizeof *out);
    if(iso_mode()){
        if(vol)return 0;
        const char *m="Statky ISO 0.6";int i=0;
        while(m[i] && i<40){out->model[i]=m[i];i++;}
        const char *sn="STATKY-ISO-0001";
        for(i=0;sn[i] && i<20;i++)out->serial[i]=sn[i];
        out->sectors=*(volatile u32*)0x508;
        out->type=1;
        capacity[vol]=out->sectors;
        return 1;
    }
    outb(port+6,device(vol));
    for(int j=0;j<4;j++)inb(port+0x206);
    outb(port+2,0);outb(port+3,0);outb(port+4,0);outb(port+5,0);
    outb(port+7,0xec);
    u8 s=inb(port+7);
    if(!s || s==255)return 0;
    if(!ata_wait(port,1))return 0;
    static u16 w[256];u16 *p=w;unsigned n=256;
    asm volatile("rep insw":"+D"(p),"+c"(n):"d"(port):"memory");
    if(!w[0] || w[0]==0xffff)return 0;
    out->cyls=w[1];out->heads=w[3];
    out->sectors=(u32)w[60]|((u32)w[61]<<16);
    if(!out->sectors)out->sectors=w[1]*(u32)w[3]*(u32)w[6];
    int ok=0;
    for(int i=0;i<20;i++){char c=(char)(w[27+i]>>8);if(c&&c!=' ')ok=1;out->model[i*2]=c;}
    for(int i=0;i<20;i++)out->model[i*2+1]=(char)(w[27+i]&255);
    out->model[40]=0;
    for(int i=0;i<10;i++){char c=(char)(w[10+i]>>8);if(c&&c!=' ')ok=1;out->serial[i*2]=c;}
    for(int i=0;i<10;i++)out->serial[i*2+1]=(char)(w[10+i]&255);
    out->serial[20]=0;
    out->type=ok?1:0;
    for(int i=39;i>=0 && out->model[i]==' ';i--)out->model[i]=0;
    unsigned long long size=out->sectors;
    if(w[83]&1024){
        unsigned long long large=0;
        for(int i=103;i>=100;i--)large=(large<<16)|w[i];
        if(large>=size && large<(1ULL<<48))size=large;
    }
    capacity[vol]=size;
    return size!=0;
}

// ---- exFAT checksums (16-bit: dir-entry sets and name hash) ----
static unsigned chk16(const u8 *d,int len,int skip2){
    unsigned c=0;
    for(int i=0;i<len;i++){
        if(skip2 && (i==2||i==3))continue;
        c=(((c<<15)|(c>>1))+d[i])&0xffff;
    }
    return c;
}
// ---- upcase a UTF-16 code unit using the compressed on-disk table ----
static __attribute__((unused)) unsigned upcase_char(const u16 *tbl,u16 u){
    unsigned index=0;
    for(unsigned i=0;i<2918;i++){
        u16 uni=tbl[i];
        if(uni==index){index++;continue;}
        if(uni==0xffff){if(i+1>=2918)break;index+=tbl[++i];continue;}
        if(index==u)return uni;
        index++;
    }
    return u;
}
// ---- helpers: cluster -> partition sector ----
static u32 clu_sector(const VolumeState *v,u32 clu){return v->heapOff+(clu-2)*v->spc;}
// FAT lookup: read the 4-byte entry for a cluster (returns next cluster or EOC).
static u32 fat_next(const VolumeState *v,int vol,u32 clu){
    u32 byteOff=(u32)clu*4;
    u32 sec=v->fatOff+byteOff/v->bps,off=byteOff%v->bps;
    if(!vol_read(vol,sec,secbuf))return 0;
    return *(u32*)(secbuf+off);
}
// ---- bitmap ----
static int bit_get(const u8 *m,u32 b){return (m[b>>3]>>(b&7))&1;}
static void bit_set(u8 *m,u32 b,int on){if(on)m[b>>3]|=1<<(b&7);else m[b>>3]&=~(1<<(b&7));}
static int flush_bmp(int vol){
    VolumeState *v=&vols[vol];
    if(!v->present||!v->dirty)return 1;
    // metadata() checked the complete bitmap chain is contiguous at mount.
    if(!vol_write_many(vol,clu_sector(v,v->bmpClu),v->bmp,(v->bmpBytes+511)/512))return 0;
    v->dirty=0;
    return 1;
}

// This driver handles 512-byte contiguous extents. Reject unsupported
// layouts before exposing a writable volume.
static int extent(VolumeState *v,u32 first,u32 count){
    return first>=2 && count && count<=v->cluCount && first-2<=v->cluCount-count;
}
static int metadata(int vol,VolumeState *v){
    u32 sec=clu_sector(v,v->rootClu);
    if(!vol_read(vol,sec,secbuf))return 0;
    for(int i=0;i<512;i+=32){
        u8 *d=secbuf+i;
        if(*d==0x81){
            if(*(u64*)(d+24)!=v->bmpBytes)return 0;
            v->bmpClu=*(u32*)(d+20);
        }else if(*d==0x82){
            if(*(u64*)(d+24)!=sizeof v->upcase)return 0;
            v->upClu=*(u32*)(d+20);
        }
    }
    u32 nb=(v->bmpBytes+511)/512,nu=(sizeof v->upcase+511)/512;
    if(!extent(v,v->bmpClu,nb)||!extent(v,v->upClu,nu))return 0;
    for(int k=0;k<2;k++){
        u32 first=k?v->upClu:v->bmpClu,len=k?nu:nb;
        for(u32 j=0;j<len;j++){
            if(fat_next(v,vol,first+j)!=(j+1==len?EOC:first+j+1))return 0;
            if(!vol_read(vol,clu_sector(v,first+j),secbuf))return 0;
            u32 left=k?sizeof v->upcase-j*512:v->bmpBytes-j*512;
            copyb((k?(u8*)v->upcase:v->bmp)+j*512,secbuf,left>512?512:left);
        }
    }
    for(u32 i=0;i<nb;i++)if(!bit_get(v->bmp,v->bmpClu+i-2))return 0;
    for(u32 i=0;i<nu;i++)if(!bit_get(v->bmp,v->upClu+i-2))return 0;
    if(v->bmpClu<v->upClu+nu && v->upClu<v->bmpClu+nb)return 0;
    u32 count=1;
    for(;;){
        u32 next=fat_next(v,vol,v->rootClu+count-1);
        if(next==EOC)break;
        if(next!=v->rootClu+count || !extent(v,v->rootClu,++count))return 0;
    }
    InodeC *root=v->inode;
    root->present=1;root->type=TYPE_DIR;root->startClu=v->rootClu;
    root->first=sec;root->blocks=count;root->size=count*512;
    return 1;
}
// A primary file entry, stream extension and name slots can straddle sectors.
static int dir_io(int vol,InodeC *dir,u32 pos,u8 *buf,u32 slots,int write){
    if(pos>dir->blocks*16 || slots>dir->blocks*16-pos)return 0;
    while(slots){
        u32 offset=pos%16,n=16-offset,sector=dir->first+pos/16;
        if(n>slots)n=slots;
        if(!vol_read(vol,sector,secbuf))return 0;
        if(write){
            copyb(secbuf+offset*32,buf,n*32);
            if(!vol_write(vol,sector,secbuf))return 0;
        }else copyb(buf,secbuf+offset*32,n*32);
        slots-=n;pos+=n;buf+=n*32;
    }
    return 1;
}
static int scan_dir(int vol,VolumeState *v,u32 parent){
    InodeC *dir=&v->inode[parent];
    for(u32 pos=0;pos<dir->blocks*16;){
        u8 set[19*32];
        if(!dir_io(vol,dir,pos,set,1,0))return 0;
        if(!*set)break;
        if(*set!=0x85){pos++;continue;}
        unsigned slots=set[1]+1;
        if(slots<3 || slots>19 || !dir_io(vol,dir,pos+1,set+32,slots-1,0) ||
           chk16(set,slots*32,1)!=*(u16*)(set+2))return 0;
        u8 *st=set+32;unsigned len=st[3];
        u64 size=*(u64*)(st+24);u32 first=*(u32*)(st+20);
        int kind=(set[4]&16)?TYPE_DIR:TYPE_FILE;
        if(st[0]!=0xc0 || !len || slots!=2+(len+14)/15 || size>v->cluCount*512 ||
           *(u64*)(st+8)!=size || (kind==TYPE_DIR && (!size || size%512)))return 0;
        if(size && (!(st[1]&2) || !extent(v,first,(size+511)/512)))return 0;
        if(!size && first)return 0;
        char name[MAX_NAME+1];unsigned bytes=0;
        for(unsigned j=0;j<len;j++){
            u8 *part=set+64+(j/15)*32;
            u16 c=*(u16*)(part+2+2*(j%15));
            if(*part!=0xc1 || !c || c=='/' || (c>=0xd800 && c<=0xdfff))return 0;
            if(bytes+(c<128?1:c<2048?2:3)>MAX_NAME)return 0;
            if(c<128)name[bytes++]=c;
            else{
                if(c>=2048){name[bytes++]=224|(c>>12);name[bytes++]=128|((c>>6)&63);}
                else name[bytes++]=192|(c>>6);
                name[bytes++]=128|(c&63);
            }
        }
        name[bytes]=0;
        int id=alloc_inode(v,parent,name,kind,first,size);
        if(id<0)return 0;
        v->inode[id].entry=pos;pos+=slots;
    }
    return 1;
}
static int alloc_inode(VolumeState *v,u32 parent,const char *name,u8 type,u32 clu,u32 size){
    unsigned slot;
    for(slot=1;slot<MAX_INODES;slot++)if(!v->inode[slot].present)break;
    if(slot>=MAX_INODES)return -1;
    InodeC *n=&v->inode[slot];
    zero(n,sizeof *n);
    n->present=1;n->type=type;n->size=size;n->startClu=clu;
    n->first=clu?clu_sector(v,clu):0;n->blocks=size?((size+v->bps-1)/v->bps):0;
    n->parent=parent;
    n->owner=0;n->mode=(u8)FM_DEFAULT;n->flags=0;
    int l=slen(name);if(l>MAX_NAME)l=MAX_NAME;
    copyb(n->name,name,l+1);
    return (int)slot;
}

// ---- Ownership & permissions ---------------------------------------------
// exFAT itself has no per-file ACL fields, so ownership/mode/flags live in the
// kernel's in-memory inode cache for the lifetime of the mount. Items under the
// C: system tree start out SYSTEM-owned and protected; folders on the personal
// D: volume grant other-account write so each user can create their own files.
static int under_system(VolumeState *v,u32 node){
    u32 first=0,p=node;
    for(int guard=0;p && p<MAX_INODES && guard<32;guard++){
        if(p==0)break;
        first=p;p=v->inode[p].parent;
    }
    return first>0 && v->inode[first].type==TYPE_DIR && streq(v->inode[first].name,"System");
}
static void migrate_attrs(VolumeState *v,int vol){
    for(u32 i=0;i<MAX_INODES;i++){
        InodeC *n=&v->inode[i];
        if(!n->present)continue;
        if(n->mode==0){
            n->owner=0;
            n->mode=(u8)FM_DEFAULT;
            n->flags=0;
            if(vol==0 && i!=0 && under_system(v,i)){
                // Administrators may install pointer packages into /System/Cursors;
                // the shipped theme folders inside stay protected.
                int cursorsDir=n->type==TYPE_DIR && streq(n->name,"Cursors") &&
                    n->parent<MAX_INODES && streq(v->inode[n->parent].name,"System") &&
                    v->inode[n->parent].parent==0;
                n->flags=cursorsDir?0:IF_PROTECTED;
            }
            if(vol==1 && n->type==TYPE_DIR)n->mode|=(FM_WRITE<<4);
        }
    }
    InodeC *root=&v->inode[0];
    if(vol==1 && root->type==TYPE_DIR)root->mode|=(FM_WRITE<<4);
}

static int fs_mount_vol(int vol){
    VolumeState *v=&vols[vol];
    v->present=0;
    if(!ata_identify(vol,&v->info))return 0;
    if(!ata_sector(vol,0,secbuf,0,1))return 0;
    if(secbuf[510]!=0x55 || secbuf[511]!=0xaa)return 0;
    u8 table[64];copyb(table,secbuf+446,64);
    for(int p=0;p<4;p++){
        u8 *e=table+p*16;
        if(e[4]!=PART_TYPE)continue;
        v->start=*(u32*)(e+8);v->sectors=*(u32*)(e+12);
        if(!v->start || !v->sectors || v->start>=v->info.sectors || v->sectors>v->info.sectors-v->start)continue;
        if(!vol_read(vol,0,secbuf))continue;
        if(secbuf[3]!='E'||secbuf[4]!='X'||secbuf[5]!='F'||secbuf[6]!='A'||secbuf[7]!='T')continue;
        if(secbuf[108]!=9 || secbuf[109]!=0 || secbuf[110]!=1 || *(u64*)(secbuf+72)>v->sectors)continue;
        v->bpsShift=secbuf[108];v->bps=1u<<v->bpsShift;
        v->spcShift=secbuf[109];v->spc=1u<<v->spcShift;
        v->volLen=(u32)(*(u64*)(secbuf+72));
        v->fatOff=*(u32*)(secbuf+80);
        v->fatLen=*(u32*)(secbuf+84);
        v->heapOff=*(u32*)(secbuf+88);
        v->cluCount=*(u32*)(secbuf+92);
        v->rootClu=*(u32*)(secbuf+96);
        if(!v->cluCount || v->cluCount>sizeof v->bmp*8 || !extent(v,v->rootClu,1) ||
           v->fatOff<24 || v->fatOff>=v->heapOff || v->fatLen>v->heapOff-v->fatOff ||
           v->fatLen<(v->cluCount+129)/128 || v->heapOff>=v->volLen ||
           v->cluCount>v->volLen-v->heapOff)continue;
        v->bmpBytes=(v->cluCount+7)/8;
        v->bmpClu=v->upClu=0;zero(v->inode,sizeof v->inode);
        if(!metadata(vol,v))continue;
        // Scan breadth first. Never retain pointers to secbuf across disk I/O.
        int ok=1;
        for(unsigned id=0;id<MAX_INODES && v->inode[id].present;id++)
            if(v->inode[id].type==TYPE_DIR && !scan_dir(vol,v,id)){ok=0;break;}
        // All cached extents must be allocated and disjoint, including the
        // bitmap and upcase table. Never allocate over a live file on a bad disk.
        for(unsigned i=0;ok && i<MAX_INODES && v->inode[i].present;i++){
            InodeC *n=&v->inode[i];u32 a=n->startClu,b=a+n->blocks;
            if(!n->blocks)continue;
            if((a<v->bmpClu+(v->bmpBytes+511)/512 && b>v->bmpClu) ||
               (a<v->upClu+(sizeof v->upcase+511)/512 && b>v->upClu))ok=0;
            for(u32 c=a;c<b;c++)if(!bit_get(v->bmp,c-2))ok=0;
            for(unsigned j=0;j<i;j++){
                InodeC *other=&v->inode[j];
                if(a<other->startClu+other->blocks && b>other->startClu)ok=0;
            }
        }
        if(!ok)continue;
        migrate_attrs(v,vol);
        v->present=1;v->dirty=0;
        return 1;
    }
    return 0;
}
void fs_disks(DiskList *out){copyb(out,&disks,sizeof disks);}
void fs_init(void){
    for(int i=0;i<IDE_SLOTS;i++)zero(&vols[i],sizeof vols[i]);
    disks.count=0;
    for(int i=0;i<IDE_SLOTS;i++){
        int ok=fs_mount_vol(i);
        if(!capacity[i])continue;
        DiskEntry *d=&disks.entries[disks.count++];
        d->slot=i;d->mounted=ok;d->mib=capacity[i]>>11;
        copyb(d->model,vols[i].info.model,41);
        char line[]="Disk0 mounted";line[4]+=i;
        logline(ok?line:"IDE disk detected, unmounted");
    }
    unsigned matched=0;
    if(*(volatile u32*)0x5ff0!=0x44444553)return;
    for(int i=0;i<12;i++){
        const u8 *r=(const u8*)(0x6000UL+64*i);
        if(*(const u16*)r<26)continue;
        unsigned long long n=*(const unsigned long long*)(r+16);
        unsigned bytes=*(const u16*)(r+24);
        if(!n || n>=(1ULL<<48) || bytes<512 || bytes>4096)continue;
        int j=0;
        for(;j<IDE_SLOTS;j++)if(!(matched&(1u<<j)) && capacity[j]*512==n*bytes)break;
        if(j<IDE_SLOTS){matched|=1u<<j;continue;}
        DiskEntry *d=&disks.entries[disks.count++];
        d->slot=128+i;d->mib=(n*bytes)>>20;d->mounted=0;
        copyb(d->model,"BIOS 0x80",10);d->model[8]="0123456789AB"[i];
        logline("BIOS disk detected, inventory only");
    }
}

// ---- Queries ----
static unsigned count_free(const VolumeState *v){
    unsigned n=0;
    for(u32 b=0;b<v->cluCount;b++)if(!bit_get(v->bmp,b))n++;
    return n;
}
int fs_stat(int vol,Volume *out){
    if(vol<0 || vol>=IDE_SLOTS)return -1;
    zero(out,sizeof *out);
    VolumeState *v=&vols[vol];
    copyb(out->model,v->info.model,41);copyb(out->serial,v->info.serial,21);
    out->sectorSize=v->bps;out->sectors=v->info.sectors;
    if(!v->present)return 0;
    out->partStart=v->start;out->partSectors=v->sectors;
    out->fsSectors=v->cluCount*v->spc;
    out->dataSectors=out->fsSectors;
    out->freeSectors=count_free(v)*v->spc;
    out->inodes=MAX_INODES;
    for(u32 i=0;i<MAX_INODES;i++)if(v->inode[i].present)out->usedInodes++;
    out->mounted=1;
    return 0;
}
// Build absolute path of a directory inode by walking parent links.
static void dir_path(VolumeState *v,u32 node,char *out,unsigned max){
    u32 chain[64];int n=0;
    while(n<64){chain[n++]=(int)node;if(!node)break;
        if(node>=MAX_INODES || !v->inode[node].present || v->inode[node].type!=TYPE_DIR)break;
        node=v->inode[node].parent;}
    unsigned o=0;
    if(chain[n-1]!=0){if(max>1){out[0]='/';out[1]=0;}return;}
    while(--n>0){
        InodeC *d=&v->inode[chain[n-1]];
        unsigned l=0;while(d->name[l] && l<MAX_NAME)l++;
        if(o+l+2>=max)break;
        out[o++]='/';for(unsigned i=0;i<l;i++)out[o++]=d->name[i];
    }
    if(!o && max>1){out[o++]='/';}
    out[o]=0;
}
int fs_image_path(unsigned vol,u32 node,char *path,char *name){
    if(vol>=IDE_SLOTS || !vols[vol].present || !node || node>=MAX_INODES)return -1;
    VolumeState *v=&vols[vol];
    InodeC *file=&v->inode[node];
    if(!file->present || file->type!=FS_FILE || !file->name[0])return -1;
    int len=slen(file->name);
    dir_path(v,file->parent,path,128);
    int n=slen(path);
    if(n>=127)return -1;
    if(n>1)path[n++]='/';
    if(len>=28 || n+len>=128)return -1;
    copyb(name,file->name,len+1);
    copyb(path+n,name,len+1);
    u32 check;
    return fs_lookup(vol,path,&check)==0 && check==node?0:-1;
}
int fs_table(int vol,u32 parent,FsReq *t){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present)return -1;
    VolumeState *v=&vols[vol];
    if(parent>=MAX_INODES || !v->inode[parent].present || v->inode[parent].type!=TYPE_DIR)return -1;
    dir_path(v,parent,t->path,sizeof t->path);
    t->count=0;
    for(u32 i=0;i<MAX_INODES && t->count<256;i++){
        InodeC *n=&v->inode[i];
        if(!n->present || n->parent!=parent || i==parent)continue;
        FsEntry *e=&t->entries[t->count++];
        zero(e,sizeof *e);
        int l=slen(n->name);if(l>27)l=27;
        copyb(e->name,n->name,l);e->name[l]=0;e->size=n->size;e->first=n->first;
        e->parent=n->parent;e->inode=i;e->type=n->type;e->used=1;
    }
    return 0;
}
int fs_lookup(int vol,const char *path,u32 *inode){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present)return -1;
    VolumeState *v=&vols[vol];
    u32 cur=0;
    const char *p=path;
    while(*p=='/')p++;
    if(!*p){*inode=0;return 0;}
    while(*p){
        char comp[MAX_NAME+1];int n=0;
        while(*p && *p!='/' && n<MAX_NAME)comp[n++]=*p++;
        comp[n]=0;
        while(*p=='/')p++;
        int found=-1;
        for(u32 i=1;i<MAX_INODES;i++){
            if(v->inode[i].present && v->inode[i].parent==cur && streq(v->inode[i].name,comp)){found=i;break;}
        }
        if(found<0)return -1;
        cur=found;
    }
    *inode=cur;return 0;
}
int fs_read(int vol,u32 inode,void *dst,u32 max){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=MAX_INODES)return -1;
    VolumeState *v=&vols[vol];
    InodeC *n=&v->inode[inode];
    if(!n->present || n->type!=TYPE_FILE)return -1;
    u32 size=n->size>max?max:n->size;
    if(fs_read_at(vol,inode,0,dst,size)<0)return -1;
    return (int)size;
}
int fs_deb_key(unsigned node,u32 *fingerprint,u32 *size,u32 *first){
    if(!vols[1].present || node>=MAX_INODES)return -1;
    InodeC *n=&vols[1].inode[node];
    if(!n->present || n->type!=TYPE_FILE || n->size<8)return -1;
    u8 head[512];unsigned len=n->size>512?512:n->size;
    if(fs_read_at(1,node,0,head,len))return -1;
    for(int k=0;k<8;k++)if(head[k]!="!<arch>\n"[k])return -1;
    unsigned h=2166136261u;
    for(unsigned j=0;j<len;j++)h=(h^head[j])*16777619u;
    *fingerprint=h;*size=n->size;*first=n->first;return 0;
}
u32 fs_size(int vol,u32 inode){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=MAX_INODES)return 0;
    return vols[vol].inode[inode].present?vols[vol].inode[inode].size:0;
}
int fs_read_at(int vol,u32 inode,u32 off,u8 *dst,u32 n){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=MAX_INODES)return -1;
    VolumeState *v=&vols[vol];
    InodeC *in=&v->inode[inode];
    if(!in->present || in->type!=TYPE_FILE)return -1;
    if(off>in->size || n>in->size-off)return -1;
    while(n){
        if(!(off&511) && n>=1024){
            unsigned run=n/512;if(run>64)run=64;
            if(vol_read_many(vol,in->first+off/512,dst,run)){
                dst+=run*512;off+=run*512;n-=run*512;
                continue;
            }
        }
        u32 b=off/512,o=off%512,chunk=512-o;
        if(chunk>n)chunk=n;
        u8 sec[512];
        if(!vol_read(vol,in->first+b,sec))return -1;
        copyb(dst,sec+o,chunk);
        dst+=chunk;off+=chunk;n-=chunk;
    }
    return 0;
}

// ---- write-side: keep in-memory inode + on-disk exFAT entries in sync ----
int fs_parent(int vol,u32 inode,u32 *parent){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=MAX_INODES)return -1;
    InodeC *n=&vols[vol].inode[inode];
    if(!n->present)return -1;
    *parent=n->parent;
    return 0;
}
int fs_in_subtree(int vol,u32 inode,u32 dir){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=MAX_INODES || dir>=MAX_INODES)return 0;
    for(int depth=0;depth<8;depth++){
        if(inode==dir)return 1;
        if(!inode)return 0;
        u32 parent;
        if(fs_parent(vol,inode,&parent)<0)return 0;
        inode=parent;
    }
    return 0;
}
int fs_lookup_child(int vol,u32 parent,const char *name,u32 *out){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || parent>=MAX_INODES)return -1;
    VolumeState *v=&vols[vol];
    if(!v->inode[parent].present || v->inode[parent].type!=TYPE_DIR)return -1;
    for(u32 i=1;i<MAX_INODES;i++)
        if(v->inode[i].present && v->inode[i].parent==parent && streq(v->inode[i].name,name)){
            *out=i;return 0;
        }
    return -1;
}
// Reserve an entire contiguous extent before changing any allocation bits.
static void mark_extent(VolumeState *v,u32 first,u32 blocks,int used){
    for(u32 i=0;i<blocks;i++)bit_set(v->bmp,first-2+i,used);
    if(blocks)v->dirty=1;
}
static u32 reserve(VolumeState *v,u32 blocks){
    if(!blocks)return 0;
    for(u32 i=0,run=0;i<v->cluCount;i++){
        run=bit_get(v->bmp,i)?0:run+1;
        if(run==blocks){
            u32 first=i+3-run;
            mark_extent(v,first,blocks,1);return first;
        }
    }
    return 0;
}
// Encode UTF-8 names into the BMP subset supported by the desktop.
static unsigned encode_name(const char *name,u16 *out){
    const u8 *p=(const u8*)name;unsigned len=0;
    if(!*p || streq(name,".") || streq(name,".."))return 0;
    while(*p){
        unsigned c=*p++;
        if(c>=128){
            if(c<194 || c>=240 || (*p&192)!=128)return 0;
            if(c<224)c=((c&31)<<6)|(*p++&63);
            else{
                c=((c&15)<<6)|(*p++&63);
                if((*p&192)!=128)return 0;
                c=(c<<6)|(*p++&63);
                if(c<2048 || (c>=0xd800 && c<=0xdfff))return 0;
            }
        }
        if(c<32 || c==34 || c==42 || c==47 || c==58 || c==60 || c==62 ||
           c==63 || c==92 || c==124 || len>=MAX_NAME)return 0;
        out[len++]=c;
    }
    return len;
}
static int save_entry(int vol,InodeC *n,int fresh){
    VolumeState *v=&vols[vol];InodeC *dir=&v->inode[n->parent];
    u16 text[MAX_NAME];unsigned len=encode_name(n->name,text);
    if(!len)return 0;
    unsigned slots=2+(len+14)/15;
    u8 set[19*32];zero(set,sizeof set);
    if(fresh){
        unsigned run=0,pos=0;
        for(;pos<dir->blocks*16;pos++){
            u8 e[32];if(!dir_io(vol,dir,pos,e,1,0))return 0;
            run=(e[0]&128)?0:run+1;
            if(run==slots)break;
        }
        if(run!=slots)return 0;
        n->entry=pos+1-run;
    }
    set[0]=0x85;set[1]=slots-1;set[4]=n->type==TYPE_DIR?16:32;
    u8 *st=set+32;st[0]=0xc0;st[1]=n->size?3:1;st[3]=len;
    *(u64*)(st+8)=*(u64*)(st+24)=n->size;
    *(u32*)(st+20)=n->startClu;
    for(unsigned j=0;j<len;j++){
        u8 *part=set+64+32*(j/15);part[0]=0xc1;
        *(u16*)(part+2+2*(j%15))=text[j];
        text[j]=upcase_char(v->upcase,text[j]);
    }
    *(u16*)(st+4)=chk16((u8*)text,len*2,0);
    *(u16*)(set+2)=chk16(set,slots*32,1);
    return dir_io(vol,dir,n->entry,set,slots,1);
}
static int erase_entry(int vol,InodeC *n){
    InodeC *dir=&vols[vol].inode[n->parent];u8 set[19*32];
    if(!dir_io(vol,dir,n->entry,set,1,0) || *set!=0x85 || set[1]<2 || set[1]>18)return 0;
    unsigned slots=set[1]+1;
    if(!dir_io(vol,dir,n->entry,set,slots,0))return 0;
    for(unsigned j=0;j<slots;j++)set[j*32]&=127;
    return dir_io(vol,dir,n->entry,set,slots,1);
}
int fs_create(int vol,u32 parent,const char *name,u8 type,unsigned uid){
    if((unsigned)vol>=IDE_SLOTS || parent>=MAX_INODES || !vols[vol].present ||
       (type!=TYPE_FILE && type!=TYPE_DIR) || !*name || slen(name)>MAX_NAME)return -1;
    VolumeState *v=&vols[vol];u32 existing;
    if(v->inode[parent].type!=TYPE_DIR || !fs_lookup_child(vol,parent,name,&existing))return -1;
    u32 blocks=type==TYPE_DIR?4:0,first=reserve(v,blocks);
    if(blocks && !first)return -1;
    int id=alloc_inode(v,parent,name,type,first,blocks*512);
    if(id<0)goto fail;
    if(id){v->inode[id].owner=(u8)uid;v->inode[id].mode=(u8)FM_DEFAULT;
           v->inode[id].flags=(uid==0)?(u8)IF_PROTECTED:0;}
    zero(secbuf,512);
    if(blocks){
        static u8 empty[4*512];
        if(!vol_write_many(vol,v->inode[id].first,empty,blocks)){logline("exFAT directory write failed");goto fail;}
    }
    if(!flush_bmp(vol)){logline("exFAT bitmap write failed");goto fail;}
    if(save_entry(vol,&v->inode[id],1))return id;
    logline("exFAT entry write failed");
fail:
    if(id>0)zero(&v->inode[id],sizeof(InodeC));
    mark_extent(v,first,blocks,0);flush_bmp(vol);return -1;
}
int fs_write(int vol,u32 inode,const void *src,u32 size){
    if(linux_pinned(vol,inode))return -1;
    if((unsigned)vol>=IDE_SLOTS || inode>=MAX_INODES || !vols[vol].present)return -1;
    VolumeState *v=&vols[vol];InodeC *n=&v->inode[inode],next;
    if(!n->present || n->type!=TYPE_FILE || size>v->cluCount*512)return -1;
    copyb(&next,n,sizeof next);
    next.size=size;next.blocks=(size+511)/512;next.startClu=reserve(v,next.blocks);
    if(next.blocks && !next.startClu)return -1;
    next.first=size?clu_sector(v,next.startClu):0;
    // Keep the old extent until both new data and the directory entry are saved.
    u32 full=src?size/512:0;
    if(full && !vol_write_many(vol,next.first,src,full))goto fail;
    for(u32 i=full;i<next.blocks;i++){
        u32 left=size-i*512;zero(secbuf,512);
        if(src)copyb(secbuf,(const u8*)src+i*512,left<512?left:512);
        if(!vol_write(vol,next.first+i,secbuf))goto fail;
    }
    if(!flush_bmp(vol) || !save_entry(vol,&next,0))goto fail;
    mark_extent(v,n->startClu,n->blocks,0);copyb(n,&next,sizeof next);
    return flush_bmp(vol)?(int)size:-1;
fail:
    mark_extent(v,next.startClu,next.blocks,0);flush_bmp(vol);return -1;
}
// Write a byte range at an explicit offset, extending the exFAT contiguous
// extent when needed. Used by FSWRITE streaming uploads (4 KiB chunks).
int fs_write_at(int vol,u32 inode,u32 off,const void *src,u32 size){
    if((unsigned)vol>=IDE_SLOTS || inode>=MAX_INODES || !vols[vol].present)return -1;
    if(off>0x7fffffffu || size>0x7fffffffu-off)return -1;
    VolumeState *v=&vols[vol];InodeC *n=&v->inode[inode];
    if(!n->present || n->type!=TYPE_FILE)return -1;
    if(!size)return 0;
    u32 oldSize=n->size,oldBlocks=n->blocks,oldFirst=n->first,oldStart=n->startClu;
    u32 end=off+size,newSize=end>oldSize?end:oldSize;
    u32 need=(newSize+511)/512;
    if(need>v->cluCount)return -1;
    InodeC next=*n;
    int moved=0,extra=0;
    if(need>oldBlocks){
        int extended=0;
        if(oldBlocks && oldStart>=2 && oldStart+need-1<=v->cluCount+1){
            int free=1;
            for(u32 i=oldBlocks;i<need;i++)
                if(bit_get(v->bmp,oldStart-2+i)){free=0;break;}
            if(free){
                mark_extent(v,oldStart+oldBlocks,need-oldBlocks,1);
                next.blocks=need;extra=need-oldBlocks;extended=1;
            }
        }
        if(!extended){
            u32 newClu=reserve(v,need);
            if(!newClu)return -1;
            for(u32 b=0;b<oldBlocks;b++){
                u8 tmp[512];
                if(!vol_read(vol,oldFirst+b,tmp) ||
                   !vol_write(vol,clu_sector(v,newClu)+b,tmp)){
                    mark_extent(v,newClu,need,0);flush_bmp(vol);return -1;
                }
            }
            next.startClu=newClu;next.first=clu_sector(v,newClu);next.blocks=need;moved=1;
        }
    }else if(need<oldBlocks){
        next.blocks=need;
    }
    u32 done=0;
    while(done<size){
        u32 pos=off+done,blk=pos/512,bo=pos%512;
        u32 chunk=512-bo;if(chunk>size-done)chunk=size-done;
        u32 sector=next.first+blk;
        if(bo || chunk<512){
            u8 tmp[512];zero(tmp,512);
            if(blk<oldBlocks && !vol_read(vol,sector,tmp))goto fail;
            copyb(tmp+bo,(const u8*)src+done,chunk);
            if(!vol_write(vol,sector,tmp))goto fail;
        }else{
            if(!vol_write(vol,sector,(const u8*)src+done))goto fail;
        }
        done+=chunk;
    }
    next.size=newSize;
    if(!save_entry(vol,&next,0))goto fail;
    if(moved)mark_extent(v,oldStart,oldBlocks,0);
    else if(need<oldBlocks)mark_extent(v,oldStart+need,oldBlocks-need,0);
    *n=next;
    return flush_bmp(vol)?(int)size:-1;
fail:
    if(moved)mark_extent(v,next.startClu,next.blocks,0);
    else if(extra)mark_extent(v,oldStart+oldBlocks,extra,0);
    flush_bmp(vol);
    return -1;
}
int fs_delete(int vol,u32 inode){
    if(linux_pinned(vol,inode))return -1;
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode==0 || inode>=MAX_INODES)return -1;
    VolumeState *v=&vols[vol];
    InodeC *n=&v->inode[inode];
    if(!n->present)return -1;
    if(n->type==TYPE_DIR){
        for(u32 i=1;i<MAX_INODES;i++)
            if(v->inode[i].present && v->inode[i].parent==inode)return -2;
    }
    return free_inode(vol,(int)inode);
}
int fs_rename(int vol,u32 inode,const char *name){
    u32 parent;
    if(fs_parent(vol,inode,&parent)<0)return -1;
    return fs_move(vol,inode,parent,name);
}
int fs_move(int vol,u32 inode,u32 parent,const char *name){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode==0 || inode>=MAX_INODES)return -1;
    VolumeState *v=&vols[vol];
    InodeC *n=&v->inode[inode];
    if(!n->present || parent>=MAX_INODES || !v->inode[parent].present || v->inode[parent].type!=TYPE_DIR)return -1;
    if(!name[0] || slen(name)>MAX_NAME)return -1;
    for(u32 p=parent;p!=0;p=v->inode[p].parent){
        if(p==inode)return -1;
        if(p>=MAX_INODES)return -1;
    }
    for(u32 i=1;i<MAX_INODES;i++)
        if(i!=inode && v->inode[i].present && v->inode[i].parent==parent && streq(v->inode[i].name,name))return -2;
    InodeC next;copyb(&next,n,sizeof next);next.parent=parent;
    copyb(next.name,name,slen(name)+1);
    if(!save_entry(vol,&next,1))return -1;
    if(!erase_entry(vol,n)){erase_entry(vol,&next);return -1;}
    copyb(n,&next,sizeof next);
    return 0;
}
// Effective access check for a file/directory. SYSTEM (特殊权限) bypasses
// everything; protected files reject even administrators until they take
// ownership; otherwise the owner ACL wins, administrators manage any
// unprotected entry, and other users only get what the "other" nibble grants
// (folders on D: grant write so users can create their own entries).
int fs_perm(int vol,u32 inode,unsigned uid,unsigned role,unsigned op){
    if(vol<0||vol>=IDE_SLOTS||!vols[vol].present||inode>=MAX_INODES)return 0;
    InodeC *n=&vols[vol].inode[inode];
    if(!n->present)return 0;
    if(role==ROLE_SYSTEM)return 1;
    unsigned mode=n->mode,flags=n->flags;
    int owner=(uid!=0 && uid==n->owner);
    if(op==FM_READ){
        if(owner && (mode&FM_READ))return 1;
        if(mode&(FM_READ<<4))return 1;
        if(role==ROLE_ADMIN && !(flags&IF_PROTECTED))return 1;
        return 0;
    }
    if(flags&IF_PROTECTED)return 0;
    if(op==FM_EXEC){
        if(owner)return (mode&FM_EXEC)!=0;
        if(mode&(FM_EXEC<<4))return 1;
        return role==ROLE_ADMIN;
    }
    if(op==FM_WRITE){
        if(owner)return (mode&FM_WRITE)!=0;
        if(role==ROLE_ADMIN)return 1;
        if(role<ROLE_USER)return 0;
        return (mode&(FM_WRITE<<4))!=0;
    }
    if(op==FM_DELETE){
        if(owner)return (mode&FM_DELETE)!=0;
        if(role==ROLE_ADMIN)return 1;
        if(role<ROLE_USER)return 0;
        return n->type==TYPE_FILE && (mode&(FM_DELETE<<4))!=0;
    }
    return 0;
}
int fs_attr(int vol,u32 inode,FsReq *r){
    if(vol<0||vol>=IDE_SLOTS||!vols[vol].present||inode>=MAX_INODES)return -1;
    VolumeState *v=&vols[vol];
    InodeC *n=&v->inode[inode];
    if(!n->present)return -1;
    copyb(r->name,n->name,28);r->name[27]=0;
    r->size=n->size;r->first=n->first;r->blocks=n->blocks;
    r->parent=n->parent;r->type=n->type;
    r->ownerUid=n->owner;r->mode=n->mode;r->flags=n->flags;
    char base[64];base[0]=0;
    if(inode==0){base[0]='/';base[1]=0;}
    else dir_path(v,n->parent,base,sizeof base);
    int bl=slen(base),nl=slen(n->name),o=0;
    for(int i=0;i<bl && o<63;i++)r->path[o++]=base[i];
    if(o==0){r->path[o++]='/';}
    if(inode!=0){
        if(o==0 || r->path[o-1]!='/'){if(o<63)r->path[o++]='/';}
        for(int i=0;i<nl && o<63;i++)r->path[o++]=n->name[i];
    }
    r->path[o]=0;
    return 0;
}
// ACLs live only in the kernel's mounted inode cache (exFAT has no ACL field).
int fs_chmod(int vol,u32 inode,unsigned mode){
    if(vol<0||vol>=IDE_SLOTS||!vols[vol].present||inode>=MAX_INODES)return -1;
    InodeC *n=&vols[vol].inode[inode];
    if(!n->present)return -1;
    // ACL nibbles (owner 0..2, other 4..6); execute bits are kept as-is.
    n->mode=(u8)((n->mode&0x88u)|(mode&0x77u));
    return 0;
}
int fs_takeover(int vol,u32 inode,unsigned uid){
    if(vol<0||vol>=IDE_SLOTS||!vols[vol].present||inode==0||inode>=MAX_INODES)return -1;
    InodeC *n=&vols[vol].inode[inode];
    if(!n->present)return -1;
    n->owner=(u8)uid;
    n->flags=(uid==0)?(u8)IF_PROTECTED:0;
    n->mode=(u8)((n->mode&0xF0u)|0x0Fu); // new owner gets full control
    return 0;
}
static u32 dir_bytes(VolumeState *v,u32 node,int depth){
    if(depth>8)return 0;
    u32 sum=0;
    for(u32 i=1;i<MAX_INODES;i++){
        InodeC *n=&v->inode[i];
        if(!n->present || n->parent!=node)continue;
        if(n->type==TYPE_DIR)sum+=dir_bytes(v,i,depth+1);
        else sum+=n->size;
    }
    return sum;
}
u32 fs_dir_bytes(int vol,const char *path){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present)return 0;
    u32 inode;
    if(fs_lookup(vol,path,&inode)<0)return 0;
    return dir_bytes(&vols[vol],inode,0);
}
static int delete_tree(VolumeState *v,int vol,u32 node){
    for(u32 i=1;i<MAX_INODES;i++){
        if(!v->inode[i].present || v->inode[i].parent!=node)continue;
        if(v->inode[i].type==TYPE_DIR){
            if(delete_tree(v,vol,i)<0)return -1;
        }else if(free_inode(vol,i)<0)return -1;
    }
    return free_inode(vol,node);
}
int fs_delete_tree(int vol,const char *path){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present)return -1;
    u32 inode;
    if(fs_lookup(vol,path,&inode)<0 || !inode)return -1;
    if(vols[vol].inode[inode].type!=TYPE_DIR)return -1;
    if(delete_tree(&vols[vol],vol,inode)<0)return -1;
    return flush_bmp(vol)?0:-1;
}

// ---- temp files (per-app scratch, fixed-size contiguous) ----
static unsigned scratch[TASK_SLOTS];
static unsigned char scratchVol[TASK_SLOTS];
static int free_inode(int vol,int idx){
    if(vol>=0 && vol<IDE_SLOTS)for(int i=APP_FIRST;i<TASK_SLOTS;i++)
        if(scratchVol[i]==(unsigned)vol && scratch[i]==(unsigned)idx)scratch[i]=0;
    VolumeState *v=&vols[vol];
    InodeC *n=&v->inode[idx];
    if(!erase_entry(vol,n))return -1;
    mark_extent(v,n->startClu,n->blocks,0);
    zero(n,sizeof *n);
    v->dirty=1;
    return flush_bmp(vol)?0:-1;
}
void drop_temp(unsigned i){
    if(scratch[i])fs_delete(scratchVol[i],scratch[i]);
    scratch[i]=0;
}
// Downloads use the same per-process cleanup as temporary files. Never
// fall back to the system disk, and detach only after a successful rename.
int store_stage(unsigned i,u32 parent,u32 size,unsigned uid){
    if(!size || size>512u*1024*1024)return -1;
    drop_temp(i);
    char name[]="download-00.part";
    name[9]+=(char)(i/10);name[10]+=(char)(i%10);
    int node=fs_create(1,parent,name,TYPE_FILE,uid);
    if(node<=0)return -1;
    scratch[i]=node;scratchVol[i]=1;
    if(fs_write(1,node,0,size)<0){drop_temp(i);return -1;}
    return node;
}
int store_publish(unsigned i,u32 node,u32 parent,const char *name){
    u32 actual;
    if(!node || scratch[i]!=node || scratchVol[i]!=1 || fs_parent(1,node,&actual)<0 ||
       actual!=parent || fs_rename(1,node,name)<0)return -1;
    scratch[i]=0;
    return 0;
}
static int temp_read_at(int vol,u32 inode,u32 off,void *dst,u32 max){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=MAX_INODES)return -1;
    VolumeState *v=&vols[vol];
    InodeC *n=&v->inode[inode];
    if(!n->present || n->type!=TYPE_FILE)return -1;
    if(off>=n->size)return 0;
    u32 len=n->size-off;if(len>max)len=max;
    u32 left=len;u8 *out=dst;
    while(left){
        u32 blk=off/512,o=off%512,chunk=512-o;if(chunk>left)chunk=left;
        if(o==0 && chunk==512){
            u32 run=left/512;if(run>255)run=255;
            if(!vol_read_many(vol,n->first+blk,out,run))return -1;
            out+=run*512;off+=run*512;left-=run*512;
            continue;
        }
        u8 sec[512];
        if(!vol_read(vol,n->first+blk,sec))return -1;
        copyb(out,sec+o,chunk);
        out+=chunk;off+=chunk;left-=chunk;
    }
    return (int)len;
}
static int temp_write_at(int vol,u32 inode,u32 off,const void *src,u32 len){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=MAX_INODES)return -1;
    VolumeState *v=&vols[vol];
    InodeC *n=&v->inode[inode];
    if(!n->present || n->type!=TYPE_FILE)return -1;
    if(off>n->size || len>n->size-off)return -1;
    u32 left=len;const u8 *in=src;
    while(left){
        u32 blk=off/512,o=off%512,chunk=512-o;if(chunk>left)chunk=left;
        if(o==0 && chunk==512){
            u32 run=left/512;if(run>255)run=255;
            if(!vol_write_many(vol,n->first+blk,in,run))return -1;
            in+=run*512;off+=run*512;left-=run*512;
            continue;
        }
        u8 sec[512];
        if(!vol_read(vol,n->first+blk,sec))return -1;
        copyb(sec+o,in,chunk);
        if(!vol_write(vol,n->first+blk,sec))return -1;
        in+=chunk;off+=chunk;left-=chunk;
    }
    return (int)len;
}
int temp_io(unsigned i,unsigned op,FsReq *r){
    if(op==TEMP_CREATE){
        if(scratch[i] || r->parent || r->type!=FS_FILE)return -1;
        char name[]="Statky-00.tmp";
        name[7]+=(char)(i/10);name[8]+=(char)(i%10);
        int vol=r->vol<=1?(int)r->vol:1;
        int order[2];int nvol=0;
        order[nvol++]=vol;
        if(vol==1)order[nvol++]=0;else order[nvol++]=1;
        u32 size=r->size;
        if(size>8u*1024*1024)return -1;
        int n=-1,useVol=-1;
        for(int k=0;k<nvol && n<=0;k++){
            int v=order[k];
            if(!vols[v].present)continue;
            int ino=fs_create(v,0,name,FS_FILE,0);
            if(ino<=0)continue;
            if(size && fs_write(v,ino,0,size)<0){fs_delete(v,ino);continue;}
            n=ino;useVol=v;
            break;
        }
        if(n<=0)return n<0?n:-1;
        scratch[i]=(unsigned)n;scratchVol[i]=(unsigned char)useVol;
        r->vol=(u32)useVol;r->result=n;
        return n;
    }
    if(!scratch[i] || scratch[i]!=r->inode)return -1;
    int vol=(int)scratchVol[i];
    if(op==FSDELETE)return fs_delete(vol,r->inode);
    if(op==FSWRITE){
        u32 len=r->size;if(len>sizeof r->data)len=sizeof r->data;
        int rc=temp_write_at(vol,r->inode,r->count,r->data,len);
        if(rc<0){logline("temp write failed");}
        return rc;
    }
    if(op==FSREAD){
        u32 max=r->size?r->size:sizeof r->data;
        if(max>sizeof r->data)max=sizeof r->data;
        int rc=temp_read_at(vol,r->inode,r->count,r->data,max);
        if(rc<0){logline("temp read failed");}
        return rc;
    }
    return -1;
}
