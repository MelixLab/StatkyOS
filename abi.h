#pragma once
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef long long s64;
// Logical CPU table exposed to Pulse and the scheduler.
enum { SMP_MAX=8 };
enum { WIDTH=1152, HEIGHT=720, BASE=0x4000000, SIZE=0x400000,
       CANVAS=BASE+SIZE, BACK=CANVAS+SIZE, TM=BACK+SIZE, PAD=TM+SIZE,
       TW=844, TH=464, ATLAS=PAD+SIZE, FW=842,FH=462, NW=524, NH=362,
       SW=720, SH=464, SETBUF=TM+0x200000, CW=680, CH=464, TOOLSBUF=PAD+0x200000,
                       VW=700, VH=440, VIEWBUF=ATLAS+0x200000,
       SHOT1=0x6000000, SHOT2=0x6400000, UNDERLAY=0x7400000, GPUSTAGE=0x6800000, TERMBUF=0x5800000,
       FRAMEBUF=0x9c00000 };
enum { TIME,PRESENT,POINTER,KEY,EVENT,POST,COMMIT,QUERY_V1,WAIT,EXIT,CONTROL,LIST,STORE,LAUNCH,REQUEST,RECOVER,SETMODE,CLOCK,POWEROP,
       FSSTAT,FSTABLE,FSREAD,FSWRITE,FSMKDIR,FSDELETE,FSRENAME,STYLE,DECIDE,
       REGISTER,REGQUERY,OPENFILE,GETOPEN,REGSET,WINMOVE,WHEELDELTA,LOADERACK,
         TERMSUBMIT,TERMGET,TERMPUT,TERMREAD,TERMDONE,
                   PKGLIST,PKGREAD,PKGINSPECT,PKGINSTALL,PKGUNINSTALL,PKGPERMS,
                                                                               DIALOG,MSGNEXT,MSGACK,SPAWN,CREATEWINDOW,APPINFO_V1,TEMP_CREATE,QUERY,APPINFO,POST_EVENT,DRAW3D,
                   FILEDLGOPEN,FILEDLGREQ,FILEDLGREPLY,FILEDLGRESULT,
                   NETINFO,NETTX,NETRX,NETREQ,NETPOLL,NETREPLY,NETSETTIME,PRIVSET,PRIVQUERY,
                   AUTH,WHOAMI,USERS,USERADD,USERDEL,PASSWD,
                   FSATTR,FSCHMOD,FSTAKEOVER,
                   PRESENT_CURSOR,SPAWN_ARGS,CONSOLE_READ,DISK_LIST,CURSORMAP,CURSORQUERY,
                   WINSIZE_SET,WINSIZE_GET,SURFSIZE_GET,WIN32CALL,STORE_ACTION,APP_ART,
                   SIGQUERY,UACASK,UACQUERY,UACRESP,PRIVREQUEST,SIGVIEW,SIGVIEWGET,CONSOLE_WRITE,GPU_COMP };
