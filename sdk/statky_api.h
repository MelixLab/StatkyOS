/*
 * Statky SDK 1.0 — public API for the system dynamic library statky.slib.
 *
 * Applications never link the implementation. The kernel maps the single
 * shared library (read-only code/rodata at 0x05000000, writable data at
 * 0x05100000) into every process; the exported function table lives at a
 * fixed address (SK_API_ADDR) exactly like an import/export table in a
 * Windows PE. Calling stk_* therefore requires loading one library only.
 */
#ifndef STATKY_SDK_API_H
#define STATKY_SDK_API_H
#ifndef STATKY_TYPES
#define STATKY_TYPES
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
#endif

#ifndef STATKY_LIB_BUILD
void *memcpy(void *d,const void *s,unsigned n);
void *memset(void *d,int c,unsigned n);
void *memmove(void *d,const void *s,unsigned n);
#endif

#define SK_API_ADDR   0x05000100u
#define SK_LIB_BASE   0x05000000u
#define SK_LIB_PHYS   0x0D000000u
#define SK_LIB_SIZE   0x00200000u
#define SK_LIB_MAGIC0 0x494c4b53u /* "SKLI" */
#define SK_LIB_MAGIC1 0x00003142u /* "B1"   */
#define SK_API_MAGIC  0x41504b53u /* "SKPA" */

typedef struct {
    u32 magic0, magic1, version, headerSize;
    u32 apiOffset, apiSize, dataOffset, textLimit;
    u32 totalSize, flags, reserved[6];
} SkLibHeader;

/* Design model shared by Studio, the runtime player and host compiler. */
#define SK_MAX_WIDGETS 32
#define SK_TEXT_MAX    48
enum {
    SK_W_LABEL=0, SK_W_BUTTON, SK_W_INPUT, SK_W_CHECK, SK_W_SLIDER,
    SK_W_PROGRESS, SK_W_LIST, SK_W_GROUP, SK_W_PANEL, SK_W_TYPES
};
enum { SK_ACT_NONE=0, SK_ACT_MESSAGE, SK_ACT_INCREMENT, SK_ACT_TOGGLE, SK_ACT_CLOSE };
enum { SK_WF_PRIMARY=1, SK_WF_CHECKED=2 };
enum { SK_EV_CLICK=1, SK_EV_CHANGE=2, SK_EV_KEY=3 };
#ifndef STATKY_EVENTS
#define STATKY_EVENTS
enum { CLICK=0x80000000u, RIGHT=0x02000000u, WHEEL=0x08000000u, WHEEL_UP=0x04000000u,
       XSLOT=0x01000000u, RESIZED=0x20000000u };
#endif

typedef struct {
    u32 id, type;
    int x, y, w, h;
    char text[SK_TEXT_MAX];
    u32 color;
    int value, minv, maxv;
    u32 action;
    u32 flags;
} SkWidget;

typedef struct {
    u32 magic, version, width, height;
    char title[40];
    u32 bg, count, selected, pad;
    SkWidget w[SK_MAX_WIDGETS];
} SkDesign;

#define SK_DESIGN_MAGIC 0x44534b53u /* "SKSD" */
#define SK_BUNDLE_MAGIC 0x42534b53u /* "SKSB" */
typedef struct {
    u32 magic, version, size;
    SkDesign design;
    /* Application manifest chosen in Studio. */
    u32 icon;        /* built-in icon id 0..23 */
    u32 admin;       /* 1 = require administrator consent (UAC) */
    u32 manifest;    /* manifest version, currently 1 */
    u32 reserved[9];
} SkBundle;

/* Events delivered to an optional native event handler. */
typedef void (*SkEventCb)(SkDesign *d, u32 id, u32 event, void *user);

