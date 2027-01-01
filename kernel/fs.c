#include "drivers.h"
#include "../drivers/io.h"
// StatFS: MBR partition table + block-based filesystem on both IDE channels.
// Layout inside a partition: superblock, inode table, block bitmap, data blocks.
// Files are stored as a contiguous block extent recorded in the inode.

#define INODES 512
#define INODE_BLOCKS 52
#define MAX_BMAP 64
#define FS_MAGIC "STATFS01"
#define PART_TYPE 0x7a
#define TYPE_FREE 0
#define TYPE_FILE 1
#define TYPE_DIR 2

typedef struct {
    u32 magic[2],version,blocks,inodeStart,inodeBlocks,bitmapStart,bitmapBlocks,dataStart,inodeCount;
} Super;

typedef struct {
    u8 present;
    DiskInfo info;
    u32 start,sectors;
    Super sb;
    Inode inode[INODES];
    u8 bitmap[MAX_BMAP*512];
    u8 dirtyBmap;
} VolumeState;

static VolumeState vols[IDE_SLOTS];
static DiskList disks;
static unsigned long long capacity[IDE_SLOTS];

static u8 secbuf[512];

static void zero(void *d,unsigned n){for(unsigned i=0;i<n;i++)((u8*)d)[i]=0;}
static void copyb(void *d,const void *s,unsigned n){
    asm volatile("rep movsb":"+D"(d),"+S"(s),"+c"(n)::"memory");
}
static int streq(const char *a,const char *b){
    while(*a && *a==*b){a++;b++;}
    return *a==*b;
}
static int slen(const char *s){int n=0;while(s[n])n++;return n;}

// ---- ATA PIO / ISO RAM disk ----
// El Torito ISO boot has no IDE disk: the boot loader copies the disk 0 image
// to high memory (physical base at 0x504) and the kernel maps its ISO window
// at virtual 0x10000000 (see core.c task page tables).
#define ISO_MAGIC 0x314f5349u
#define ISO_WINDOW 0x10000000u
static int iso_mode(void){return *(volatile u32*)0x500==ISO_MAGIC;}
static int ata_wait(u16 port,int drq){
    for(int n=0;n<200000;n++){
        u8 s=inb(port+7);
        if(!s || s==255)return 0;
        if(s&128)continue;
        if(s&33)return 0;
        if(!drq || (s&8))return 1;
    }
    return 0;
}
static u8 device(int vol){return (vol&1)?0xf0:0xe0;}
// One ATA command transfers up to 255 sectors back to back: a multi-sector
// READ/WRITE then costs one command instead of one per 512 bytes. Without this
// a sequential transfer is limited by per-command overhead, not by the drive.
static int ata_sector(int vol,u32 lba,void *buf,int write,u32 count){
    if(iso_mode()){
        if(vol)return 0;
        u32 total=*(volatile u32*)0x508;
        if(lba>=total || count>total-lba)return 0;
        // The ISO payload is copied into RAM by the boot loader and mapped
        // writable at ISO_WINDOW, so writes update the in-memory volume for
        // this boot session instead of failing on the read-only CD image.
        u8 *disk=(u8*)(ISO_WINDOW+lba*512u);
        if(write){
            const u8 *src=(const u8*)buf;
            for(u32 i=0;i<count*512u;i++)disk[i]=src[i];
            sectors+=count;
            return 1;
        }
        const volatile u8 *src=(const volatile u8*)(ISO_WINDOW+lba*512u);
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
            // Each sector in a multi-sector PIO transfer needs its own DRQ
            // handshake; reading/writing before it is ready yields garbage.
            if(s && !ata_wait(port,1))return 0;
            if(write){
                asm volatile("rep outsw":"+S"(buf),"+c"(w):"d"(port):"memory");
            }else{
                asm volatile("rep insw":"+D"(buf),"+c"(w):"d"(port):"memory");
                sectors++;
            }
            // The read/write operand of REP INSW/OUTSW has already advanced by 512.
        }
        lba+=n;count-=n;
    }
    if(write && !ata_wait(port,0))return 0;
    if(write){outb(port+7,0xe7);if(!ata_wait(port,0))return 0;}
    return 1;
}
static int vol_read(int vol,u32 block,void *buf){return ata_sector(vol,vols[vol].start+block,buf,0,1);}
static int vol_write(int vol,u32 block,const void *buf){return ata_sector(vol,vols[vol].start+block,(void*)buf,1,1);}
// Extent-level transfer for the temp file path: contiguous sectors in one batch.
int vol_read_many(int vol,u32 block,void *buf,u32 sectors_n){
    return ata_sector(vol,vols[vol].start+block,buf,0,sectors_n);
}
int vol_write_many(int vol,u32 block,const void *buf,u32 sectors_n){
    return ata_sector(vol,vols[vol].start+block,(void*)buf,1,sectors_n);
}