// ---- Code signatures and UAC-style consent ---------------------------------
#define SIG_MAX 4
enum { SIGSTATUS_NONE=0, SIGSTATUS_TRUSTED=1, SIGSTATUS_UNKNOWN=2, SIGSTATUS_INVALID=3 };
enum { SIGALG_RSA2048_SHA256=1 };
typedef struct {
    unsigned algorithm,status,signedTime,flags;
    unsigned char serial[16];
    unsigned char thumb[16];
    char signer[64],issuer[64];
    unsigned timestampTime,timestampOk;
} SignatureEntry;
typedef struct {
    unsigned vol,inode;             // input file identity
    int result;                     // 0 ok, <0 filesystem / permission error
    unsigned hasManifest,requiredPriv,count,overall,coreSize,unsignedManifest;
    SignatureEntry sig[SIG_MAX];
} SigQuery;
typedef struct {
    unsigned active,slot,requiredPriv,signStatus,algorithm;
    unsigned signedTime,timestampTime,timestampOk,hasManifest,keepAlive;
    char name[28];
    char signer[64],issuer[64];
} UacRequest;
typedef struct { unsigned slot,allow; } UacDecision;
typedef struct { unsigned vol,inode,sigIndex,kind; } SigViewReq;
typedef struct { SigViewReq req; SigQuery query; } SigViewInfo;
enum { SIGVIEW_DETAIL=0, SIGVIEW_CERT=1 };
typedef struct {
    char title[64],summary[128],version[24];
    u16 pixels[32*32]; // straight-alpha ARGB4444
    u32 hasIcon,magic;
} AppArt;
typedef struct {u32 vol,inode,instance;AppArt art;} ArtQuery;
#define ART_MAGIC 0x31545241u
#define ART_DYNAMIC 0x80000000u
// Floating shell islands shared by Desktop.stx (paints BACK) and Prism.stx
// (composites icons and hover feedback on top of BACK).
#define DOCK_BOTTOM 14
#define DOCK_H 56
#define STATUS_W 228
#define STATUS_H 56
enum { STORE_SOURCE, STORE_INSTALLED, STORE_ADD, STORE_REMOVE, STORE_RUN, STORE_SEND, STORE_RECEIVE, STORE_DOWNLOAD, STORE_STAGE, STORE_PUBLISH, STORE_OPEN, STORE_READ, STORE_DATA, STORE_LIST };
// Pointer roles follow the Windows 17-slot cursor scheme.
enum { CF_ARROW=0, CF_HELP, CF_WORKING, CF_BUSY, CF_TEXT, CF_UNAVAIL,
       CF_VERT, CF_HORZ, CF_DGN1, CF_DGN2, CF_MOVE, CF_LINK, CF_CROSS,
       CF_HAND, CF_ALT, CF_LOC, CF_PERSON, CF_ROLES };
