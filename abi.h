#pragma once
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
enum { WIDTH=1152, HEIGHT=720, BASE=0x4000000, SIZE=0x400000,
       CANVAS=BASE+SIZE, BACK=CANVAS+SIZE, TM=BACK+SIZE, PAD=TM+SIZE,
       TW=844, TH=464, ATLAS=PAD+SIZE, FW=842,FH=462, NW=524, NH=362,
       SW=720, SH=464, SETBUF=TM+0x200000, CW=680, CH=464, TOOLSBUF=PAD+0x100000,
       SHOT1=0x6000000, SHOT2=0x6400000 };
enum { TIME,PRESENT,POINTER,KEY,EVENT,POST,COMMIT,QUERY,WAIT,EXIT,CONTROL,LAUNCH,REQUEST,RECOVER,
       FSSTAT,FSTABLE,FSREAD,FSWRITE,FSMKDIR,FSDELETE,FSRENAME,SETMODE,CLOCK,POWEROP,CONFIG,CLIP };
typedef struct { unsigned cmd,pin,autoLock,theme; } Config;
typedef struct { unsigned op,len,index,count; char text[512]; } Clip;
enum { PAUSE=1,RESUME,STOP,START };
#define ACTION(pid,op) (((pid)<<8)|(op))
enum { CLICK=0x80000000u };
typedef struct { unsigned x,y,w,h; } Rect;
typedef struct {
    unsigned alive,paused,runs,cpu,privateKB,updates,instance,caps;
} Process;
typedef struct {
    Process proc[7];
    unsigned recoveries,lastRecovery,failed,late,idleCPU,idleRuns;
    unsigned cpu,frames,blits,sectors,checks,absolute,events,uptime;
    unsigned gpuVendor,gpuDevice,gpuVramKB,gpuAccel,gpuResize,screenW,screenH;
    unsigned memTotalKB;
    char gpuName[24];
} Stats;
typedef struct {
    unsigned year,month,day,hour,minute,second,weekday;
} Clock;
typedef struct {char model[41],serial[21];u32 sectors,cyls,heads,type;} DiskInfo;
// StatFS on-disk inode (48 bytes). Directories store children by parent link.
typedef struct {
    char name[28];
    u32 size,first,blocks;
    u16 parent,magic;
    u8 type,pad[3];
} Inode;
#define INODE_MAGIC 0x494e
// Partition volume as reported to applications.
typedef struct {
    char model[41],serial[21];
    u32 sectorSize,sectors,partStart,partSectors,fsSectors,dataSectors,freeSectors,inodes,usedInodes,mounted;
} Volume;
typedef struct {
    char name[28];
    u32 size,first,inode;
    u16 parent;
    u8 type,used;
} FsEntry;
enum { FS_DIR=2, FS_FILE=1 };
typedef struct {
    u32 vol,inode,parent,size,count;
    int result;
    u8 type;u8 pad[3];
    char name[28];
    char path[64];
    char data[4096];
    Volume volume;
    FsEntry entries[256];
} FsReq;
typedef struct {char name[24];u32 lba,bytes;} File;
#ifdef USER
static inline unsigned call(unsigned op, unsigned arg){
    asm volatile("int $48" : "+a"(op) : "b"(arg) : "memory","cc");
    return op;
}
#endif