// Read the IDENTIFY block. Master = 0xe0, slave = 0xf0.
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

// ---- Ownership & permissions ---------------------------------------------
// Old volumes leave the inode mode byte zero (it used to be padding). Treat
// those entries as SYSTEM-owned with the default ACL; items in the system
// tree on C: become protected, while folders on the personal volume D: let
// any signed-in user create entries (each new entry is owned by its creator).
static int under_system(VolumeState *v,u32 node){
    u32 first=0,p=node;
    for(int guard=0;p && p<INODES && guard<32;guard++){
        if(p==0)break;
        first=p;p=v->inode[p].parent;
    }
    return first>0 && v->inode[first].type==TYPE_DIR && streq(v->inode[first].name,"System");
}
static void migrate_attrs(VolumeState *v,int vol){
    for(u32 i=0;i<INODES;i++){
        Inode *n=&v->inode[i];
        if(!n->type)continue;
        if(n->mode==0){
            n->owner=0;
            n->mode=(u8)FM_DEFAULT;
            n->flags=0;
            if(vol==0 && i!=0 && under_system(v,i)){
                // /System is protected from ordinary users, but administrators
                // may install new pointer packages into /System/Cursors (the
                // shipped theme folders inside stay protected).
                int cursorsDir=n->type==TYPE_DIR && streq(n->name,"Cursors") &&
                    n->parent<INODES && streq(v->inode[n->parent].name,"System") &&
                    v->inode[n->parent].parent==0;
                n->flags=cursorsDir?0:IF_PROTECTED;
            }
            if(vol==1 && n->type==TYPE_DIR)n->mode|=(FM_WRITE<<4);
        }
    }
    Inode *root=&v->inode[0];
    if(vol==1 && root->type==TYPE_DIR)root->mode|=(FM_WRITE<<4);
}