// Per-window cursor hit map. An application publishes its own client-space
// zones; the compositor turns screen coordinates into client coordinates and
// asks the kernel which role should be drawn. `override` is 0 for none or
// role+1 for a global busy/working state that wins over every zone.  Later
// zones take priority over earlier ones.
#define CURSOR_ZONE_MAX 64
typedef struct { int x,y,w,h; unsigned role; } CursorZone;
typedef struct { unsigned count,override; CursorZone zone[CURSOR_ZONE_MAX]; } CursorMap;
typedef struct { unsigned slot,x,y; int role; } CursorQuery;
// ---- 文件浏览对话框（进程间服务） ------------------------------------------
// 文件管理器 Atlas（slot 3）自己实现浏览窗口；其它进程不重写一套，而是通过
// 内核邮箱请求一次会话：
//   FILEDLGOPEN   调用方发起：mode(ANY/PKG) + 起始卷；内核记录 owner 并把
//                 Atlas 它的子窗口打开（stat.dlgOwner 使调用方窗口模态化）
//   FILEDLGREQ    Atlas 取请求，返回 1 表示有一份待处理（填 FileDlg）
//   FILEDLGREPLY  Atlas 回复：path 为选中路径，空字符串 = 用户取消
//   FILEDLGRESULT 调用方轮询：state 0 等待 / 1 已选 / 2 取消
enum { FILEDLG_IDLE=0, FILEDLG_WAIT=1, FILEDLG_CHOSEN=2, FILEDLG_CANCELLED=3 };
#define FILEDLG_ANY 0
#define FILEDLG_PKG 1
typedef struct {
    unsigned mode,vol;      // FILEDLGOPEN: 筛选类型 + 起始卷
    unsigned owner;         // 内核填写：发起进程
    int state;              // 见 FILEDLG_* 常量
    char path[64];          // 结果路径（"D:/dir/name"）
} FileDlg;
// DIALOG copies an asynchronous request. Only Dwm can fetch/acknowledge it.
enum { MSG_INFO, MSG_ERROR };
typedef struct { unsigned kind; char title[64],text[256]; } MessageBox;
typedef struct { unsigned seq,owner; MessageBox box; } MessageEvent;
// ---- Package system (Statky .pkg, similar to an APK / MSIX) --------------
// A .pkg file is one container: manifest text + payload files. Installing a
// package always places it in the fixed system directory /Apps/<id>, and its
// private data lives in /Data/<id> (Android-style app data). The manifest
// declares which permissions the program asks for; the installer records what
// the user granted, and the kernel enforces the grant on every syscall the
// package process makes.
#define PKG_MAGIC "STATPKG1"
#define PKG_MANIFEST_MAX (23*1024)
#define PKG_FILE_MAX (512*1024)
// Layout constants. Installed packages live in /Apps/<id> on the system
// volume, their private data in /Data/<id>. Package processes own a fixed
// task slot (12, 13); the store app Package.stx owns slot 11. A package
// draws at PKGSURF, which is the upper 2 MiB of its own task slab; the
// compositor reads those pages through PACKBUF / PKGBUF0 / PKGBUF1.
#define PKG_MAX 2
// Each task has one bit in the recovery masks. V1 callers still receive 16 entries.
#define TASK_SLOTS 64
#define LEGACY_SLOTS 16
#define G3W 320
#define G3H 192
#define G3MAX 1536
// Homogeneous clip coordinates in signed 16.16, packed RGBA vertex color.
typedef struct { int x,y,z,w; unsigned rgba; } Vertex3D;
typedef struct { unsigned count,dest; Vertex3D vertices[G3MAX]; } Scene3D;
// Prism / VirGL hybrid compositor request. All geometry is in screen pixels.
// The driver renders one rounded, shadowed and (optionally) scaled window
// quad into the GPU 3D scratch surface, then reads the frame back so Prism can
// present it through the boot scanout adapter. alpha/shadow are 0..256.
typedef struct {
    int sw,sh;                    // current desktop dimensions
    int x0,y0,ow,oh;              // clipped output rectangle in screen pixels
    int wx,wy,ww,wh;              // window rectangle (pixels, may differ from src when animating)
    int srcW,srcH;                // source window region inside the 1280x800 frame texture
    int radius,shadowR,shadowY;   // rounded corner and soft shadow parameters
    int shadow,alpha;             // 0..256
    unsigned borderColor;         // 0x00RRGGBB border ink
    int borderAlpha;              // 0..256
    unsigned flags;               // bit0: source texture unchanged, skip upload
} GpuComp;
typedef struct { unsigned slot,instance,event; } PostedEvent;
#define PKG_SLOTS TASK_SLOTS
#define PACK_SLOT 11
#define PKG_SLOT0 12
#define APP_FIRST (PKG_SLOT0+PKG_MAX)
#define APPBUF(i) (0x7800000u+((i)-APP_FIRST)*0x200000u)
// Privilege levels: normal user < administrator < system (SELinux / Windows
// style). A process never changes its own level; only SYSTEM may assign
// levels, and an administrator cannot promote itself to SYSTEM.
enum { PRIV_USER=0, PRIV_ADMIN=1, PRIV_SYSTEM=2 };
// Service registry entry reported to the task manager. Every kernel driver is
// a driver service; system processes host process services.
enum { SVC_DRIVER=1, SVC_PROCESS=2 };
#define SVC_MAX 16
typedef struct {
    char name[24],id[16];
    unsigned kind,slot,autoStart,critical,running;
} ServiceInfo;
// Network service (user-mode 网络服务). The service host runs in the first
// standalone slot; applications reach the Internet only through this service.
#define SVC_SLOT APP_FIRST
// StatkyOS WebDeck browser host: reserved slot next to the network service.
#define BROWSER_SLOT (SVC_SLOT+1)
enum { NET_OP_TIME=1, NET_OP_PING=2, NET_OP_SEND=3, NET_OP_RECV=4, NET_OP_DNS=5, NET_OP_HTTP=6 };
// Network request / reply. For NET_OP_HTTP, text = host, path = request path,
// port = TCP port (0 means 80); the kernel stages the response body via the
// buf/len/cap fields, while value carries the HTTP status code.
typedef struct {
    unsigned op,ip,result,value;
    unsigned port,len,cap,buf;
    char text[128];
    char path[160];
} NetReq;
typedef struct { unsigned present,link,speed,timeOk,localTime,ip,gw; u8 mac[6]; } NetInfo;
#define APP_MAX_H 600
#define X11_MAX_H 600
typedef struct { unsigned w,h,icon; char title[40]; } WindowSpec;
typedef struct { unsigned instance; char name[28]; WindowSpec window; } AppInfo;
typedef struct { AppInfo slot[TASK_SLOTS]; } AppList;
typedef struct { unsigned vol,inode; } SpawnReq;
typedef struct { SpawnReq file; char args[160]; } SpawnArgs;
typedef struct { char text[512]; } ConsoleChunk;
static inline int home_path(const char *p){
    return p[0]=='/' && p[1]=='h' && p[2]=='o' && p[3]=='m' && p[4]=='e' && (!p[5] || p[5]=='/');
}
#define IDE_SLOTS 4
#define DISK_MAX 16
typedef struct { unsigned slot,mib,mounted; char model[44]; } DiskEntry;
typedef struct { unsigned count; DiskEntry entries[DISK_MAX]; } DiskList;
static inline const char *volume_prefix(int v){
    return v==1?"/home":v==2?"/disk2":v==3?"/disk3":"";
}
static inline int data_slot(const char *p){
    if(home_path(p))return 1;
    if(p[0]=='/' && p[1]=='d' && p[2]=='i' && p[3]=='s' && p[4]=='k'
       && (p[5]=='2'||p[5]=='3') && (!p[6]||p[6]=='/'))return p[5]-'0';
    return 0;
}
#define PKGW 640
#define PKGH 420
// 文件浏览对话框：由文件管理器在独立进程中开一个窗口绘制（不占用它自己的
// 主窗口）。内核在 FILEDLGOPEN 时启动一个新的 Atlas 进程，那个进程通过
// create_window() 拿到自己的窗口，用完就退出。
#define DLGW 720
#define DLGH 460
#define PACKW 720
#define PACKH 464
// 64-bit app images exceed 2 MiB, so the window surface must live outside the
// 4 MiB image/stack window. It is mapped per slot to a private 2 MiB physical
// window region above the task slabs; the compositor reads it zero-copy.
#define PKGSURF 0x4800000u
#define PACKBUF 0x6e00000u
#define PKGBUF0 0x7000000u
#define PKGBUF1 0x7200000u
// Permission bits. A package can only use what its manifest asked for AND the
// user approved at install time.
enum { PERM_FILES=1u, PERM_ICONS=2u, PERM_TIME=4u, PERM_NET=8u, PERM_REGISTRY=16u,
       PERM_LAST=32u };