typedef struct SkApi {
    u32 magic, version, size;
    /* --- application/window lifecycle --- */
    int  (*run)(SkDesign *d, SkEventCb cb, void *user);
    int  (*window)(const char *title, int w, int h, u32 icon);
    void (*commit)(void);
    void (*exit_app)(void);
    unsigned (*event_pop)(void);
    void (*wait)(unsigned ticks);
    int  (*pointer)(int *x, int *y, int *down);
    /* --- 2D drawing / Statky Design language --- */
    void (*fill)(int x,int y,int w,int h,int r,u32 color);
    void (*border)(int x,int y,int w,int h,int r,u32 fill,u32 line);
    void (*glass)(int x,int y,int w,int h,int r,u32 line);
    int  (*text)(int x,int y,const char *s,u32 color,int size);
    int  (*text_w)(const char *s,int size);
    void (*button_ui)(int x,int y,int w,int h,const char *s,int size,int primary,int hover,int disabled);
    void (*input_ui)(int x,int y,int w,int h,const char *s,int focus,const char *placeholder);
    void (*icon_draw)(int x,int y,int id,int size,u32 color);
    u32  (*mixc)(u32 a,u32 b,unsigned t);
    /* --- widgets/designer synchronization --- */
    void (*draw_widget)(const SkWidget *w,int x,int y,int ww,int hh,int hot,int active);
    int  (*hit_widget)(SkDesign *d,int x,int y);
    int  (*add_widget)(SkDesign *d,u32 type,int x,int y,const char *text);
    void (*delete_widget)(SkDesign *d,int index);
    /* --- system services (all native syscalls via raw bridge) --- */
    u32  (*syscall)(unsigned op,u32 arg);
    int  (*dialog)(const char *title,const char *text,unsigned kind);
    int  (*print)(const char *s);
    int  (*println)(const char *s);
    u32  (*ticks)(void);
    int  (*fs_read)(const char *path,void *buf,u32 max,u32 *out_len);
    int  (*fs_write)(const char *path,const void *data,u32 len);
    int  (*fs_exists)(const char *path);
    int  (*spawn)(const char *path,const char *args);
} SkApi;

static inline const SkApi *stk_api(void){
    const SkApi *a=(const SkApi*)SK_API_ADDR;
    return (a && a->magic==SK_API_MAGIC) ? a : 0;
}
static inline int stk_run(SkDesign *d, SkEventCb cb, void *user){return stk_api()->run(d,cb,user);}
static inline int stk_window(const char *t,int w,int h,u32 i){return stk_api()->window(t,w,h,i);}
static inline void stk_commit(void){stk_api()->commit();}
static inline void stk_exit(void){stk_api()->exit_app();}
static inline unsigned stk_event_pop(void){return stk_api()->event_pop();}
static inline void stk_wait(unsigned t){stk_api()->wait(t);}
static inline int stk_pointer(int *x,int *y,int *down){return stk_api()->pointer(x,y,down);}
static inline void stk_fill(int x,int y,int w,int h,int r,u32 c){stk_api()->fill(x,y,w,h,r,c);}
static inline void stk_border(int x,int y,int w,int h,int r,u32 f,u32 b){stk_api()->border(x,y,w,h,r,f,b);}
static inline void stk_glass(int x,int y,int w,int h,int r,u32 b){stk_api()->glass(x,y,w,h,r,b);}
static inline int stk_text(int x,int y,const char *s,u32 c,int z){return stk_api()->text(x,y,s,c,z);}
static inline int stk_text_w(const char *s,int z){return stk_api()->text_w(s,z);}
static inline void stk_button(int x,int y,int w,int h,const char *s,int z,int p,int hv,int dis){stk_api()->button_ui(x,y,w,h,s,z,p,hv,dis);}
static inline void stk_input(int x,int y,int w,int h,const char *s,int f,const char *ph){stk_api()->input_ui(x,y,w,h,s,f,ph);}
static inline void stk_icon(int x,int y,int id,int size,u32 c){stk_api()->icon_draw(x,y,id,size,c);}
static inline u32 stk_mix(u32 a,u32 b,unsigned t){return stk_api()->mixc(a,b,t);}
static inline void stk_draw_widget(const SkWidget *w,int x,int y,int ww,int hh,int hot,int active){stk_api()->draw_widget(w,x,y,ww,hh,hot,active);}
static inline int stk_hit_widget(SkDesign *d,int x,int y){return stk_api()->hit_widget(d,x,y);}
static inline int stk_add_widget(SkDesign *d,u32 t,int x,int y,const char *s){return stk_api()->add_widget(d,t,x,y,s);}
static inline void stk_delete_widget(SkDesign *d,int i){stk_api()->delete_widget(d,i);}
static inline u32 stk_syscall(unsigned op,u32 arg){return stk_api()->syscall(op,arg);}
static inline int stk_dialog(const char *t,const char *s,unsigned k){return stk_api()->dialog(t,s,k);}
static inline int stk_print(const char *s){return stk_api()->print(s);}
static inline int stk_println(const char *s){return stk_api()->println(s);}
static inline u32 stk_ticks(void){return stk_api()->ticks();}
static inline int stk_fs_read(const char *p,void *b,u32 m,u32 *l){return stk_api()->fs_read(p,b,m,l);}
static inline int stk_fs_write(const char *p,const void *d,u32 n){return stk_api()->fs_write(p,d,n);}
static inline int stk_fs_exists(const char *p){return stk_api()->fs_exists(p);}
static inline int stk_spawn(const char *p,const char *a){return stk_api()->spawn(p,a);}
#endif
