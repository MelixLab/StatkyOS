#pragma once
#include "../abi.h"
// Drivers are PE32+ for x86-64 while the kernel uses the System V ABI, so every
// cross-boundary function is declared sysv_abi.
#define SYSV __attribute__((sysv_abi))
typedef struct {
    u32 base; void (SYSV *paint)(const u32 *,Rect *);
    u32 vendor,device,vramKB,accel,wc; const char *name;
    unsigned width,height,stride; int (SYSV *setmode)(unsigned,unsigned);
    // Live GPU usage reported to the task manager (raw counters; the kernel
    // turns them into percentages and memory figures).
    unsigned gpu3d,copyPct,vramUsedKB,sharedTotalKB,sharedUsedKB,commands;
    unsigned rawPixels,rawCopyPixels,rawCommands;
    void *(SYSV *map)(u32 phys); // map a physical MMIO page into a kernel window
} Display;
typedef struct {void (SYSV *irq)(void); unsigned (SYSV *pointer)(void); int (SYSV *key)(void); int (SYSV *wheel)(void); unsigned absolute; unsigned width,height;} Input;
typedef struct {
    unsigned present,link,speed,rx,tx;
    u8 mac[6];
    char name[24];
    int (SYSV *ntp)(unsigned *utc);
} Net;
extern Display video;
extern Input input;
extern Net net;
extern unsigned ticks,sectors,mem_total_kb,loaded_kb,loaded_pe32;
void mem_init(void);
unsigned payload_base(void);
void serial_init(void);
void logline(const char *);
void panic(const char *) __attribute__((noreturn));
void devices_init(void);
void irq(unsigned);
void read_rtc(Clock *c);
u32 load_pe(const char *,u32,u32,u32,u64 *);
void fs_init(void);
int ata_identify(int,DiskInfo *);
int fs_stat(int,Volume *);
int fs_table(int,u32,FsReq *);
int fs_lookup(int,const char *,u32 *);
int fs_read(int,u32,void *,u32);
u32 fs_size(int,u32);
int fs_write(int,u32,const void *,u32);
int fs_create(int,u32,const char *,u8);
int fs_delete(int,u32);
int fs_rename(int,u32,const char *);
int fs_move(int,u32,u32,const char *);
int fs_read_image(int,const char *,void **);
int fs_read_at(int,u32,u32,u8 *,u32);
u32 fs_dir_bytes(int,const char *);

void fatal(const char*, unsigned,unsigned,unsigned,unsigned,unsigned) __attribute__((noreturn));
