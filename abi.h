#pragma once
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef long long s64;
enum { WIDTH=1152, HEIGHT=720, BASE=0x4000000, SIZE=0x400000,
       CANVAS=BASE+SIZE, BACK=CANVAS+SIZE, TM=BACK+SIZE, PAD=TM+SIZE,
       TW=844, TH=464, ATLAS=PAD+SIZE, FW=842,FH=462, NW=524, NH=362,
       SW=720, SH=464, SETBUF=TM+0x200000, CW=680, CH=464, TOOLSBUF=PAD+0x100000,
                       VW=700, VH=440, VIEWBUF=ATLAS+0x180000,
       SHOT1=0x6000000, SHOT2=0x6400000 };
enum { TIME,PRESENT,POINTER,KEY,EVENT,POST,COMMIT,QUERY,WAIT,EXIT,CONTROL,LIST,STORE,LAUNCH,REQUEST,RECOVER,SETMODE,CLOCK,POWEROP,
       FSSTAT,FSTABLE,FSREAD,FSWRITE,FSMKDIR,FSDELETE,FSRENAME,STYLE,DECIDE,
       REGISTER,REGQUERY,OPENFILE,GETOPEN,REGSET,WINMOVE };
// Per-window chrome style requested by an application. The system border is
// the default; BORDERLESS asks the compositor to draw no frame at all.
enum { STYLE_NONE=0, STYLE_FUSED=1, STYLE_BORDERLESS=2 }; // FUSED: title bar takes the app colour and draws no bottom rule
typedef struct {
    unsigned flags,color;
} WinStyle;
// Window manager layout reported by the compositor (Dwm) to the kernel.
// A restarted compositor reads it back from Stats and restores every window.
typedef struct {
    unsigned x[10],y[10],visible[10],focus,theme,init;
} WmState;
enum { PAUSE=1,RESUME,STOP,START };
#define ACTION(pid,op) (((pid)<<8)|(op))
enum { CLICK=0x80000000u, RIGHT=0x02000000u };
// File association registry entry: extension -> application pid.
typedef struct { char ext[8]; unsigned app,mask,chosen; int result; } RegReq;
// Pending "open with" request handed to the chosen application.
typedef struct { unsigned vol,inode,app; int result; char name[28]; } OpenReq;
typedef struct { unsigned x,y,w,h; } Rect;
typedef struct {
    unsigned alive,paused,runs,cpu,privateKB,updates,instance,compat;
} Process;
typedef struct {
    Process proc[10];
    unsigned recoveries,lastRecovery,failed,late,ask,idleCPU,idleRuns;
    unsigned cpu,frames,blits,sectors,checks,absolute,events,uptime;
    unsigned gpuVendor,gpuDevice,gpuVramKB,gpuAccel,gpuResize,screenW,screenH;
    unsigned gpu3d,gpuCopy,gpuVramUsedKB,gpuSharedTotalKB,gpuSharedUsedKB,gpuCmds;
    unsigned memTotalKB,memUsedKB;
    unsigned disk0Total,disk0Free,disk1Total,disk1Free;
    unsigned appsBytes,driversBytes,systemBytes;
    unsigned styleFlags[8],styleColor[8];
    char gpuName[24];
    // Network adapter status reported to the desktop (0 = no adapter).
    unsigned netPresent,netLink,netSpeed,netRx,netTx;
    char netName[24];
    // Current local Unix time from the internet clock (0 = not synced yet).
    unsigned netTime,netTimeOk;
    // Window manager state kept by the kernel so a restarted compositor
    // can restore every application window.
    WmState wm;
    unsigned focusApp,theme;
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
// StatFS volume as reported to applications.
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
#ifdef USER
static inline unsigned call(unsigned op, unsigned arg){
    asm volatile("int $48" : "+a"(op) : "b"(arg) : "memory","cc");
    return op;
}
#endif

