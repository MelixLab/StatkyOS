#pragma once
#include "../abi.h"
typedef struct {
    u32 base; void (*paint)(const u32 *,Rect *);
    u32 vendor,device,vramKB,accel,wc; const char *name;
    unsigned width,height,stride; int (*setmode)(unsigned,unsigned);
} Display;
typedef struct {void (*irq)(void); unsigned (*pointer)(void); int (*key)(void); unsigned absolute; unsigned width,height;} Input;
extern Display video;
extern Input input;
extern unsigned ticks,sectors,mem_total_kb;
void mem_init(void);
unsigned payload_base(void);
void serial_init(void);
void logline(const char *);
void panic(const char *) __attribute__((noreturn));
void devices_init(void);
void irq(unsigned);
void mount(void);
void read_rtc(Clock *c);
u32 load_pe(const char *,u32,u32,u32,u32 *);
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
int fs_read_image(int,const char *,void **);

void fatal(const char*, unsigned,unsigned,unsigned,unsigned,unsigned) __attribute__((noreturn));