// ---- Mount ----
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
        copyb(&v->sb,secbuf,sizeof v->sb);
        static const char magic[8]={'S','T','A','T','F','S','0','1'};
        int ok=1;for(int i=0;i<8;i++)if(((u8*)&v->sb.magic)[i]!=magic[i])ok=0;
        if(!ok || v->sb.version!=1 || v->sb.inodeCount!=INODES || v->sb.inodeBlocks!=INODE_BLOCKS)continue;
        if(v->sb.bitmapBlocks>MAX_BMAP || v->sb.blocks>v->sectors ||
           v->sb.blocks>4096*v->sb.bitmapBlocks || v->sb.dataStart>=v->sb.blocks ||
           v->sb.inodeStart!=1 || v->sb.bitmapStart!=1+INODE_BLOCKS ||
           v->sb.dataStart<v->sb.bitmapStart+v->sb.bitmapBlocks)continue;
        for(u32 b=0;b<INODE_BLOCKS;b++){
            if(!vol_read(vol,v->sb.inodeStart+b,secbuf))return 0;
            for(u32 k=0;k<10 && b*10+k<INODES;k++)
                copyb(&v->inode[b*10+k],secbuf+k*sizeof(Inode),sizeof(Inode));
        }
        for(u32 b=0;b<v->sb.bitmapBlocks;b++)
            if(!vol_read(vol,v->sb.bitmapStart+b,v->bitmap+b*512))return 0;
        migrate_attrs(v,vol);
        v->present=1;v->dirtyBmap=0;
        return 1;
    }
    return 0;
}
void fs_disks(DiskList *out){copyb(out,&disks,sizeof disks);}
void fs_init(void){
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
    // Match each native drive at most once, even for equal-sized disks.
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

// ---- Block bitmap ----
static int bit_get(const u8 *m,u32 b){return (m[b>>3]>>(b&7))&1;}
static void bit_set(u8 *m,u32 b,int on){
    if(on)m[b>>3]|=1<<(b&7);else m[b>>3]&=~(1<<(b&7));
}
static int alloc_run(int vol,u32 n,u32 *out){
    VolumeState *v=&vols[vol];
    if(!n)return 0;
    u32 run=0,start=0;
    for(u32 b=v->sb.dataStart;b<v->sb.blocks;b++){
        if(!bit_get(v->bitmap,b)){if(!run)start=b;if(++run==n){*out=start;return 1;}}
        else run=0;
    }
    return 0;
}
static void mark_run(int vol,u32 start,u32 n,int on){
    VolumeState *v=&vols[vol];
    for(u32 b=start;b<start+n && b<v->sb.blocks;b++)bit_set(v->bitmap,b,on);
    v->dirtyBmap=1;
}
static int flush_bitmap(int vol){
    VolumeState *v=&vols[vol];
    if(!v->present)return 0;
    // write_inode_block already committed each changed record. StatFS packs
    // ten 48-byte inodes per sector with 32 bytes of padding. Never serialize
    // the contiguous RAM array over those sectors (or past its end).
    if(v->dirtyBmap){
        for(u32 b=0;b<v->sb.bitmapBlocks;b++)
            if(!vol_write(vol,v->sb.bitmapStart+b,v->bitmap+b*512))return 0;
        v->dirtyBmap=0;
    }
    return 1;
}
static int write_inode_block(int vol,int idx){
    VolumeState *v=&vols[vol];
    u32 blk=v->sb.inodeStart+idx/10;
    unsigned off=(idx%10)*sizeof(Inode);
    if(!vol_read(vol,blk,secbuf))return 0;
    copyb(secbuf+off,&v->inode[idx],sizeof(Inode));
    return vol_write(vol,blk,secbuf);
}

// ---- Queries ----
static u32 count_free(int vol){
    VolumeState *v=&vols[vol];u32 n=0;
    for(u32 b=v->sb.dataStart;b<v->sb.blocks;b++)if(!bit_get(v->bitmap,b))n++;
    return n;
}
int fs_stat(int vol,Volume *out){
    if(vol<0 || vol>=IDE_SLOTS)return -1;
    zero(out,sizeof *out);
    VolumeState *v=&vols[vol];
    copyb(out->model,v->info.model,41);copyb(out->serial,v->info.serial,21);
    out->sectorSize=512;out->sectors=v->info.sectors;
    if(!v->present)return 0;
    out->partStart=v->start;out->partSectors=v->sectors;
    out->fsSectors=v->sb.blocks-v->sb.dataStart;
    out->dataSectors=out->fsSectors;
    out->freeSectors=count_free(vol);
    out->inodes=v->sb.inodeCount;
    for(u32 i=0;i<INODES;i++)if(v->inode[i].type)out->usedInodes++;
    out->mounted=1;
    return 0;
}
// Build the absolute path of a directory inode by walking parent links.
static void dir_path(VolumeState *v,u32 node,char *out,unsigned max){
    u32 chain[16];int n=0;
    while(n<16){chain[n++]=(int)node;if(!node)break;
        if(node>=INODES || v->inode[node].type!=TYPE_DIR)break;node=v->inode[node].parent;}
    unsigned o=0;
    if(chain[n-1]!=0){if(max>1){out[0]='/';out[1]=0;}o=1;return;}
    while(--n>0){
        Inode *d=&v->inode[chain[n-1]];
        unsigned l=0;while(d->name[l] && l<27)l++;
        if(o+l+2>=max)break;
        out[o++]='/';for(unsigned i=0;i<l;i++)out[o++]=d->name[i];
    }
    if(!o && max>1){out[o++]='/';}
    out[o]=0;
}
// Rebuild the canonical path from the chosen inode, rejecting truncated paths.
int fs_image_path(unsigned vol,u32 node,char *path,char *name){
    if(vol>=IDE_SLOTS || !vols[vol].present || !node || node>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *file=&v->inode[node];
    if(file->type!=FS_FILE || file->name[27])return -1;
    int len=slen(file->name);
    if(!len)return -1; // Validate the image itself in load_volume.
    dir_path(v,file->parent,path,128);
    int n=slen(path);
    if(n>1)path[n++]='/';
    if(n+len>=128)return -1;
    copyb(name,file->name,len+1);
    copyb(path+n,name,len+1);
    u32 check;
    return fs_lookup(vol,path,&check)==0 && check==node?0:-1;
}
int fs_table(int vol,u32 parent,FsReq *t){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present)return -1;
    VolumeState *v=&vols[vol];
    if(parent>=INODES || v->inode[parent].type!=TYPE_DIR)return -1;
    dir_path(v,parent,t->path,sizeof t->path);
    t->count=0;
    for(u32 i=0;i<INODES && t->count<256;i++){
        Inode *n=&v->inode[i];
        if(!n->type || n->parent!=parent || i==parent)continue;
        FsEntry *e=&t->entries[t->count++];
        zero(e,sizeof *e);
        copyb(e->name,n->name,28);e->size=n->size;e->first=n->first;
        e->parent=n->parent;e->inode=i;e->type=n->type;e->used=1;
        e->owner=n->owner;e->mode=n->mode;e->flags=n->flags;e->rsvd=0;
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
        char comp[28];int n=0;
        while(*p && *p!='/' && n<27)comp[n++]=*p++;
        comp[n]=0;
        while(*p=='/')p++;
        int found=-1;
        for(u32 i=1;i<INODES;i++){
            if(v->inode[i].type && v->inode[i].parent==cur && streq(v->inode[i].name,comp)){found=i;break;}
        }
        if(found<0)return -1;
        cur=found;
    }
    *inode=cur;return 0;
}
int fs_read(int vol,u32 inode,void *dst,u32 max){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(!n->type || n->type!=TYPE_FILE)return -1;
    u32 size=n->size>max?max:n->size;
    u32 blocks=(size+511)/512;
    for(u32 b=0;b<blocks;b++){
        if(!vol_read(vol,n->first+b,(u8*)dst+b*512))return -1;
    }
    return (int)size;
}
u32 fs_size(int vol,u32 inode){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=INODES)return 0;
    return vols[vol].inode[inode].size;
}
int fs_write(int vol,u32 inode,const void *src,u32 size){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(n->type!=TYPE_FILE)return -1;
    u32 need=(size+511)/512;
    u32 first=n->first,had=n->blocks;
    if(need>had || !first){
        if(!alloc_run(vol,need,&first))return -1;
        if(had)mark_run(vol,n->first,had,0);
        mark_run(vol,first,need,1);
        n->first=first;n->blocks=need;
    }else if(need<had){
        mark_run(vol,first+need,had-need,0);
        n->blocks=need;
    }
    n->size=size;
    for(u32 b=0;b<need;b++){
        u8 tmp[512];zero(tmp,512);
        u32 off=b*512,n2=size-off>512?512:size-off;
        copyb(tmp,(const u8*)src+off,n2);
        if(!vol_write(vol,first+b,tmp))return -1;
    }
    if(!write_inode_block(vol,(int)inode))return -1;
    if(!flush_bitmap(vol))return -1;
    return (int)size;
}
// Write a byte range into a file at an explicit offset, extending the
// contiguous extent when needed. FSWRITE uses this when offset != 0 so a
// caller can stream a large file in 4 KiB chunks.
int fs_write_at(int vol,u32 inode,u32 off,const void *src,u32 size){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=INODES)return -1;
    if(off>0x7fffffffu || size>0x7fffffffu-off)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(n->type!=TYPE_FILE)return -1;
    if(!size)return 0;
    u32 oldSize=n->size,oldBlocks=n->blocks,oldFirst=n->first;
    u32 end=off+size,newSize=end>oldSize?end:oldSize;
    u32 need=(newSize+511)/512;
    if(need>oldBlocks){
        int extended=0;
        if(oldFirst && oldBlocks && oldFirst+need<=v->sb.blocks){
            int free=1;
            for(u32 b=oldBlocks;b<need;b++)
                if(bit_get(v->bitmap,oldFirst+b)){free=0;break;}
            if(free){
                mark_run(vol,oldFirst+oldBlocks,need-oldBlocks,1);
                n->blocks=need;extended=1;
            }
        }
        if(!extended){
            u32 nf=0;
            if(!alloc_run(vol,need,&nf))return -1;
            for(u32 b=0;b<oldBlocks;b++){
                if(!vol_read(vol,oldFirst+b,secbuf)){mark_run(vol,nf,need,0);return -1;}
                if(!vol_write(vol,nf+b,secbuf)){mark_run(vol,nf,need,0);return -1;}
            }
            if(oldBlocks)mark_run(vol,oldFirst,oldBlocks,0);
            mark_run(vol,nf,need,1);
            n->first=nf;n->blocks=need;
        }
    }else if(need<oldBlocks){
        mark_run(vol,oldFirst+need,oldBlocks-need,0);
        n->blocks=need;
    }
    n->size=newSize;
    u32 done=0;
    while(done<size){
        u32 pos=off+done,blk=pos/512,bo=pos%512;
        u32 chunk=512-bo;if(chunk>size-done)chunk=size-done;
        u8 tmp[512];
        if(bo || chunk<512){
            if(!vol_read(vol,n->first+blk,tmp))return -1;
        }
        copyb(tmp+bo,(const u8*)src+done,chunk);
        if(!vol_write(vol,n->first+blk,tmp))return -1;
        done+=chunk;
    }
    if(!write_inode_block(vol,(int)inode))return -1;
    if(!flush_bitmap(vol))return -1;
    return (int)size;
}
// Invalidate temporary file handles before StatFS can reuse their inode.
static unsigned scratch[TASK_SLOTS];
static unsigned char scratchVol[TASK_SLOTS];
static int free_inode(int vol,int idx){
    if(vol>=0 && vol<IDE_SLOTS)for(int i=APP_FIRST;i<TASK_SLOTS;i++)
        if(scratchVol[i]==(unsigned)vol && scratch[i]==(unsigned)idx)scratch[i]=0;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[idx];
    if(n->blocks)mark_run(vol,n->first,n->blocks,0);
    zero(n,sizeof *n);
    return write_inode_block(vol,idx);
}
static int new_inode(int vol,u32 parent,const char *name,u8 type,unsigned uid){
    VolumeState *v=&vols[vol];
    if(!name[0] || slen(name)>27)return -1;
    for(u32 i=1;i<INODES;i++)
        if(v->inode[i].type && v->inode[i].parent==parent && streq(v->inode[i].name,name))return -2;
    int slot=-1;
    for(u32 i=1;i<INODES;i++)if(!v->inode[i].type){slot=i;break;}
    if(slot<0)return -3;
    Inode *n=&v->inode[slot];
    zero(n,sizeof *n);
    copyb(n->name,name,slen(name)+1);
    n->parent=parent;n->magic=INODE_MAGIC;n->type=type;
    // New entries are owned by the creating account (SYSTEM uid 0 creates
    // protected system items). Default ACL: owner read/write/delete/exec,
    // everyone else read/exec only.
    n->owner=(u8)uid;
    n->mode=(u8)FM_DEFAULT;
    n->flags=(uid==0)?(u8)IF_PROTECTED:0;
    if(!write_inode_block(vol,slot) || !flush_bitmap(vol))return -4;
    return slot;
}
int fs_parent(int vol,u32 inode,u32 *parent){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=INODES)return -1;
    Inode *n=&vols[vol].inode[inode];
    if(!n->type)return -1;
    *parent=n->parent;
    return 0;
}
// True when inode is dir itself or lives inside dir (walking parent links).
int fs_in_subtree(int vol,u32 inode,u32 dir){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=INODES || dir>=INODES)return 0;
    for(int depth=0;depth<8;depth++){
        if(inode==dir)return 1;
        if(!inode)return 0;
        u32 parent;
        if(fs_parent(vol,inode,&parent)<0)return 0;
        inode=parent;
    }
    return 0;
}
// Find one child entry by name inside a directory inode.
int fs_lookup_child(int vol,u32 parent,const char *name,u32 *out){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || parent>=INODES)return -1;
    VolumeState *v=&vols[vol];
    if(v->inode[parent].type!=TYPE_DIR)return -1;
    for(u32 i=1;i<INODES;i++)
        if(v->inode[i].type && v->inode[i].parent==parent && streq(v->inode[i].name,name)){
            *out=i;return 0;
        }
    return -1;
}
// Remove a whole subtree (files and directories, deepest first). Used by the
// package uninstaller. Returns 0 when the directory ends up empty and deleted.
static int delete_tree(int vol,u32 node){
    VolumeState *v=&vols[vol];
    for(u32 i=1;i<INODES;i++){
        if(!v->inode[i].type || v->inode[i].parent!=node)continue;
        if(v->inode[i].type==TYPE_DIR){
            if(delete_tree(vol,i)<0)return -1;
        }else if(free_inode(vol,(int)i)<0)return -1;
    }
    if(!v->inode[node].type)return 0;
    return free_inode(vol,(int)node)?0:-1;
}
int fs_delete_tree(int vol,const char *path){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present)return -1;
    u32 inode;
    if(fs_lookup(vol,path,&inode)<0 || !inode)return -1;
    if(vols[vol].inode[inode].type!=TYPE_DIR)return -1;
    if(delete_tree(vol,inode)<0)return -1;
    return flush_bitmap(vol)?0:-1;
}
int fs_create(int vol,u32 parent,const char *name,u8 type,unsigned uid){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present)return -1;
    VolumeState *v=&vols[vol];
    if(parent>=INODES || v->inode[parent].type!=TYPE_DIR)return -1;
    return new_inode(vol,parent,name,type,uid);
}
int fs_delete(int vol,u32 inode){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode==0 || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(!n->type)return -1;
    if(n->type==TYPE_DIR){
        for(u32 i=1;i<INODES;i++)
            if(v->inode[i].type && v->inode[i].parent==inode)return -2;
    }
    if(free_inode(vol,(int)inode)<0)return -1;
    return flush_bitmap(vol)?0:-1;
}
int fs_rename(int vol,u32 inode,const char *name){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode==0 || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(!n->type || !name[0] || slen(name)>27)return -1;
    for(u32 i=1;i<INODES;i++)
        if(i!=inode && v->inode[i].type && v->inode[i].parent==n->parent && streq(v->inode[i].name,name))return -2;
    zero(n->name,28);copyb(n->name,name,slen(name)+1);
    if(!write_inode_block(vol,(int)inode))return -1;
    return flush_bitmap(vol)?0:-1;
}
// Move an entry to another directory (same volume) and optionally rename it.
// Used by Atlas to put deleted items into the recycle bin.
int fs_move(int vol,u32 inode,u32 parent,const char *name){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode==0 || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(!n->type || parent>=INODES || v->inode[parent].type!=TYPE_DIR)return -1;
    if(!name[0] || slen(name)>27)return -1;
    // Never move a directory into itself or one of its descendants.
    for(u32 p=parent;p!=0;p=v->inode[p].parent){
        if(p==inode)return -1;
        if(p>=INODES)return -1;
    }
    for(u32 i=1;i<INODES;i++)
        if(i!=inode && v->inode[i].type && v->inode[i].parent==parent && streq(v->inode[i].name,name))return -2;
    n->parent=(u16)parent;
    zero(n->name,28);copyb(n->name,name,slen(name)+1);
    if(!write_inode_block(vol,(int)inode))return -1;
    return flush_bitmap(vol)?0:-1;
}

