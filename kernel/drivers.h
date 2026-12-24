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
int catalog(Catalog *);
int save_document(const Document *);

void fatal(const char*, unsigned,unsigned,unsigned,unsigned,unsigned) __attribute__((noreturn));
