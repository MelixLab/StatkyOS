#pragma once
#include "../abi.h"
// SKD drivers use the same x86-64 System V convention as the kernel.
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
    unsigned caps3d;             // bit0 SVGA_CAP_3D, bit1 SVGA_CAP_GBOBJECTS
    void (SYSV *panic_begin)(void); // switch display to a path panic can draw to
    void (SYSV *panic_flush)(void); // push the panic screen to the display
    unsigned pciSlot; // bus 0, device << 3 | function
    unsigned maxWidth, maxHeight; // supported mode ceiling reported to Settings
    void (SYSV *flush)(unsigned,unsigned,unsigned,unsigned); // flush a rect written directly to the framebuffer
    void (SYSV *bootFlush)(unsigned,unsigned,unsigned,unsigned); // boot splash flush via identity-mapped SVGA FIFO
    u32 fifoPhys; // SVGA FIFO physical page, mapped supervisor-only in every task
} Display;
typedef struct {void (SYSV *irq)(void); unsigned (SYSV *pointer)(void); int (SYSV *key)(void); int (SYSV *wheel)(void); unsigned absolute; unsigned width,height;} Input;
typedef struct {
    unsigned present,link,speed,rx,tx;
    u8 mac[6];
    char name[24];
    int (SYSV *ntp)(unsigned *utc);
    // Raw Ethernet frame I/O for the user-mode network stack (NetSvc). send()
    // queues one frame; recv() is non-blocking and returns the frame length or 0.
    int (SYSV *send)(const u8 *frame, unsigned len);
    int (SYSV *recv)(u8 *frame, unsigned cap);
    u32 mmio; // MMIO BAR physical base (e1000), 0 when port I/O is used
    int (SYSV *dns)(const char *name, unsigned *ip); // resolve IPv4 via the gateway DNS
} Net;
extern Display video;
extern Input input;
extern Net net;
extern unsigned ticks,sectors,mem_total_kb,loaded_kb,loaded_pe32,loaded_x64;
void mem_init(void);
unsigned payload_base(void);
void serial_init(void);
void logline(const char *);
void panic(const char *) __attribute__((noreturn));
void devices_init(void);
void irq(unsigned);
void read_rtc(Clock *c);
u32 load_volume(unsigned,const char *,u32,u32,u32,u64 *);
void drop_temp(unsigned);
int temp_io(unsigned,unsigned,FsReq *);
int store_stage(unsigned,u32,u32,unsigned);
int store_publish(unsigned,u32,u32,const char *);
int fs_image_path(unsigned,u32,char *,char *);
u32 load_module(const char *,u32,u32,u32,u64 *);
void fs_init(void);
void fs_disks(DiskList *out);
int ata_identify(int,DiskInfo *);
int fs_stat(int,Volume *);
int fs_table(int,u32,FsReq *);
int fs_lookup(int,const char *,u32 *);
int fs_read(int,u32,void *,u32);
int fs_deb_key(unsigned,u32 *,u32 *,u32 *);
u32 fs_size(int,u32);
int fs_write(int,u32,const void *,u32);
int fs_write_at(int,u32,u32,const void *,u32);
int fs_create(int,u32,const char *,u8,unsigned);
int fs_delete(int,u32);
int fs_rename(int,u32,const char *);
int fs_move(int,u32,u32,const char *);
int fs_perm(int,u32,unsigned,unsigned,unsigned);
int fs_attr(int,u32,FsReq *);
int fs_chmod(int,u32,unsigned);
int fs_takeover(int,u32,unsigned);
int fs_read_image(int,const char *,void **);
int fs_read_at(int,u32,u32,u8 *,u32);
// Extent transfer in one ATA command batch (<=255 sectors each). Used by the
// temp-file path so sequential I/O is not limited by per-command overhead.
int vol_read_many(int,u32,void *,u32);
int vol_write_many(int,u32,const void *,u32);
u32 fs_dir_bytes(int,const char *);
int fs_parent(int,u32,u32 *);
int fs_in_subtree(int,u32,u32);
int fs_lookup_child(int,u32,const char *,u32 *);
int fs_delete_tree(int,const char *);
// Package store (kernel/pkg.c). Slot is the fixed task slot of a package
// (12..14); returns the package index or -1.
int pkg_count(void);
int pkg_scan(void);
int pkg_has(const char *id);
const char *pkg_id(int);
const char *pkg_main(int);
int pkg_slot_index(unsigned slot);
int pkg_load(int idx);                 // 1 when /Apps/<id> exists on disk
unsigned pkg_perms(int idx);           // approved permissions
int pkg_path_allowed(int pid,int vol,int inode);
int pkg_list_allowed(int pid,int vol,u32 parent);
int store_copy(u32,u32,u32,const char *,u32,unsigned,const u8 *);
int pkg_install(const char *path,unsigned grant,int *outIdx);
int pkg_uninstall(int idx);
int pkg_set_perms(int idx,unsigned grant);
int pkg_list(int idx,PkgReq *out);
int pkg_read(int idx,const char *name,char *buf,int max);
int pkg_manifest(int idx,char *buf,int max);
// Inspect a .pkg file on disk without installing (fills id/name/version/main/perms).
int pkg_inspect(const char *path,PkgReq *out);

void fatal(const char*, unsigned,unsigned,unsigned,unsigned,unsigned) __attribute__((noreturn));

extern unsigned gpu_mmio,gpu_ready,gpu_frames,gpu_triangles;
void gpu_init(void);
int gpu_draw(const Scene3D *scene,u32 *out);
int gpu_comp(const GpuComp *g);
int gpu_comp_ready(void);

extern char gpu_model[65];
void hw_init(Stats *s);
extern unsigned gpu_draw_time,gpu_copy_time,gpu_slot;
u32 clock_now(void);
