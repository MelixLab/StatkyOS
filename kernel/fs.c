#include "drivers.h"
#include "../drivers/io.h"
// StatFS: MBR partition table + block-based filesystem on both IDE disks.
// Layout inside a partition: superblock, inode table, block bitmap, data blocks.
// Files are stored as a contiguous block extent recorded in the inode.

#define INODES 256
#define INODE_BLOCKS 26
#define MAX_BMAP 16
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

static VolumeState vols[2];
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

// ---- ATA PIO ----
static int ata_wait(int drq){
    for(int n=0;n<200000;n++){
        u8 s=inb(0x1f7);
        if(!s || s==255)return 0;
        if(s&128)continue;
        if(s&33)return 0;
        if(!drq || (s&8))return 1;
    }
    return 0;
}
static u8 device(int vol){return vol?0xf0:0xe0;}
static int ata_sector(int vol,u32 lba,void *buf,int write,u32 count){
    while(count){
        unsigned n=count>1?1:1;
        outb(0x1f6,device(vol)|((lba>>24)&15));
        for(int j=0;j<4;j++)inb(0x3f6);
        outb(0x1f2,n);outb(0x1f3,lba);outb(0x1f4,lba>>8);outb(0x1f5,lba>>16);
        outb(0x1f7,write?0x30:0x20);
        if(!ata_wait(1))return 0;
        unsigned w=256;
        if(write){
            asm volatile("rep outsw":"+S"(buf),"+c"(w):"d"(0x1f0):"memory");
            if(!ata_wait(0))return 0;
        }else{
            asm volatile("rep insw":"+D"(buf),"+c"(w):"d"(0x1f0):"memory");
            sectors++;
        }
        buf=(u8*)buf+512;lba++;count--;
    }
    if(write && !ata_wait(0))return 0;
    if(write){outb(0x1f7,0xe7);if(!ata_wait(0))return 0;}
    return 1;
}
static int vol_read(int vol,u32 block,void *buf){return ata_sector(vol,vols[vol].start+block,buf,0,1);}
static int vol_write(int vol,u32 block,const void *buf){return ata_sector(vol,vols[vol].start+block,(void*)buf,1,1);}

// Read the IDENTIFY block. Master = 0xe0, slave = 0xf0.
int ata_identify(int vol,DiskInfo *out){
    zero(out,sizeof *out);
    outb(0x1f6,device(vol));
    for(int j=0;j<4;j++)inb(0x3f6);
    outb(0x1f2,0);outb(0x1f3,0);outb(0x1f4,0);outb(0x1f5,0);
    outb(0x1f7,0xec);
    u8 s=inb(0x1f7);
    if(!s || s==255)return 0;
    if(!ata_wait(1))return 0;
    static u16 w[256];u16 *p=w;unsigned n=256;
    asm volatile("rep insw":"+D"(p),"+c"(n):"d"(0x1f0):"memory");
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
    return ok;
}

