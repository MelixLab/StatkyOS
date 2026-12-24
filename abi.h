#pragma once
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
enum { WIDTH=1152, HEIGHT=720, BASE=0x4000000, SIZE=0x400000,
       CANVAS=BASE+SIZE, BACK=CANVAS+SIZE, TM=BACK+SIZE, PAD=TM+SIZE,
       TW=844, TH=464, ATLAS=PAD+SIZE, FW=842,FH=462, NW=524, NH=362,
       SW=720, SH=464, SETBUF=TM+0x200000, CW=680, CH=464, TOOLSBUF=PAD+0x100000,
       SHOT1=0x6000000, SHOT2=0x6400000 };
enum { TIME,PRESENT,POINTER,KEY,EVENT,POST,COMMIT,QUERY,WAIT,EXIT,CONTROL,LIST,STORE,LAUNCH,REQUEST,RECOVER,SETMODE,CLOCK,POWEROP };
enum { PAUSE=1,RESUME,STOP,START };
#define ACTION(pid,op) (((pid)<<8)|(op))
enum { CLICK=0x80000000u };
typedef struct { unsigned x,y,w,h; } Rect;
typedef struct {
    unsigned alive,paused,runs,cpu,privateKB,updates,instance;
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
typedef struct {char name[24];u32 lba,bytes;} File;
typedef struct {char name[24],text[476];u16 parent,folder;u32 slot,tag;} Document;
typedef struct {File files[16];Document docs[128];unsigned writable;} Catalog;
#ifdef USER
static inline unsigned call(unsigned op, unsigned arg){
    asm volatile("int $48" : "+a"(op) : "b"(arg) : "memory","cc");
    return op;
}
#endif