// Effective access check for a file/directory. SYSTEM (特殊权限) bypasses
// everything; protected files reject even administrators until they take
// ownership; otherwise the owner ACL wins, administrators manage any
// unprotected entry, and other users only get what the "other" nibble grants
// (folders on D: grant write so users can create their own entries).
int fs_perm(int vol,u32 inode,unsigned uid,unsigned role,unsigned op){
    if(vol<0||vol>=IDE_SLOTS||!vols[vol].present||inode>=INODES)return 0;
    Inode *n=&vols[vol].inode[inode];
    if(!n->type)return 0;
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
    if(vol<0||vol>=IDE_SLOTS||!vols[vol].present||inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(!n->type)return -1;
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
int fs_chmod(int vol,u32 inode,unsigned mode){
    if(vol<0||vol>=IDE_SLOTS||!vols[vol].present||inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(!n->type)return -1;
    // ACL nibbles (owner 0..2, other 4..6); execute bits are kept as-is.
    n->mode=(u8)((n->mode&0x88u)|(mode&0x77u));
    if(!write_inode_block(vol,(int)inode))return -1;
    return flush_bitmap(vol)?0:-1;
}
int fs_takeover(int vol,u32 inode,unsigned uid){
    if(vol<0||vol>=IDE_SLOTS||!vols[vol].present||inode==0||inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(!n->type)return -1;
    n->owner=(u8)uid;
    n->flags=(uid==0)?(u8)IF_PROTECTED:0;
    n->mode=(u8)((n->mode&0xF0u)|0x0Fu); // new owner gets full control
    if(!write_inode_block(vol,(int)inode))return -1;
    return flush_bitmap(vol)?0:-1;
}

// Recursive byte total of a directory subtree (used by Settings storage page).
static u32 dir_bytes(VolumeState *v,u32 node,int depth){
    if(depth>8)return 0;
    u32 sum=0;
    for(u32 i=1;i<INODES;i++){
        Inode *n=&v->inode[i];
        if(!n->type || n->parent!=node)continue;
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
// Module image access for the PE loader.
// Read a byte range of a file straight to dst (used by the PE loader so a
// module of any size loads without a kernel-wide staging buffer).
int fs_read_at(int vol,u32 inode,u32 off,u8 *dst,u32 n){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *in=&v->inode[inode];
    if(!in->type || in->type!=TYPE_FILE)return -1;
    if(off>in->size || n>in->size-off)return -1;
    while(n){
        // Loaded images are contiguous. Batch aligned sectors, with the
        // single-sector path below as fallback for partial or failed reads.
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
// Module image access for the PE loader: fs_read_at streams a byte range
// straight into the destination, so no kernel-wide staging buffer is needed.

// Byte-offset I/O inside a temp file. Whole aligned runs are transferred in one
// multi-sector ATA command (up to 255 sectors per command); only a partial
// leading or trailing sector needs a read-modify-write.
static int temp_read_at(int vol,u32 inode,u32 off,void *dst,u32 max){
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(n->type!=TYPE_FILE)return -1;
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
    if(vol<0 || vol>=IDE_SLOTS || !vols[vol].present || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(n->type!=TYPE_FILE)return -1;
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
// Standalone applications have one temporary file each, no general file access.
// FsReq.count carries the byte offset for FSWRITE/FSREAD here; TEMP_CREATE
// with size>0 reserves a fixed-size file so offset writes never change its
// extent (and therefore never touch filesystem metadata).
// The volume is a request, not a requirement: an unwritable D: falls back to
// the system volume, because the benchmark measures the machine, not the disk
// the user happens to have mounted as a personal volume.
void drop_temp(unsigned i){
    if(scratch[i])fs_delete(scratchVol[i],scratch[i]);
    scratch[i]=0;
}
int temp_io(unsigned i,unsigned op,FsReq *r){
    static unsigned trace;
    if(trace<6){trace++;logline(op==TEMP_CREATE?"tmp create":op==FSWRITE?"tmp write":op==FSREAD?"tmp read":"tmp delete");}
    if(op==TEMP_CREATE){
        if(scratch[i] || r->parent || r->type!=FS_FILE){logline("temp busy");return -1;}
        char name[]="Statky-00.tmp";
        name[7]+=(char)(i/10);name[8]+=(char)(i%10);
        int vol=r->vol<=1?(int)r->vol:1;
        // Preference order: the asked volume first, then the other writable one.
        int order[2];int nvol=0;
        order[nvol++]=vol;
        if(vol==1)order[nvol++]=0;else order[nvol++]=1;
        u32 size=r->size;
        if(size>8u*1024*1024)return -1;
        u32 need=(size+511)/512,first=0;
        int n=-1,useVol=-1;
        for(int k=0;k<nvol && n<=0;k++){
            int v=order[k];
            if(!vols[v].present)continue;
            if(size){
                if(!alloc_run(v,need,&first))continue;
            }
            int ino=fs_create(v,0,name,FS_FILE,0);
            if(ino<=0)continue;
            if(!size)mark_run(v,0,0,0);          // keeps the compiler honest; no-op
            n=ino;useVol=v;
            if(size){
                mark_run(v,first,need,1);
                Inode *in=&vols[v].inode[ino];
                in->first=first;in->blocks=need;in->size=size;
                if(!write_inode_block(v,ino) || !flush_bitmap(v)){
                    fs_delete(v,(u32)ino);
                    n=-1;useVol=-1;
                    continue;
                }
            }
            break;
        }
        if(n<=0){logline("Temp create failed");return n<0?n:-1;}
        scratch[i]=(unsigned)n;scratchVol[i]=(unsigned char)useVol;
        r->vol=(u32)useVol;r->result=n;
        return n;
    }
    if(!scratch[i] || scratch[i]!=r->inode){logline("temp handle mismatch");return -1;}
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