// ---- Mount ----
static int fs_mount_vol(int vol){
    VolumeState *v=&vols[vol];
    v->present=0;
    if(!ata_identify(vol,&v->info))return 0;
    if(!ata_sector(vol,0,secbuf,0,1))return 0;
    if(secbuf[510]!=0x55 || secbuf[511]!=0xaa)return 0;
    for(int p=0;p<4;p++){
        u8 *e=secbuf+446+p*16;
        if(e[4]!=PART_TYPE)continue;
        v->start=*(u32*)(e+8);v->sectors=*(u32*)(e+12);
        if(!v->start || !v->sectors || v->start+v->sectors>v->info.sectors)continue;
        if(!vol_read(vol,0,&v->sb))continue;
        static const char magic[8]=FS_MAGIC;
        int ok=1;for(int i=0;i<8;i++)if(((u8*)&v->sb.magic)[i]!=magic[i])ok=0;
        if(!ok || v->sb.version!=1 || v->sb.inodeCount!=INODES || v->sb.inodeBlocks!=INODE_BLOCKS)continue;
        if(v->sb.bitmapBlocks>MAX_BMAP || v->sb.dataStart>=v->sectors)continue;
        for(u32 b=0;b<INODE_BLOCKS;b++){
            if(!vol_read(vol,v->sb.inodeStart+b,secbuf))return 0;
            for(u32 k=0;k<10 && b*10+k<INODES;k++)
                copyb(&v->inode[b*10+k],secbuf+k*sizeof(Inode),sizeof(Inode));
        }
        for(u32 b=0;b<v->sb.bitmapBlocks;b++)
            if(!vol_read(vol,v->sb.bitmapStart+b,v->bitmap+b*512))return 0;
        v->present=1;v->dirtyBmap=0;
        return 1;
    }
    return 0;
}
void fs_init(void){
    for(int i=0;i<2;i++){
        int ok=fs_mount_vol(i);
        logline(ok?(i?"Disk1 mounted":"Disk0 mounted"):(i?"Disk1 unmounted":"Disk0 unmounted"));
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
static int flush_meta(int vol){
    VolumeState *v=&vols[vol];
    if(!v->present)return 0;
    for(u32 b=0;b<INODE_BLOCKS;b++)
        if(!vol_write(vol,v->sb.inodeStart+b,(u8*)v->inode+b*512))return 0;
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
    int off=(idx%10)*48;
    if(!vol_read(vol,blk,secbuf))return 0;
    copyb(secbuf+off,&v->inode[idx],48);
    return vol_write(vol,blk,secbuf);
}

// ---- Queries ----
static u32 count_free(int vol){
    VolumeState *v=&vols[vol];u32 n=0;
    for(u32 b=v->sb.dataStart;b<v->sb.blocks;b++)if(!bit_get(v->bitmap,b))n++;
    return n;
}
int fs_stat(int vol,Volume *out){
    if(vol<0 || vol>1)return -1;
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
    if(vol>1 || !vols[vol].present || !node || node>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *file=&v->inode[node];
    if(file->type!=FS_FILE || file->name[27])return -1;
    int len=slen(file->name);
    if(len<5 || file->name[len-4]!='.' || (file->name[len-3]|32)!='e' ||
       (file->name[len-2]|32)!='x' || (file->name[len-1]|32)!='e')return -1;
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
    if(vol<0 || vol>1 || !vols[vol].present)return -1;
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
    }
    return 0;
}
int fs_lookup(int vol,const char *path,u32 *inode){
    if(vol<0 || vol>1 || !vols[vol].present)return -1;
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
    if(vol<0 || vol>1 || !vols[vol].present || inode>=INODES)return -1;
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
    if(vol<0 || vol>1 || !vols[vol].present || inode>=INODES)return 0;
    return vols[vol].inode[inode].size;
}
int fs_write(int vol,u32 inode,const void *src,u32 size){
    if(vol<0 || vol>1 || !vols[vol].present || inode>=INODES)return -1;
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
    if(!flush_meta(vol))return -1;
    return (int)size;
}
// Invalidate temporary file handles before StatFS can reuse their inode.
static unsigned scratch[TASK_SLOTS];
static int free_inode(int vol,int idx){
    if(vol==1)for(int i=APP_FIRST;i<TASK_SLOTS;i++)if(scratch[i]==(unsigned)idx)scratch[i]=0;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[idx];
    if(n->blocks)mark_run(vol,n->first,n->blocks,0);
    zero(n,sizeof *n);
    return write_inode_block(vol,idx);
}
static int new_inode(int vol,u32 parent,const char *name,u8 type){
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
    if(!write_inode_block(vol,slot) || !flush_meta(vol))return -4;
    return slot;
}
int fs_parent(int vol,u32 inode,u32 *parent){
    if(vol<0 || vol>1 || !vols[vol].present || inode>=INODES)return -1;
    Inode *n=&vols[vol].inode[inode];
    if(!n->type)return -1;
    *parent=n->parent;
    return 0;
}
// True when inode is dir itself or lives inside dir (walking parent links).
int fs_in_subtree(int vol,u32 inode,u32 dir){
    if(vol<0 || vol>1 || !vols[vol].present || inode>=INODES || dir>=INODES)return 0;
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
    if(vol<0 || vol>1 || !vols[vol].present || parent>=INODES)return -1;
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
    if(vol<0 || vol>1 || !vols[vol].present)return -1;
    u32 inode;
    if(fs_lookup(vol,path,&inode)<0 || !inode)return -1;
    if(vols[vol].inode[inode].type!=TYPE_DIR)return -1;
    return delete_tree(vol,inode);
}
int fs_create(int vol,u32 parent,const char *name,u8 type){
    if(vol<0 || vol>1 || !vols[vol].present)return -1;
    VolumeState *v=&vols[vol];
    if(parent>=INODES || v->inode[parent].type!=TYPE_DIR)return -1;
    return new_inode(vol,parent,name,type);
}
int fs_delete(int vol,u32 inode){
    if(vol<0 || vol>1 || !vols[vol].present || inode==0 || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(!n->type)return -1;
    if(n->type==TYPE_DIR){
        for(u32 i=1;i<INODES;i++)
            if(v->inode[i].type && v->inode[i].parent==inode)return -2;
    }
    if(free_inode(vol,(int)inode)<0)return -1;
    return flush_meta(vol)?0:-1;
}
int fs_rename(int vol,u32 inode,const char *name){
    if(vol<0 || vol>1 || !vols[vol].present || inode==0 || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(!n->type || !name[0] || slen(name)>27)return -1;
    for(u32 i=1;i<INODES;i++)
        if(i!=inode && v->inode[i].type && v->inode[i].parent==n->parent && streq(v->inode[i].name,name))return -2;
    zero(n->name,28);copyb(n->name,name,slen(name)+1);
    if(!write_inode_block(vol,(int)inode))return -1;
    return flush_meta(vol)?0:-1;
}
// Move an entry to another directory (same volume) and optionally rename it.
// Used by Atlas to put deleted items into the recycle bin.
int fs_move(int vol,u32 inode,u32 parent,const char *name){
    if(vol<0 || vol>1 || !vols[vol].present || inode==0 || inode>=INODES)return -1;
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
    return flush_meta(vol)?0:-1;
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
    if(vol<0 || vol>1 || !vols[vol].present)return 0;
    u32 inode;
    if(fs_lookup(vol,path,&inode)<0)return 0;
    return dir_bytes(&vols[vol],inode,0);
}
// Module image access for the PE loader.
// Read a byte range of a file straight to dst (used by the PE loader so a
// module of any size loads without a kernel-wide staging buffer).
int fs_read_at(int vol,u32 inode,u32 off,u8 *dst,u32 n){
    if(vol<0 || vol>1 || !vols[vol].present || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *in=&v->inode[inode];
    if(!in->type || in->type!=TYPE_FILE)return -1;
    if(off>in->size || n>in->size-off)return -1;
    while(n){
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

// Byte-offset I/O inside a temp file. Blocks are addressed directly; a full
// aligned sector is transferred straight into the caller buffer, while a
// partial sector is read-modify-written so neighbouring bytes survive.
static int temp_read_at(int vol,u32 inode,u32 off,void *dst,u32 max){
    if(vol<0 || vol>1 || !vols[vol].present || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(n->type!=TYPE_FILE)return -1;
    if(off>=n->size)return 0;
    u32 len=n->size-off;if(len>max)len=max;
    u32 left=len;u8 *out=dst;
    while(left){
        u32 blk=off/512,o=off%512,chunk=512-o;if(chunk>left)chunk=left;
        if(o==0 && chunk==512){
            if(!vol_read(vol,n->first+blk,out))return -1;
        }else{
            u8 sec[512];
            if(!vol_read(vol,n->first+blk,sec))return -1;
            copyb(out,sec+o,chunk);
        }
        out+=chunk;off+=chunk;left-=chunk;
    }
    return (int)len;
}
static int temp_write_at(int vol,u32 inode,u32 off,const void *src,u32 len){
    if(vol<0 || vol>1 || !vols[vol].present || inode>=INODES)return -1;
    VolumeState *v=&vols[vol];
    Inode *n=&v->inode[inode];
    if(n->type!=TYPE_FILE)return -1;
    if(off>n->size || len>n->size-off)return -1;
    u32 left=len;const u8 *in=src;
    while(left){
        u32 blk=off/512,o=off%512,chunk=512-o;if(chunk>left)chunk=left;
        if(o==0 && chunk==512){
            if(!vol_write(vol,n->first+blk,in))return -1;
        }else{
            u8 sec[512];
            if(!vol_read(vol,n->first+blk,sec))return -1;
            copyb(sec+o,in,chunk);
            if(!vol_write(vol,n->first+blk,sec))return -1;
        }
        in+=chunk;off+=chunk;left-=chunk;
    }
    return (int)len;
}
// Standalone applications have one temporary file each, no general file access.
// FsReq.count carries the byte offset for FSWRITE/FSREAD here; TEMP_CREATE
// with size>0 reserves a fixed-size file so offset writes never change its
// extent (and therefore never touch filesystem metadata).
void drop_temp(unsigned i){
    if(scratch[i])fs_delete(1,scratch[i]);
    scratch[i]=0;
}
int temp_io(unsigned i,unsigned op,FsReq *r){
    if(r->vol!=1)return -1;
    if(op==TEMP_CREATE){
        if(scratch[i] || r->parent || r->type!=FS_FILE)return -1;
        char name[]="Statky-00.tmp";
        name[7]+=(char)(i/10);name[8]+=(char)(i%10);
        int n=fs_create(1,0,name,FS_FILE);
        if(n<=0)return n;
        scratch[i]=(unsigned)n;
        // A non-zero size reserves the whole extent up front: later offset
        // writes stay inside it and need no metadata flush per call.
        u32 size=r->size;
        if(size){
            if(size>8u*1024*1024){fs_delete(1,(u32)n);scratch[i]=0;return -1;}
            VolumeState *v=&vols[1];
            u32 need=(size+511)/512,first=0;
            if(!alloc_run(1,need,&first)){fs_delete(1,(u32)n);scratch[i]=0;return -1;}
            mark_run(1,first,need,1);
            Inode *in=&v->inode[n];
            in->first=first;in->blocks=need;in->size=size;
            if(!write_inode_block(1,n) || !flush_meta(1)){fs_delete(1,(u32)n);scratch[i]=0;return -1;}
        }
        r->result=n;
        return n;
    }
    if(!scratch[i] || scratch[i]!=r->inode)return -1;
    if(op==FSDELETE)return fs_delete(1,r->inode);
    if(op==FSWRITE){
        u32 len=r->size;if(len>sizeof r->data)len=sizeof r->data;
        return temp_write_at(1,r->inode,r->count,r->data,len);
    }
    if(op==FSREAD){
        u32 max=r->size?r->size:sizeof r->data;
        if(max>sizeof r->data)max=sizeof r->data;
        return temp_read_at(1,r->inode,r->count,r->data,max);
    }
    return -1;
}