// Request block for PKGLIST / PKGREAD / PKGINSTALL / PKGUNINSTALL / PKGPERMS.
// PKGLIST: mask selects the entry (0..installed-1); result = installed count.
// PKGREAD: reads one payload file of an installed package into data.
// PKGINSTALL: pkgPath is the .pkg file to install (C: volume path); perms is
// the subset the user grants; result 0 on success or a negative pkg_error.
// PKGUNINSTALL / PKGPERMS: id selects the installed package, perms updates it.
typedef struct {
    unsigned mask;                       // PKGLIST: entry index
    unsigned srcVol;                     // PKGINSTALL: volume of pkgPath
    unsigned perms;                      // in: grant mask / out: requested mask
    unsigned granted,files,bytes,slot,running; // PKGLIST output
    int result;
    char id[28];
    char name[28];
    char version[16];
    char main[28];
    char pkgPath[64];                    // PKGINSTALL: source .pkg path
    unsigned dataSize;                   // PKGREAD: bytes returned
    char data[4096];                     // PKGREAD: file body
} PkgReq;
// pkg_error codes returned in PkgReq.result:
//  -1 bad file, -2 bad manifest, -3 id taken, -4 no space, -5 not installed,
//  -6 file too big, -7 permission denied, -8 package busy (running), -9 bad name,
//  -10 no free package slot, -11 too many payload files.
// Click and key events for package windows travel through the normal POST
// channel: the compositor posts (slot<<28)|CLICK|x|(y<<12) and keys as
// (slot<<28)|keycode, for slots 11..13.
// Per-window chrome style requested by an application. The system border is
// the default; BORDERLESS asks the compositor to draw no frame at all.
enum { STYLE_NONE=0, STYLE_FUSED=1, STYLE_BORDERLESS=2 }; // FUSED: title bar takes the app colour and draws no bottom rule
typedef struct {
    unsigned flags,color;
    // For apps that draw their own title strip (FUSED): the x offset from
    // which the strip is empty and may drag the window. Clicks left of it
    // (tabs, buttons) still go to the app.
    unsigned dragFrom;
} WinStyle;
// Window manager layout reported by the compositor (Dwm) to the kernel.
// A restarted compositor reads it back from Stats and restores every window.
typedef struct {
    unsigned x[PKG_SLOTS],y[PKG_SLOTS],visible[PKG_SLOTS],focus,theme,init;
} WmState;
enum { PAUSE=1,RESUME,STOP,START };
#define ACTION(pid,op) (((pid)<<8)|(op))
// Every resizable window keeps its client surface inside the existing 2 MiB
// per-slot buffer window (524288 pixels), so both the compositor and the
// kernel copy path stay inside the shared-memory layout.
#define WIN_MAX_PIXELS 524288u
#define WIN_MAX_W 1024u
// POST event flags. One WHEEL event is one notch; WHEEL_UP selects the direction.
// XSLOT marks the extended slot encoding used for slots 8..15: bits 28..30
// hold (slot-8) and bit 31 still means CLICK. Without it a click to slot 11
// (0xB|CLICK = 0xF) would collide with the plain 4-bit slot nibble.
// RESIZED asks the application to re-layout its surface for a new client size.
enum { CLICK=0x80000000u, RIGHT=0x02000000u, WHEEL=0x08000000u, WHEEL_UP=0x04000000u, XSLOT=0x01000000u, RESIZED=0x20000000u };
// File association registry entry: extension -> application pid.
typedef struct { char ext[8]; unsigned app,mask,chosen; int result; } RegReq;
// Pending "open with" request handed to the chosen application.
typedef struct { unsigned vol,inode,app; int result; char name[28]; } OpenReq;
// Terminal service API. A program submits a command with TERMSUBMIT and then
// polls TERMREAD with a TermReply; Terminal executes it and fills the reply.
// Only one command may be in flight at a time.
#define TERM_TEXT 2048
#define TERM_CMD 239
typedef struct { unsigned len,done; char text[TERM_TEXT]; } TermReply;
// ---- Accounts and permissions -------------------------------------------
// Every process runs under the active session's role. The kernel keeps the
// account table (8 slots) and enforces write permissions per volume:
// system volume C: needs ROLE_ADMIN, personal volume D: needs ROLE_USER.
#define MAXACCT 8
// ROLE_SYSTEM (特殊权限) is the highest tier: it owns and protects system
// files. Administrators manage users/files and may take ownership of
// protected files; standard users own and manage only their own files.
enum { ROLE_GUEST=0, ROLE_USER=1, ROLE_ADMIN=2, ROLE_SYSTEM=3 };
enum { ACCT_BUILTIN=1, ACCT_DISABLED=2 };
// Per-file permissions: bits 0..3 apply to the owner, bits 4..7 to other
// accounts. READ/WRITE/DELETE/EXEC mirror Windows-style access rights.
enum { FM_READ=1, FM_WRITE=2, FM_DELETE=4, FM_EXEC=8 };
#define FM_MODE_RO(m)   (((m)>>4)&15)
#define FM_MODE_RW(m)   ((m)&15)
#define FM_DEFAULT      (15u | (9u<<4))   // owner rwx+delete, others read+exec
enum { IF_PROTECTED=1 };                  // system-protected (owner SYSTEM)
#define ACCT_MAX_PASS 20
typedef struct {
    char name[16];
    char password[ACCT_MAX_PASS]; // clear text in transit only; stored salted+hashed
    char old[ACCT_MAX_PASS];      // previous password for a self-service change
    unsigned role;                // ROLE_*
    int result;                   // 0 ok, -1 denied / invalid, -2 too many, -3 locked
} AccountReq;
typedef struct { char name[16]; unsigned role,flags,uid; } AccountInfo;
typedef struct { AccountInfo item[MAXACCT]; int count; } AccountList;
typedef struct { unsigned x,y,w,h; } Rect;
typedef struct {
    unsigned alive,paused,runs,cpu,privateKB,updates,instance,compat;
} Process;
typedef struct {
    Process proc[PKG_SLOTS];
    unsigned recoveries,lastRecovery,failed,late,ask,idleCPU,idleRuns;
    unsigned cpu,frames,blits,sectors,checks,absolute,events,uptime;
    unsigned gpuVendor,gpuDevice,gpuVramKB,gpuAccel,gpuResize,screenW,screenH;
    unsigned gpu3d,gpuCopy,gpuVramUsedKB,gpuSharedTotalKB,gpuSharedUsedKB,gpuCmds;
    unsigned memTotalKB,memUsedKB;
    unsigned disk0Total,disk0Free,disk1Total,disk1Free;
    unsigned appsBytes,driversBytes,systemBytes,pkgBytes;
    // 正在等待文件浏览对话框的进程（0 = 无）。Dwm 据此把该窗口模态化，
    // 并把文件浏览子窗口画在它的上方。
    unsigned dlgOwner;
    unsigned styleFlags[PKG_SLOTS],styleColor[PKG_SLOTS];
    // Incremented whenever the installed package list changes, so the
    // compositor refreshes its start-menu entries.
    unsigned pkgGen;
    // Installed package summary (names in install order); slot is the fixed
    // task slot of each package. Filled by the kernel, read by Dwm.
    unsigned pkgCount;
    char pkgName[PKG_MAX][28];
    unsigned pkgSlot[PKG_MAX];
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
    // Reserved for binaries using the legacy loader dialog layout.
    unsigned loadErrPid,loadErrSeq,loadErrCode;
    char loadErrPath[64];
    unsigned displayMiB,triangles3d,frames3d,has3d;
    char cpuModel[49],gpuModel[65],diskModel[41],renderBus[20],gpuBus[24];
    unsigned diskCapacityKB,drawActive,copyActive,reservedGpu[3];
    // Appended service registry and privilege labels (new clients only).
    unsigned priv[TASK_SLOTS];
    unsigned svcCount;
    ServiceInfo svc[SVC_MAX];
    unsigned netSvcAlive;
    char procTitle[TASK_SLOTS][28];
    // Session account and helpers reported to the desktop.
    char sessionName[16];
    unsigned sessionRole,acctCount,acctAdmins;
    // GPU 3D engine (SVGA3D) capabilities probed by Canvas.sys:
    // bit0 = SVGA_CAP_3D, bit1 = guest-backed objects, bit2 = GPU 3D screen-target
    // presentation active (otherwise the desktop falls back to 2D FIFO compositing).
    unsigned gpu3dCap;
    unsigned gpuMaxW,gpuMaxH; // mode ceiling: Settings disables unsupported cards
    // Self-drawn title strip: x offset from which the strip drags the window.
    // Zero keeps the compositor's legacy behaviour.
    unsigned styleDrag[TASK_SLOTS];
    // Multicore topology and real per-core utilisation samples (0..100).
    // cpuKind: 0 = performance core (P-core), 1 = efficiency core (E-core).
    unsigned cpuCount;
    unsigned cpuKind[SMP_MAX];
    unsigned coreLoad[SMP_MAX];
    // Code-signature metadata and required privilege for each task slot.
    unsigned privReq[TASK_SLOTS];
    unsigned sigStatus[TASK_SLOTS];
} Stats;
typedef struct {
    unsigned year,month,day,hour,minute,second,weekday;
} Clock;
typedef struct {char model[41],serial[21];u32 sectors,cyls,heads,type;} DiskInfo;
// StatFS on-disk inode (48 bytes). Directories store children by parent link.
// owner is the owning account's uid (0 = SYSTEM / 特殊权限); mode holds the
// owner and other permission nibbles, flags marks system-protected entries.
typedef struct {
    char name[28];
    u32 size,first,blocks;
    u16 parent,magic;
    u8 type,owner,mode,flags;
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
    u8 owner,mode,flags,rsvd;
} FsEntry;
enum { FS_DIR=2, FS_FILE=1 };
// Attribute result used by FSATTR / FSCHMOD / FSTAKEOVER. FSATTR fills the
// name/type/size/path fields plus owner/mode/flags and the resolved owner
// account name and role. FSCHMOD passes the new mode in `mode`.
typedef struct {
    u32 vol,inode,parent,offset,size,count;
    int result;
    u8 type;u8 pad[3];
    char name[28];
    char path[64];
    char data[4096];
    Volume volume;
    FsEntry entries[256];
    u32 ownerUid,ownerRole,mode,flags,first,blocks;
    char ownerName[16];
} FsReq;
#ifdef USER
static inline unsigned call(unsigned op, unsigned arg){
    asm volatile("int $48" : "+a"(op) : "b"(arg) : "memory","cc");
    return op;
}
// 打开文件浏览对话框（模态子窗口，由 Atlas 服务绘制）。返回 0 表示请求已被受理。
static inline int filedlg_open(unsigned mode,unsigned vol){
    FileDlg r={0};
    r.mode=mode;r.vol=vol;
    return (int)call(FILEDLGOPEN,(u32)&r);
}
// 等待用户选择：1 = 已选（path 内为路径），2 = 取消，0 = 还在等待。
static inline int filedlg_wait(char *path,int max){
    FileDlg r={0};
    if((int)call(FILEDLGRESULT,(u32)&r)!=0)return 0;
    if(r.state!=FILEDLG_CHOSEN)return r.state==FILEDLG_CANCELLED?2:0;
    if(path){int n=0;while(r.path[n] && n<max-1){path[n]=r.path[n];n++;}path[n]=0;}
    return 1;
}
// Resolve a file first, then start that exact directory entry.
static inline int spawn_file(unsigned vol,unsigned inode){
    SpawnReq r={vol,inode};
    return (int)call(SPAWN,(u32)&r);
}
static inline int create_window(const char *title,unsigned w,unsigned h,unsigned icon){
    WindowSpec spec={w,h,icon,{0}};
    for(unsigned i=0;title && title[i];i++){
        if(i>=sizeof spec.title-1)return -1;
        spec.title[i]=title[i];
    }
    return (int)call(CREATEWINDOW,(u32)&spec);
}
// Client-area size. The compositor publishes every resize to the kernel, and
// applications poll their own slot to redraw at the new logical size.
static inline int winsize_set(unsigned slot,unsigned w,unsigned h){
    return (int)call(WINSIZE_SET,(slot<<24)|((h&4095)<<12)|(w&4095));
}
static inline unsigned winsize_get(void){return call(WINSIZE_GET,0);}
static inline unsigned surfsize_get(unsigned slot){return call(SURFSIZE_GET,slot);}
// User-mode network service call: submit a request through the NetSvc process
// mailbox and wait for its answer. Returns the NetReq.result (negative if the
// request was rejected by the kernel, e.g. missing privilege/permission).
static inline int net_call(NetReq *out,unsigned op,unsigned ip){
    NetReq r; r.op=op;r.ip=ip;r.result=0;r.value=0;r.port=0;r.len=0;r.cap=0;r.buf=0;r.text[0]=0;r.path[0]=0;
    if(call(NETREQ,(u32)&r)!=0)return -1;
    for(int i=0;i<2400;i++){
        NetReq res; res.op=0;res.ip=0;res.result=-1;res.value=0;res.port=0;res.len=0;res.cap=0;res.buf=0;res.text[0]=0;res.path[0]=0;
        int s=(int)call(NETPOLL,(u32)&res);
        if(s==1){if(out)*out=res;return res.result;}
        if(s<0)return -1;
        call(WAIT,0);
    }
    return -1;
}
// Publish this window's cursor zones (client coordinates). override is 0 or
// CF_* + 1. Returns 0 when accepted.
static inline int cursor_map(const CursorZone *z,unsigned n,unsigned override){
    CursorMap m;
    if(n>CURSOR_ZONE_MAX)n=CURSOR_ZONE_MAX;
    m.count=n;m.override=override;
    for(unsigned i=0;i<n;i++)m.zone[i]=z[i];
    return (int)call(CURSORMAP,(u32)&m);
}
static inline unsigned priv_query(void){return call(PRIVQUERY,0);}
static inline int priv_set(unsigned pid,unsigned level){return (int)call(PRIVSET,(level<<16)|pid);}
static inline int sig_query(SigQuery *q){return (int)call(SIGQUERY,(u32)q);}
static inline int sigview_open(unsigned vol,unsigned inode,unsigned sigIndex,unsigned kind){SigViewReq q={vol,inode,sigIndex,kind};return (int)call(SIGVIEW,(u32)&q);}
static inline int sigview_get(SigViewInfo *q){return (int)call(SIGVIEWGET,(u32)q);}
static inline int uac_ask(unsigned slot){return (int)call(UACASK,slot);}
static inline int uac_query(UacRequest *q){return (int)call(UACQUERY,(u32)q);}
static inline int uac_resp(unsigned slot,unsigned allow){
    UacDecision d;d.slot=slot;d.allow=allow;
    return (int)call(UACRESP,(u32)&d);
}
// Returns 0 when accepted, -1 for invalid input, -2 if the queue is full.
static inline int dialog(const char *title,const char *text,unsigned kind){
    MessageBox m={0};
    if(!title || !text)return -1;
    m.kind=kind;
    unsigned i=0;
    for(;title[i];i++){if(i>=sizeof m.title-1)return -1;m.title[i]=title[i];}
    for(i=0;text[i];i++){if(i>=sizeof m.text-1)return -1;m.text[i]=text[i];}
    return (int)call(DIALOG,(u32)&m);
}
#endif

