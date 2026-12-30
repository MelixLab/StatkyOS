// Minimal kernel-side Win32 subsystem for 32-bit PE programs. Imported APIs
// are bound at load time to generated thunks (loader.c) that enter
// int 0x30 with WIN32CALL; this header implements the stub table and the
// per-process WinState. Console output reuses the terminal's console ring.
#pragma once
#include "win32_abi.h"
static int valid(unsigned,unsigned,int);
typedef u32 (*WinHandler)(Frame*,const u32*);
typedef struct {
    unsigned active,image_base,image_end,thunk_va,imports_va,import_count;
    unsigned heap_va,heap_end,data_va,last_error,pid,tls_next,exited;
    unsigned tls[16];
} WinState;
static WinState win_state[COUNT] __attribute__((section(".linuxvm")));
// ---- user-memory helpers ---------------------------------------------------
static int win_str(unsigned va,char *out,unsigned max){
    if(!va)return 0;
    for(unsigned i=0;i+1<max;i++){
        if(!valid(va+i,1,0)){out[i]=0;return 0;}
        char c=*(char*)(u64)(va+i);out[i]=c;
        if(!c)return 1;
    }
    out[max-1]=0;return 0;
}
static unsigned win_strlen(const char *s){unsigned n=0;while(s[n])n++;return n;}
static int win_weq(const char *a,const char *b){
    while(*a && *a==*b){a++;b++;}
    return *a==*b;
}
static void win_put(const char *s,unsigned n){
    for(unsigned i=0;i<n && in_pos-out_pos<sizeof console;i++){
        char ch=s[i];console[in_pos++%sizeof console]=ch;
        if(ch=='\n'||in_pos-ready_pos>=511)ready_pos=in_pos;
    }
    if(ready_pos!=out_pos)tasks[10].sleeping=0;
}
static void win_puts(const char *s){win_put(s,win_strlen(s));}
static int win_put_va(unsigned va,unsigned n){
    if(n>4096)n=4096;
    char buf[256];
    unsigned done=0;
    while(done<n){
        unsigned k=n-done;if(k>sizeof buf)k=sizeof buf;
        if(!valid(va+done,k,0))return 0;
        copy(buf,(void*)(u64)(va+done),k);
        win_put(buf,k);done+=k;
    }
    return 1;
}
static unsigned win_alloc(unsigned size,unsigned zero,unsigned align){
    WinState *w=&win_state[current];
    if(!align || align<16)align=16;
    if(!size)size=16;
    u32 p=(w->heap_va+8+align-1)&~(align-1);
    u32 end=p+size;
    if(end<p || end>w->heap_end)return 0;
    w->heap_va=end;
    *(u32*)(u64)(p-8)=size;
    if(zero)for(unsigned k=0;k<size;k++)((u8*)(u64)p)[k]=0;
    return p;
}
static void win_exit_proc(unsigned code){
    win_state[current].exited=1;
    tasks[current].alive=stats.proc[current].alive=0;
    pending[current]=0;stats.late&=~(1u<<current);
    ready_pos=in_pos;tasks[10].sleeping=tasks[0].sleeping=0;
    logline(code?"Win32 exit nonzero":"Win32 exit 0");
}
static void win32_init_process(unsigned slot,u8 *dst){
    WinState *w=&win_state[slot];
    w->active=1;w->image_base=BASE;w->image_end=win_load.image_end;
    w->thunk_va=win_load.thunk_va;w->imports_va=win_load.imports_va;
    w->import_count=win_load.import_count;w->heap_va=win_load.heap_start;
    w->heap_end=win_load.heap_end;w->data_va=win_load.data_va;
    w->pid=stats.proc[slot].instance?stats.proc[slot].instance:(slot+1000);
    w->tls_next=0;w->exited=0;
    u8 *d=dst+WIN_DATA_OFF;
    for(unsigned k=0;k<0x2c;k++)d[k]=0;
    char *mod=(char*)(d+0x200);unsigned n=0;
    const char *path=images[slot].path;
    for(;path[n] && n<100;n++)mod[n]=path[n]=='/'?'\\':path[n];
    mod[n]=0;
    char *cmd=(char*)(d+0x300);unsigned cn=0;
    cmd[cn++]='"';for(unsigned k=0;k<n && cn<480;k++)cmd[cn++]=mod[k];cmd[cn++]='"';
    const char *args=images[slot].args;
    for(unsigned k=0;args && args[k] && cn<500;k++)cmd[cn++]=args[k];
    cmd[cn]=0;
    // argv array and strings: argv[0] is the module path.
    u32 *argv=(u32*)(d+0x400);
    char *sp=(char*)(d+0x600);
    unsigned argn=0,spn=0;
    argv[argn++]=(u32)(BASE+WIN_DATA_OFF+0x200);
    const char *q=args;
    while(*q && argn<63){
        while(*q==' ')q++;
        if(!*q)break;
        unsigned start=spn;
        while(*q && *q!=' ' && spn<3000){
            if(*q=='"' && (q==args || q[-1]==' ')){q++;continue;}
            sp[spn++]=*q++;
        }
        sp[spn++]=0;
        argv[argn++]=(u32)(BASE+WIN_DATA_OFF+0x600+start);
    }
    *(u32*)(d+0x500)=0; // env array: empty list (already zeroed)
    *(u32*)(d+0)=argn;
    *(u32*)(d+0x20)=(u32)(BASE+WIN_DATA_OFF+0x400); // argv_ptr_var
    *(u32*)(d+0x24)=(u32)(BASE+WIN_DATA_OFF+0x500); // env_ptr_var
    *(u32*)(d+0x28)=0;
    *(u32*)(d+0x2c)=0;
    // Minimal 32-bit TEB/PEB/TLS block: FS:[0] is the SEH chain head used by
    // MinGW/UCRT prologues; FS:[0x18] is the TEB self pointer, FS:[0x30] PEB.
    u8 *teb=d+0x3000;
    for(unsigned k=0;k<0x400;k++)teb[k]=0;
    *(u32*)(teb+0x00)=0xffffffffu;
    *(u32*)(teb+0x18)=(u32)(BASE+WIN_DATA_OFF+0x3000);
    *(u32*)(teb+0x20)=w->pid;*(u32*)(teb+0x24)=w->pid;
    *(u32*)(teb+0x2c)=(u32)(BASE+WIN_DATA_OFF+0x3200);
    u8 *peb=teb+0x100;
    peb[2]=0;*(u32*)(peb+8)=BASE;
    linux_state[slot].fs=(u32)(BASE+WIN_DATA_OFF+0x3000);
}
static void win32_enter(unsigned slot,u8 *dst,Frame *f){
    *(u32*)(dst+SIZE-16)=win_state[slot].thunk_va+WIN_MAX_IMPORTS*WIN_THUNK_SIZE;
    f->usp=BASE+SIZE-16;
}
// ---- generic / console / heap handlers ------------------------------------
static u32 h_zero(Frame *f,const u32 *a){(void)f;(void)a;return 0;}
static u32 h_one(Frame *f,const u32 *a){(void)f;(void)a;return 1;}
static u32 h_GetLastError(Frame *f,const u32 *a){(void)f;(void)a;return win_state[current].last_error;}
static u32 h_SetLastError(Frame *f,const u32 *a){(void)f;win_state[current].last_error=a[0];return 0;}
static u32 h_GetStdHandle(Frame *f,const u32 *a){(void)f;int h=(int)a[0];return h==-10?0x100:h==-11?0x101:h==-12?0x102:0xffffffffu;}
static u32 h_WriteFile(Frame *f,const u32 *a){
    (void)f;u32 h=a[0],buf=a[1],len=a[2],out=a[3];
    if(h!=0x101 && h!=0x102 && h!=0x100 && h!=1 && h!=2)return 0;
    if(len>65536)len=65536;
    if(len && !win_put_va(buf,len))return 0;
    if(out && valid(out,4,1))*(u32*)(u64)out=len;
    return 1;
}
static u32 h_ReadFile(Frame *f,const u32 *a){
    (void)f;u32 out=a[3];
    if(out && valid(out,4,1))*(u32*)(u64)out=0;
    return 1;
}
static u32 h_WriteConsoleA(Frame *f,const u32 *a){return h_WriteFile(f,a);}
static u32 h_WriteConsoleW(Frame *f,const u32 *a){
    (void)f;u32 buf=a[1],chars=a[2],out=a[3];
    if(chars>2048)chars=2048;
    for(u32 i=0;i<chars;i++){
        if(!valid(buf+i*2,2,0))return 0;
        u16 c=*(u16*)(u64)(buf+i*2);char ch=(char)(c<128?c:'?');
        win_put(&ch,1);
    }
    if(out && valid(out,4,1))*(u32*)(u64)out=chars;
    return 1;
}
static u32 h_ExitProcess(Frame *f,const u32 *a){(void)f;win_exit_proc(a[0]);return 0;}
static u32 h_GetCommandLineA(Frame *f,const u32 *a){(void)f;(void)a;return win_state[current].data_va+0x300;}
static u32 h_GetModuleHandleA(Frame *f,const u32 *a){
    (void)f;if(!a[0])return BASE;
    char nm[64];if(!win_str(a[0],nm,sizeof nm))return 0;
    if(win_weq(nm,"kernel32.dll")||win_weq(nm,"KERNEL32.DLL")||win_weq(nm,"ntdll.dll")||win_weq(nm,"msvcrt.dll")||win_weq(nm,"ucrtbase.dll"))return 0x76000000;
    return 0;
}
static u32 h_GetModuleFileNameA(Frame *f,const u32 *a){
    (void)f;u32 buf=a[1];int size=(int)a[2];
    if(size<=0 || !valid(buf,(u32)size,1))return 0;
    char nm[128];unsigned n=0;unsigned va=win_state[current].data_va+0x200;
    for(;n+1<sizeof nm;n++){if(!valid(va+n,1,0))break;char c=*(char*)(u64)(va+n);nm[n]=c;if(!c)break;}
    nm[sizeof nm-1]=0;
    if(n>=(unsigned)size)n=(unsigned)size-1;
    for(unsigned k=0;k<n;k++)((char*)(u64)buf)[k]=nm[k];
    ((char*)(u64)buf)[n]=0;return n;
}
static u32 h_GetProcAddress(Frame *f,const u32 *a){(void)f;(void)a;return 0;}
static u32 h_LoadLibrary(Frame *f,const u32 *a){(void)f;(void)a;return 0x76000000;}
static u32 h_GetStartupInfo(Frame *f,const u32 *a){
    (void)f;u32 p=a[0];
    if(p && valid(p,68,1)){for(int k=0;k<68;k++)((u8*)(u64)p)[k]=0;*(u32*)(u64)p=68;}
    return 0;
}
static u32 h_GetVersion(Frame *f,const u32 *a){(void)f;(void)a;return 0x00060001;}
static u32 h_GetVersionExA(Frame *f,const u32 *a){
    (void)f;u32 p=a[0];
    if(p && valid(p,148,1)){
        u8 *q=(u8*)(u64)p;*(u32*)(q+4)=10;*(u32*)(q+8)=0;*(u32*)(q+12)=19045;*(u32*)(q+16)=2;
    }
    return 1;
}
static u32 h_GetSystemTime(Frame *f,const u32 *a){
    (void)f;u32 p=a[0];
    if(!p || !valid(p,16,1))return 0;
    Clock c;read_rtc(&c);
    u16 *q=(u16*)(u64)p;
    q[0]=c.year;q[1]=c.month;q[2]=(u16)(c.weekday?c.weekday-1:0);q[3]=c.day;
    q[4]=c.hour;q[5]=c.minute;q[6]=c.second;q[7]=0;return 0;
}
static u32 h_GetTickCount(Frame *f,const u32 *a){(void)f;(void)a;return ticks*10;}
static u32 h_QueryPerformanceCounter(Frame *f,const u32 *a){
    (void)f;u32 p=a[0];
    if(p && valid(p,8,1))*(u64*)(u64)p=(u64)ticks*10000ull;return 1;
}
static u32 h_QueryPerformanceFrequency(Frame *f,const u32 *a){
    (void)f;u32 p=a[0];
    if(p && valid(p,8,1))*(u64*)(u64)p=10000000ull;return 1;
}
static u32 h_GetProcessHeap(Frame *f,const u32 *a){(void)f;(void)a;return 0x1234;}
static u32 h_HeapAlloc(Frame *f,const u32 *a){
    (void)f;return win_alloc(a[2],!!(a[1]&8),16);
}
static u32 h_HeapReAlloc(Frame *f,const u32 *a){
    (void)f;u32 old=a[2],size=a[3];u32 oldsz=old?*(u32*)(u64)(old-8):0;
    u32 p=win_alloc(size,!!(a[1]&8),16);
    if(!p)return 0;
    if(old && oldsz){
        u32 n=oldsz<size?oldsz:size;
        copy((void*)(u64)p,(void*)(u64)old,n);
    }
    return p;
}
static u32 h_HeapSize(Frame *f,const u32 *a){(void)f;return a[2]?*(u32*)(u64)(a[2]-8):0xffffffffu;}
static u32 h_LocalAlloc(Frame *f,const u32 *a){(void)f;return win_alloc(a[1],!!(a[0]&0x40),16);}
static u32 h_VirtualAlloc(Frame *f,const u32 *a){
    (void)f;unsigned type=a[2];
    if(!(type&0x2000) && type)return 0;
    return win_alloc(a[1],1,4096);
}
static u32 h_VirtualProtect(Frame *f,const u32 *a){
    (void)f;u32 old=a[3];
    if(old && valid(old,4,1))*(u32*)(u64)old=0x40;
    return 1;
}
static u32 h_VirtualQuery(Frame *f,const u32 *a){
    (void)f;u32 addr=a[0],buf=a[1],len=a[2];
    if(!buf || len<28 || !valid(buf,28,1))return 0;
    u8 *q=(u8*)(u64)buf;
    for(int k=0;k<28;k++)q[k]=0;
    *(u32*)(q+0)=addr&~4095u;*(u32*)(q+4)=BASE;*(u32*)(q+8)=0x40;
    *(u32*)(q+12)=0x10000;*(u32*)(q+16)=0x1000;*(u32*)(q+20)=0x40;*(u32*)(q+24)=0x1000000;
    return 28;
}
static u32 h_GetCurrentProcess(Frame *f,const u32 *a){(void)f;(void)a;return 0xffffffffu;}
static u32 h_GetCurrentThread(Frame *f,const u32 *a){(void)f;(void)a;return 0xfffffffeu;}
static u32 h_GetCurrentProcessId(Frame *f,const u32 *a){(void)f;(void)a;return win_state[current].pid?win_state[current].pid:current+1;}
static u32 h_GetCurrentThreadId(Frame *f,const u32 *a){return h_GetCurrentProcessId(f,a);}
static u32 h_Sleep(Frame *f,const u32 *a){
    (void)f;unsigned ms=a[0];if(ms>10000)ms=10000;
    tasks[current].sleeping=1;wakeAt[current]=ticks+ms/10+1;return 0;
}
static u32 h_GetEnvironmentVariableA(Frame *f,const u32 *a){
    (void)f;(void)a;win_state[current].last_error=203;return 0;
}
static u32 h_GetEnvironmentStringsA(Frame *f,const u32 *a){
    (void)f;(void)a;return win_state[current].data_va+0x500;
}
static u32 h_GetACP(Frame *f,const u32 *a){(void)f;(void)a;return 1252;}
static u32 h_GetOEMCP(Frame *f,const u32 *a){(void)f;(void)a;return 437;}
static u32 h_GetCPInfo(Frame *f,const u32 *a){
    (void)f;u32 p=a[1];
    if(p && valid(p,20,1)){u8 *q=(u8*)(u64)p;for(int k=0;k<20;k++)q[k]=0;*(u32*)q=1;q[4]='?';}
    return 1;
}
static u32 h_MultiByteToWideChar(Frame *f,const u32 *a){
    (void)f;u32 src=a[2];int srclen=(int)a[3];u32 dst=a[4];int dstlen=(int)a[5];
    if(src && (int)a[1]==-1 && srclen<0){ // include terminator
        unsigned n=0;while(valid(src+n,1,0) && *(char*)(u64)(src+n) && n<4096)n++;
        srclen=(int)n+1;
    }
    if(srclen<0)return 0;
    if(!dstlen || !dst){
        return (u32)srclen;
    }
    int n=srclen<dstlen?srclen:dstlen;
    if(!valid(dst,(u32)n*2,1))return 0;
    for(int k=0;k<n;k++){
        char ch=valid(src+(u32)k,1,0)?*(char*)(u64)(src+(u32)k):0;
        *(u16*)(u64)(dst+(u32)k*2)=(u16)(u8)ch;
    }
    return (u32)n;
}
static u32 h_WideCharToMultiByte(Frame *f,const u32 *a){
    (void)f;u32 src=a[2];int srclen=(int)a[3];u32 dst=a[4];int dstlen=(int)a[5];
    if(srclen<0){
        unsigned n=0;while(valid(src+n*2,2,0) && *(u16*)(u64)(src+n*2) && n<4096)n++;
        srclen=(int)n+1;
    }
    if(srclen<0)return 0;
    if(!dstlen || !dst)return (u32)srclen;
    int n=srclen<dstlen?srclen:dstlen;
    if(!valid(dst,(u32)n,1))return 0;
    for(int k=0;k<n;k++){
        u16 ch=valid(src+(u32)k*2,2,0)?*(u16*)(u64)(src+(u32)k*2):0;
        *(char*)(u64)(dst+(u32)k)=(char)(ch<256?ch:'?');
    }
    return (u32)n;
}
static u32 h_lstrlenA(Frame *f,const u32 *a){
    (void)f;unsigned n=0;
    if(!a[0])return 0;
    while(n<65535 && valid(a[0]+n,1,0) && *(char*)(u64)(a[0]+n))n++;
    return n;
}
static u32 h_lstrcpyA(Frame *f,const u32 *a){
    (void)f;u32 d=a[0],s=a[1];
    if(!d || !s)return 0;
    unsigned n=0;
    while(n<65535 && valid(s+n,1,0)){char ch=*(char*)(u64)(s+n);if(!valid(d+n,1,1))break;*(char*)(u64)(d+n)=ch;n++;if(!ch)break;}
    return d;
}
static u32 h_lstrcpynA(Frame *f,const u32 *a){
    (void)f;u32 d=a[0],s=a[1];int max=(int)a[2];
    if(!d || !s || max<=0)return d;
    int n=0;
    for(;n<max-1;n++){
        if(!valid(s+(u32)n,1,0) || !valid(d+(u32)n,1,1))break;
        char ch=*(char*)(u64)(s+(u32)n);*(char*)(u64)(d+(u32)n)=ch;if(!ch)return d;
    }
    if(valid(d+(u32)n,1,1))*(char*)(u64)(d+(u32)n)=0;
    return d;
}
static u32 h_lstrcmpA(Frame *f,const u32 *a){
    (void)f;u32 x=a[0],y=a[1];
    for(unsigned n=0;n<4096;n++){
        int cx=(x && valid(x+n,1,0))?(u8)*(char*)(u64)(x+n):0;
        int cy=(y && valid(y+n,1,0))?(u8)*(char*)(u64)(y+n):0;
        if(cx!=cy || !cx)return (u32)(cx-cy);
    }
    return 0;
}
static u32 h_lstrcmpiA(Frame *f,const u32 *a){
    (void)f;u32 x=a[0],y=a[1];
    for(unsigned n=0;n<4096;n++){
        int cx=(x && valid(x+n,1,0))?(u8)*(char*)(u64)(x+n):0;
        int cy=(y && valid(y+n,1,0))?(u8)*(char*)(u64)(y+n):0;
        if(cx>='A'&&cx<='Z')cx+=32;if(cy>='A'&&cy<='Z')cy+=32;
        if(cx!=cy || !cx)return (u32)(cx-cy);
    }
    return 0;
}
static u32 h_GetFileType(Frame *f,const u32 *a){(void)f;(void)a;return 2;}
static u32 h_GetConsoleMode(Frame *f,const u32 *a){
    (void)f;if(a[1] && valid(a[1],4,1))*(u32*)(u64)a[1]=3;return 1;
}
static u32 h_GetConsoleCP(Frame *f,const u32 *a){(void)f;(void)a;return 65001;}
static u32 h_CloseHandle(Frame *f,const u32 *a){(void)f;(void)a;return 1;}
static u32 h_CreateFile(Frame *f,const u32 *a){
    (void)f;(void)a;win_state[current].last_error=2;return 0xffffffffu;
}
static u32 h_GetFileAttributes(Frame *f,const u32 *a){(void)f;(void)a;return 0xffffffffu;}
static u32 h_GetCurrentDirectoryA(Frame *f,const u32 *a){
    (void)f;u32 buf=a[1];int size=(int)a[0];
    if(size<4 || !valid(buf,4,1))return 0;
    *(u32*)(u64)buf=0x005c3a43u; // "C:\0"
    return 3;
}
static u32 h_GetTempPathA(Frame *f,const u32 *a){
    (void)f;u32 buf=a[1];int size=(int)a[0];
    if(size<3 || !valid(buf,3,1))return 0;
    ((char*)(u64)buf)[0]='C';((char*)(u64)buf)[1]=':';((char*)(u64)buf)[2]=0;
    return 2;
}
static u32 h_IsDebuggerPresent(Frame *f,const u32 *a){(void)f;(void)a;return 0;}
static u32 h_IsProcessorFeaturePresent(Frame *f,const u32 *a){(void)f;(void)a;return 1;}
static u32 h_GetSystemInfo(Frame *f,const u32 *a){
    (void)f;u32 p=a[0];
    if(!p || !valid(p,36,1))return 0;
    u8 *q=(u8*)(u64)p;for(int k=0;k<36;k++)q[k]=0;
    *(u32*)(q+4)=4096;*(u32*)(q+8)=0x10000;*(u32*)(q+12)=0x7ffeffff;
    *(u32*)(q+16)=1;*(u32*)(q+20)=1;*(u32*)(q+24)=586;*(u32*)(q+28)=0x10000;
    *(u16*)(q+32)=6;*(u16*)(q+34)=0x3a09;return 0;
}
static u32 h_GetSystemTimeAsFileTime(Frame *f,const u32 *a){
    (void)f;u32 p=a[0];
    if(!p || !valid(p,8,1))return 0;
    u64 t=((u64)netSynced?netBase+ticks/100:ticks/100);
    *(u64*)(u64)p=(t+11644473600ull)*10000000ull;return 0;
}
static u32 h_TlsAlloc(Frame *f,const u32 *a){
    (void)f;(void)a;WinState *w=&win_state[current];
    if(w->tls_next>=16)return 0xffffffffu;return w->tls_next++;
}
static u32 h_TlsGetValue(Frame *f,const u32 *a){(void)f;return a[0]<16?win_state[current].tls[a[0]]:0;}
static u32 h_TlsSetValue(Frame *f,const u32 *a){
    (void)f;if(a[0]>=16)return 0;win_state[current].tls[a[0]]=a[1];return 1;
}
static u32 h_TlsFree(Frame *f,const u32 *a){(void)f;(void)a;return 1;}
static u32 h_InterlockedIncrement(Frame *f,const u32 *a){
    (void)f;if(!a[0] || !valid(a[0],4,1))return 0;
    u32 *p=(u32*)(u64)a[0];return ++*p;
}
static u32 h_InterlockedDecrement(Frame *f,const u32 *a){
    (void)f;if(!a[0] || !valid(a[0],4,1))return 0;
    u32 *p=(u32*)(u64)a[0];return --*p;
}
static u32 h_InterlockedExchange(Frame *f,const u32 *a){
    (void)f;if(!a[0] || !valid(a[0],4,1))return 0;
    u32 *p=(u32*)(u64)a[0];u32 old=*p;*p=a[1];return old;
}
static u32 h_InterlockedCompareExchange(Frame *f,const u32 *a){
    (void)f;if(!a[0] || !valid(a[0],4,1))return 0;
    u32 *p=(u32*)(u64)a[0];u32 old=*p;if(old==a[2])*p=a[1];return old;
}
static u32 h_OutputDebugStringA(Frame *f,const u32 *a){
    (void)f;char nm[128];if(win_str(a[0],nm,sizeof nm)){win_puts(nm);win_puts("\r\n");}return 0;
}
static u32 h_GetStringTypeA(Frame *f,const u32 *a){(void)f;(void)a;return 0;}
static u32 h_LocaleInfo(Frame *f,const u32 *a){(void)f;(void)a;return 0;}
static u32 h_UserDefaultLCID(Frame *f,const u32 *a){(void)f;(void)a;return 0x409;}
// user32 message box and GUI stubs
static u32 h_MessageBoxA(Frame *f,const u32 *a){
    (void)f;char text[240],cap[60];
    if(!win_str(a[1],text,sizeof text) || !text[0])return 0;
    if(!win_str(a[2],cap,sizeof cap) || !cap[0]){
        cap[0]='S';cap[1]='t';cap[2]='a';cap[3]='t';cap[4]='k';cap[5]='y';cap[6]=0;
    }
    unsigned kind=(a[3]&0xf0)==0x10?MSG_ERROR:MSG_INFO;
    post_box(current,kind,cap,text);
    return 1; // IDOK
}
static u32 h_MessageBoxW(Frame *f,const u32 *a){
    (void)f;char text[240],cap[60];
    u32 p=a[1];unsigned n=0;
    while(n+1<sizeof text && p && valid(p+n*2,2,0)){
        u16 c=*(u16*)(u64)(p+n*2);if(!c)break;text[n++]=(char)(c<128?c:'?');
    }
    text[n]=0;
    p=a[2];n=0;
    while(n+1<sizeof cap && p && valid(p+n*2,2,0)){
        u16 c=*(u16*)(u64)(p+n*2);if(!c)break;cap[n++]=(char)(c<128?c:'?');
    }
    cap[n]=0;
    if(!cap[0]){cap[0]='S';cap[1]='t';cap[2]='a';cap[3]='k';cap[4]='y';cap[5]=0;}
    post_box(current,(a[3]&0xf0)==0x10?MSG_ERROR:MSG_INFO,cap,text);
    return 1;
}
static u32 h_GetDesktopWindow(Frame *f,const u32 *a){(void)f;(void)a;return 0x10010;}
static u32 h_RegisterClass(Frame *f,const u32 *a){(void)f;(void)a;return 0xc001;}
static u32 h_CreateWindowEx(Frame *f,const u32 *a){(void)f;(void)a;return 0x20001;}
static u32 h_GetSystemMetrics(Frame *f,const u32 *a){
    (void)f;int idx=(int)a[0];
    if(idx==0)return stats.screenW?stats.screenW:WIDTH;
    if(idx==1)return stats.screenH?stats.screenH:HEIGHT;
    return 0;
}
static u32 h_wsprintfA(Frame *f,const u32 *a);
static u32 h_CoInitialize(Frame *f,const u32 *a){(void)f;(void)a;return 0;}
static u32 h_CoTaskMemAlloc(Frame *f,const u32 *a){(void)f;return win_alloc(a[0],0,16);}
static u32 h_RegOpenKeyEx(Frame *f,const u32 *a){(void)f;(void)a;return 2;}
static u32 h_ShellExecute(Frame *f,const u32 *a){(void)f;(void)a;return 42;}
// ---- minimal printf family for UCRT/MSVCRT ---------------------------------
// Formats into either the console ring (sink NULL) or a user buffer.
static unsigned win_fmt_uint(char *tmp,unsigned v,int base,int upper){
    char buf[16];int n=0;
    const char *dig=upper?"0123456789ABCDEF":"0123456789abcdef";
    do{buf[n++]=dig[v%(unsigned)base];v/=(unsigned)base;}while(v);
    for(int k=0;k<n;k++)tmp[k]=buf[n-1-k];
    return (unsigned)n;
}
static unsigned win_format(char *out,unsigned cap,const char *fmt,u32 va){
    unsigned n=0;u32 pos=va;
    #define EMIT(c) do{if(out){if(n+1<cap)out[n]=(char)(c);}else{char _c=(char)(c);win_put(&_c,1);}n++;}while(0)
    for(const char *p=fmt;*p;p++){
        if(*p!='%'){EMIT(*p);continue;}
        p++;
        if(*p=='%'){EMIT('%');continue;}
        while(*p=='0' || *p=='-' || *p=='+' || *p==' ' || *p=='#')p++;
        if(*p>='0'&&*p<='9'){while(*p>='0'&&*p<='9')p++;}
        if(*p=='.'){p++;while(*p>='0'&&*p<='9')p++;}
        int lng=0;while(*p=='l'){lng++;p++;}
        if(*p=='h'){p++;if(*p=='h')p++;}
        u32 val=0;
        if(*p=='s' || *p=='c' || *p=='d' || *p=='i' || *p=='u' || *p=='x' || *p=='X' || *p=='p'){
            if(!valid(pos,4,0)){val=0;}else{val=*(u32*)(u64)pos;}
            pos+=4;
            if(lng>=2)pos+=4;
        }
        if(*p=='s'){
            char sb[128];unsigned k=0;
            if(!val || !win_str(val,sb,sizeof sb)){sb[0]='(';sb[1]=0;}
            for(k=0;sb[k];k++)EMIT(sb[k]);
        }else if(*p=='c'){
            EMIT((char)(val&255));
        }else if(*p=='d' || *p=='i'){
            int v=(int)val;
            if(v<0){EMIT('-');v=-v;}
            char tb[16];unsigned k=win_fmt_uint(tb,(unsigned)v,10,0);
            for(unsigned j=0;j<k;j++)EMIT(tb[j]);
        }else if(*p=='u' || *p=='x' || *p=='X'){
            char tb[16];unsigned k=win_fmt_uint(tb,val,*p=='u'?10:16,*p=='X');
            for(unsigned j=0;j<k;j++)EMIT(tb[j]);
        }else if(*p=='p'){
            char tb[16];unsigned k=win_fmt_uint(tb,val,16,0);
            EMIT('0');EMIT('x');for(unsigned j=0;j<k;j++)EMIT(tb[j]);
        }else{EMIT('%');if(*p)EMIT(*p);}
    }
    if(out && cap){out[n<cap?n:cap-1]=0;}
    #undef EMIT
    return n;
}
static u32 h_vfprintf_common(Frame *f,const u32 *a,int wideopts){
    (void)f;unsigned base=wideopts?1:0;
    // options is 64-bit on x86 (two stack slots); va_list pointer is last.
    u32 fmtp=a[base+3],vlist=a[base+5];
    char fmt[256];
    if(!win_str(fmtp,fmt,sizeof fmt))return 0xffffffffu;
    win_format(0,0,fmt,vlist);
    return (u32)win_strlen(fmt);
}
static u32 h_printf(Frame *f,const u32 *a){
    char fmt[256];if(!win_str(a[0],fmt,sizeof fmt))return (u32)-1;
    return win_format(0,0,fmt,(u32)(f->usp+8));
}
static u32 h_fprintf(Frame *f,const u32 *a){
    char fmt[256];if(!win_str(a[1],fmt,sizeof fmt))return (u32)-1;
    return win_format(0,0,fmt,(u32)(f->usp+12));
}
static u32 h_sprintf(Frame *f,const u32 *a){
    char fmt[256];if(!win_str(a[1],fmt,sizeof fmt))return (u32)-1;
    return win_format((char*)(u64)a[0],1024,fmt,(u32)(f->usp+12));
}
static u32 h_snprintf(Frame *f,const u32 *a){
    char fmt[256];if(!win_str(a[2],fmt,sizeof fmt))return (u32)-1;
    return win_format(a[0]?(char*)(u64)a[0]:0,a[1],fmt,(u32)(f->usp+16));
}
static u32 h_vsnprintf(Frame *f,const u32 *a){
    (void)f;char fmt[256];if(!win_str(a[2],fmt,sizeof fmt))return (u32)-1;
    return win_format(a[0]?(char*)(u64)a[0]:0,a[1],fmt,a[3]);
}
static u32 h___stdio_common_vfprintf(Frame *f,const u32 *a){return h_vfprintf_common(f,a,0);}
static u32 h___stdio_common_vsprintf(Frame *f,const u32 *a){
    (void)f;u32 buf=a[2];int cap=(int)a[3];u32 fmtp=a[4],vlist=a[6];
    if(!buf || cap<=0 || !valid(buf,(u32)cap,1))return 0xffffffffu;
    char fmt[256];if(!win_str(fmtp,fmt,sizeof fmt))return 0xffffffffu;
    return win_format((char*)(u64)buf,(unsigned)cap,fmt,vlist);
}
static u32 h_fflush(Frame *f,const u32 *a){(void)f;(void)a;return 0;}
static u32 h_setvbuf(Frame *f,const u32 *a){(void)f;(void)a;return 0;}
static u32 h_malloc(Frame *f,const u32 *a){(void)f;return win_alloc(a[0],0,16);}
static u32 h_calloc(Frame *f,const u32 *a){(void)f;return win_alloc(a[0]*a[1],1,16);}
static u32 h_realloc(Frame *f,const u32 *a){
    (void)f;u32 old=a[0],size=a[1];
    if(!old)return win_alloc(size,0,16);
    u32 oldsz=*(u32*)(u64)(old-8);
    u32 p=win_alloc(size,0,16);if(!p)return 0;
    copy((void*)(u64)p,(void*)(u64)old,oldsz<size?oldsz:size);return p;
}
static u32 h_memcpy(Frame *f,const u32 *a){
    (void)f;u32 d=a[0],s=a[1],n=a[2];
    if(!n)return d;
    if(!valid(s,n,0) || !valid(d,n,1))return d;
    copy((void*)(u64)d,(void*)(u64)s,n);return d;
}
static u32 h_memmove(Frame *f,const u32 *a){return h_memcpy(f,a);}
static u32 h_memset(Frame *f,const u32 *a){
    (void)f;u32 d=a[0];int c=(int)a[1];u32 n=a[2];
    if(!valid(d,n,1))return d;
    for(u32 k=0;k<n;k++)((u8*)(u64)d)[k]=(u8)c;return d;
}
static u32 h_strlen(Frame *f,const u32 *a){
    (void)f;u32 s=a[0];unsigned n=0;
    if(!s)return 0;
    while(n<65535 && valid(s+n,1,0) && *(char*)(u64)(s+n))n++;
    return n;
}
static u32 h_strcpy(Frame *f,const u32 *a){return h_lstrcpyA(f,a);}
static u32 h_strcmp(Frame *f,const u32 *a){return h_lstrcmpA(f,a);}
static u32 h___acrt_iob_func(Frame *f,const u32 *a){(void)f;return 0x300+a[0];}
static u32 h___p__commode(Frame *f,const u32 *a){(void)f;(void)a;return win_state[current].data_va+0x0c;}
static u32 h___p__fmode(Frame *f,const u32 *a){(void)f;(void)a;return win_state[current].data_va+0x10;}
static u32 h___p___argc(Frame *f,const u32 *a){(void)f;(void)a;return win_state[current].data_va+0x00;}
static u32 h___p___argv(Frame *f,const u32 *a){(void)f;(void)a;return win_state[current].data_va+0x20;}
static u32 h___p__environ(Frame *f,const u32 *a){(void)f;(void)a;return win_state[current].data_va+0x24;}
static u32 h_initial_env(Frame *f,const u32 *a){(void)f;(void)a;return win_state[current].data_va+0x500;}
static u32 h_exit(Frame *f,const u32 *a){(void)f;win_exit_proc(a[0]);return 0;}
static u32 h_abort(Frame *f,const u32 *a){(void)f;(void)a;win_exit_proc(3);return 0;}
static u32 h_wsprintfA(Frame *f,const u32 *a){
    (void)f;u32 d=a[0],fmtp=a[1];char fmt[256];
    if(!d || !win_str(fmtp,fmt,sizeof fmt))return 0;
    // Variadic arguments begin after the two fixed params; they live on the
    // user stack right after the return address and the two arguments.
    return win_format((char*)(u64)d,1024,fmt,(u32)(f->usp+12));
}
static u32 h_time(Frame *f,const u32 *a){(void)f;u32 p=a[0];
    u32 t=netSynced?netBase+ticks/100:ticks/100;
    if(p && valid(p,4,1))*(u32*)(u64)p=t;return t;
}
static u32 h_rand(Frame *f,const u32 *a){(void)f;(void)a;
    static u32 state=0x9e3779b9u;
    state^=state<<13;state^=state>>17;state^=state<<5;
    return state&0x7fff;
}
static u32 h_puts(Frame *f,const u32 *a){
    (void)f;char s[240];if(!win_str(a[0],s,sizeof s))return 0;
    win_puts(s);win_puts("\r\n");return 1;
}
static u32 h_putchar(Frame *f,const u32 *a){(void)f;char c=(char)a[0];win_put(&c,1);return a[0];}
// ---- table -----------------------------------------------------------------
#define CD 1
static const struct WinApi { const char *name; WinHandler fn; u16 nargs; u16 flags; } win_apis[]={
#define A(n,f,c,e) {#n,(f),(c),(e)}
// kernel32
A(GetLastError,h_GetLastError,0,0),A(SetLastError,h_SetLastError,1,0),
A(GetStdHandle,h_GetStdHandle,1,0),A(WriteFile,h_WriteFile,5,0),
A(WriteConsoleA,h_WriteConsoleA,5,0),A(WriteConsoleW,h_WriteConsoleW,5,0),
A(ReadFile,h_ReadFile,5,0),A(ReadConsoleA,h_ReadFile,5,0),A(ReadConsoleW,h_ReadFile,5,0),
A(ExitProcess,h_ExitProcess,1,0),A(TerminateProcess,h_one,2,0),
A(GetCommandLineA,h_GetCommandLineA,0,0),A(GetCommandLineW,h_GetCommandLineA,0,0),
A(GetModuleHandleA,h_GetModuleHandleA,1,0),A(GetModuleHandleW,h_GetModuleHandleA,1,0),
A(GetModuleFileNameA,h_GetModuleFileNameA,3,0),A(GetModuleFileNameW,h_GetModuleFileNameA,3,0),
A(GetProcAddress,h_GetProcAddress,2,0),A(LoadLibraryA,h_LoadLibrary,1,0),A(LoadLibraryW,h_LoadLibrary,1,0),
A(LoadLibraryExA,h_LoadLibrary,3,0),A(LoadLibraryExW,h_LoadLibrary,3,0),A(FreeLibrary,h_one,1,0),
A(GetStartupInfoA,h_GetStartupInfo,1,0),A(GetStartupInfoW,h_GetStartupInfo,1,0),
A(GetVersion,h_GetVersion,0,0),A(GetVersionExA,h_GetVersionExA,1,0),A(GetVersionExW,h_GetVersionExA,1,0),
A(GetSystemTime,h_GetSystemTime,1,0),A(GetLocalTime,h_GetSystemTime,1,0),
A(GetTickCount,h_GetTickCount,0,0),A(GetTickCount64,h_GetTickCount,0,0),
A(QueryPerformanceCounter,h_QueryPerformanceCounter,1,0),A(QueryPerformanceFrequency,h_QueryPerformanceFrequency,1,0),
A(GetProcessHeap,h_GetProcessHeap,0,0),A(HeapAlloc,h_HeapAlloc,3,0),A(HeapReAlloc,h_HeapReAlloc,4,0),
A(HeapFree,h_one,3,0),A(HeapSize,h_HeapSize,3,0),A(HeapCreate,h_GetProcessHeap,3,0),A(HeapDestroy,h_one,1,0),
A(LocalAlloc,h_LocalAlloc,2,0),A(LocalFree,h_zero,1,0),A(LocalReAlloc,h_zero,3,0),
A(GlobalAlloc,h_LocalAlloc,2,0),A(GlobalFree,h_zero,1,0),A(GlobalLock,h_zero,1,0),A(GlobalUnlock,h_one,1,0),
A(GlobalReAlloc,h_zero,3,0),A(GlobalSize,h_zero,1,0),
A(VirtualAlloc,h_VirtualAlloc,4,0),A(VirtualFree,h_one,3,0),A(VirtualProtect,h_VirtualProtect,4,0),A(VirtualQuery,h_VirtualQuery,3,0),
A(GetCurrentProcess,h_GetCurrentProcess,0,0),A(GetCurrentThread,h_GetCurrentThread,0,0),
A(GetCurrentProcessId,h_GetCurrentProcessId,0,0),A(GetCurrentThreadId,h_GetCurrentThreadId,0,0),
A(GetEnvironmentVariableA,h_GetEnvironmentVariableA,3,0),A(GetEnvironmentVariableW,h_GetEnvironmentVariableA,3,0),
A(SetEnvironmentVariableA,h_one,2,0),A(SetEnvironmentVariableW,h_one,2,0),
A(GetEnvironmentStringsA,h_GetEnvironmentStringsA,0,0),A(GetEnvironmentStringsW,h_GetEnvironmentStringsA,0,0),
A(FreeEnvironmentStringsA,h_one,1,0),A(FreeEnvironmentStringsW,h_one,1,0),
A(GetACP,h_GetACP,0,0),A(GetOEMCP,h_GetOEMCP,0,0),A(GetCPInfo,h_GetCPInfo,2,0),
A(MultiByteToWideChar,h_MultiByteToWideChar,6,0),A(WideCharToMultiByte,h_WideCharToMultiByte,8,0),
A(lstrlenA,h_lstrlenA,1,0),A(lstrlenW,h_zero,1,0),
A(lstrcpyA,h_lstrcpyA,2,0),A(lstrcpynA,h_lstrcpynA,3,0),A(lstrcmpA,h_lstrcmpA,2,0),A(lstrcmpiA,h_lstrcmpiA,2,0),
A(lstrcatA,h_zero,2,0),A(lstrcpyW,h_zero,2,0),A(lstrcmpW,h_zero,2,0),A(lstrcmpiW,h_zero,2,0),
A(GetFileType,h_GetFileType,1,0),A(GetConsoleMode,h_GetConsoleMode,2,0),A(SetConsoleMode,h_one,2,0),
A(SetConsoleTextAttribute,h_one,2,0),A(GetConsoleScreenBufferInfo,h_one,2,0),A(GetConsoleCP,h_GetConsoleCP,0,0),
A(CloseHandle,h_CloseHandle,1,0),A(CreateFileA,h_CreateFile,7,0),A(CreateFileW,h_CreateFile,7,0),
A(GetFileAttributesA,h_GetFileAttributes,1,0),A(GetFileAttributesW,h_GetFileAttributes,1,0),
A(SetFilePointer,h_zero,4,0),A(GetFileSize,h_zero,2,0),A(FlushFileBuffers,h_one,1,0),A(SetEndOfFile,h_one,1,0),
A(DeleteFileA,h_zero,1,0),A(DeleteFileW,h_zero,1,0),A(CreateDirectoryA,h_zero,2,0),A(CreateDirectoryW,h_zero,2,0),
A(FindFirstFileA,h_zero,2,0),A(FindFirstFileW,h_zero,2,0),A(FindNextFileA,h_zero,2,0),A(FindClose,h_one,1,0),
A(GetCurrentDirectoryA,h_GetCurrentDirectoryA,2,0),A(GetCurrentDirectoryW,h_GetCurrentDirectoryA,2,0),
A(GetFullPathNameA,h_zero,4,0),A(GetTempPathA,h_GetTempPathA,2,0),A(GetTempPathW,h_GetTempPathA,2,0),
A(RtlUnwind,h_zero,4,0),A(UnhandledExceptionFilter,h_one,1,0),A(SetUnhandledExceptionFilter,h_zero,1,0),
A(IsDebuggerPresent,h_IsDebuggerPresent,0,0),A(IsProcessorFeaturePresent,h_IsProcessorFeaturePresent,1,0),
A(InitializeCriticalSection,h_one,1,0),A(InitializeCriticalSectionAndSpinCount,h_one,2,0),
A(InitializeCriticalSectionEx,h_one,3,0),A(EnterCriticalSection,h_zero,1,0),A(LeaveCriticalSection,h_zero,1,0),
A(DeleteCriticalSection,h_zero,1,0),A(TryEnterCriticalSection,h_one,1,0),
A(TlsAlloc,h_TlsAlloc,0,0),A(TlsGetValue,h_TlsGetValue,1,0),A(TlsSetValue,h_TlsSetValue,2,0),A(TlsFree,h_TlsFree,1,0),
A(GetSystemInfo,h_GetSystemInfo,1,0),A(GetNativeSystemInfo,h_GetSystemInfo,1,0),
A(GetSystemTimeAsFileTime,h_GetSystemTimeAsFileTime,1,0),A(GetSystemTimePreciseAsFileTime,h_GetSystemTimeAsFileTime,1,0),
A(FileTimeToSystemTime,h_zero,2,0),A(SystemTimeToFileTime,h_zero,2,0),
A(InterlockedIncrement,h_InterlockedIncrement,1,0),A(InterlockedDecrement,h_InterlockedDecrement,1,0),
A(InterlockedExchange,h_InterlockedExchange,2,0),A(InterlockedCompareExchange,h_InterlockedCompareExchange,3,0),
A(GetStringTypeA,h_GetStringTypeA,5,0),A(GetStringTypeW,h_GetStringTypeA,4,0),
A(LCMapStringA,h_zero,6,0),A(LCMapStringW,h_zero,6,0),
A(GetLocaleInfoA,h_LocaleInfo,4,0),A(GetLocaleInfoW,h_LocaleInfo,4,0),
A(GetUserDefaultLCID,h_UserDefaultLCID,0,0),A(GetSystemDefaultLCID,h_UserDefaultLCID,0,0),
A(GetUserDefaultUILanguage,h_UserDefaultLCID,0,0),A(GetSystemDefaultUILanguage,h_UserDefaultLCID,0,0),
A(SetErrorMode,h_zero,1,0),A(FormatMessageA,h_zero,7,0),A(FormatMessageW,h_zero,7,0),
A(GetVolumeInformationA,h_zero,8,0),A(GetComputerNameA,h_zero,2,0),A(GetUserNameA,h_zero,2,0),
A(OutputDebugStringA,h_OutputDebugStringA,1,0),A(OutputDebugStringW,h_OutputDebugStringA,1,0),
A(CreateThread,h_zero,6,0),A(WaitForSingleObject,h_zero,2,0),A(WaitForMultipleObjects,h_zero,4,0),
A(CreateEventA,h_zero,4,0),A(SetEvent,h_one,1,0),A(ResetEvent,h_one,1,0),A(CreateMutexA,h_zero,3,0),
A(ReleaseMutex,h_one,1,0),A(GetExitCodeProcess,h_zero,2,0),A(OpenProcess,h_zero,3,0),
A(GetWindowsDirectoryA,h_GetTempPathA,2,0),A(GetSystemDirectoryA,h_GetTempPathA,2,0),
A(GetActiveProcessorCount,h_one,1,0),A(SetThreadPriority,h_one,2,0),A(GetThreadPriority,h_zero,1,0),
A(GetProcessAffinityMask,h_zero,3,0),A(SetProcessAffinityMask,h_one,2,0),
A(SetConsoleCtrlHandler,h_one,2,0),A(GetConsoleWindow,h_zero,0,0),A(AllocConsole,h_zero,0,0),
A(FreeConsole,h_one,0,0),A(AttachConsole,h_zero,1,0),A(GetNumberOfConsoleInputEvents,h_zero,2,0),
A(PeekConsoleInputA,h_zero,4,0),A(GetConsoleTitleA,h_zero,2,0),A(SetConsoleTitleA,h_one,1,0),
A(GetDriveTypeA,h_one,1,0),A(GetLogicalDrives,h_one,0,0),A(GetDiskFreeSpaceExA,h_zero,4,0),
A(GetDiskFreeSpaceA,h_zero,5,0),A(GetTimeZoneInformation,h_zero,1,0),A(CompareStringA,h_zero,6,0),
A(CompareStringW,h_zero,6,0),A(GetExitCodeThread,h_zero,2,0),A(DuplicateHandle,h_zero,7,0),
A(SetHandleInformation,h_one,3,0),A(GetFileInformationByHandle,h_zero,2,0),
A(GetSystemTimeAdjustment,h_zero,3,0),A(GetThreadTimes,h_zero,5,0),A(FlushInstructionCache,h_one,3,0),
A(CreateFileMappingA,h_zero,6,0),A(MapViewOfFile,h_zero,5,0),A(UnmapViewOfFile,h_one,1,0),
A(GlobalMemoryStatusEx,h_zero,1,0),A(InitializeSListHead,h_zero,1,0),A(GetCurrentProcessorNumber,h_zero,0,0),
A(SwitchToThread,h_one,0,0),A(SleepEx,h_Sleep,2,0),A(WaitForSingleObjectEx,h_zero,3,0),
A(CreateSemaphoreA,h_zero,4,0),A(ReleaseSemaphore,h_one,3,0),
// user32 / gdi32 / advapi32 / shell32 / ole32 / winmm
A(MessageBoxA,h_MessageBoxA,4,0),A(MessageBoxW,h_MessageBoxW,4,0),
A(wsprintfA,h_wsprintfA,0,CD),A(wsprintfW,h_wsprintfA,0,CD),A(wvsprintfA,h_zero,3,0),
A(GetDesktopWindow,h_GetDesktopWindow,0,0),A(GetForegroundWindow,h_zero,0,0),
A(FindWindowA,h_zero,2,0),A(FindWindowW,h_zero,2,0),A(FindWindowExA,h_zero,4,0),
A(CreateWindowExA,h_CreateWindowEx,12,0),A(CreateWindowExW,h_CreateWindowEx,12,0),
A(DestroyWindow,h_one,1,0),A(ShowWindow,h_one,2,0),A(UpdateWindow,h_one,1,0),
A(GetMessageA,h_zero,4,0),A(GetMessageW,h_zero,4,0),A(PeekMessageA,h_zero,5,0),A(PeekMessageW,h_zero,5,0),
A(TranslateMessage,h_one,1,0),A(DispatchMessageA,h_zero,1,0),A(DispatchMessageW,h_zero,1,0),
A(DefWindowProcA,h_zero,4,0),A(DefWindowProcW,h_zero,4,0),
A(RegisterClassA,h_RegisterClass,1,0),A(RegisterClassW,h_RegisterClass,1,0),
A(RegisterClassExA,h_RegisterClass,1,0),A(RegisterClassExW,h_RegisterClass,1,0),
A(UnregisterClassA,h_one,2,0),A(PostQuitMessage,h_zero,1,0),A(PostMessageA,h_one,4,0),A(SendMessageA,h_zero,4,0),
A(SetWindowTextA,h_one,2,0),A(GetWindowTextA,h_zero,3,0),A(GetWindowTextLengthA,h_zero,1,0),
A(SetWindowPos,h_one,7,0),A(MoveWindow,h_one,6,0),A(GetWindowRect,h_one,2,0),A(GetClientRect,h_one,2,0),
A(GetDlgItem,h_zero,2,0),A(GetWindowLongA,h_zero,2,0),A(SetWindowLongA,h_zero,3,0),
A(GetParent,h_zero,1,0),A(IsWindow,h_one,1,0),A(IsWindowVisible,h_zero,1,0),A(EnableWindow,h_one,2,0),
A(GetFocus,h_zero,0,0),A(SetFocus,h_zero,1,0),A(GetActiveWindow,h_zero,0,0),A(SetActiveWindow,h_zero,1,0),
A(LoadIconA,h_one,2,0),A(LoadCursorA,h_one,2,0),A(LoadStringA,h_zero,4,0),A(LoadBitmapA,h_zero,2,0),
A(SetTimer,h_one,4,0),A(KillTimer,h_one,2,0),A(InvalidateRect,h_one,3,0),A(ValidateRect,h_one,2,0),
A(BeginPaint,h_zero,2,0),A(EndPaint,h_one,2,0),A(GetDC,h_zero,1,0),A(ReleaseDC,h_one,2,0),
A(FillRect,h_one,3,0),A(DrawTextA,h_zero,5,0),A(CallWindowProcA,h_zero,5,0),A(GetKeyboardState,h_zero,1,0),
A(GetAsyncKeyState,h_zero,1,0),A(GetKeyState,h_zero,1,0),A(GetCursorPos,h_one,1,0),A(SetCursorPos,h_one,2,0),
A(ClientToScreen,h_one,2,0),A(ScreenToClient,h_one,2,0),A(MessageBeep,h_one,1,0),
A(GetWindowThreadProcessId,h_zero,2,0),A(EnumWindows,h_one,2,0),A(GetClassNameA,h_zero,3,0),
A(GetSystemMetrics,h_GetSystemMetrics,1,0),
A(GetDeviceCaps,h_zero,2,0),A(CreateCompatibleDC,h_one,1,0),A(DeleteDC,h_one,1,0),A(DeleteObject,h_one,1,0),
A(SelectObject,h_zero,2,0),A(CreateSolidBrush,h_one,1,0),A(CreatePen,h_one,3,0),A(SetBkMode,h_one,2,0),
A(SetTextColor,h_zero,2,0),A(SetBkColor,h_zero,2,0),A(TextOutA,h_one,5,0),A(Rectangle,h_one,5,0),
A(Ellipse,h_one,5,0),A(MoveToEx,h_one,4,0),A(LineTo,h_one,3,0),A(GetStockObject,h_one,1,0),
A(RegOpenKeyExA,h_RegOpenKeyEx,5,0),A(RegQueryValueExA,h_RegOpenKeyEx,6,0),A(RegCloseKey,h_zero,1,0),
A(RegSetValueExA,h_RegOpenKeyEx,6,0),A(RegCreateKeyExA,h_RegOpenKeyEx,9,0),A(RegDeleteKeyA,h_RegOpenKeyEx,2,0),
A(ShellExecuteA,h_ShellExecute,6,0),A(ShellExecuteW,h_ShellExecute,6,0),A(SHGetFolderPathA,h_zero,5,0),
A(CoInitialize,h_CoInitialize,1,0),A(CoUninitialize,h_zero,0,0),
A(CoTaskMemAlloc,h_CoTaskMemAlloc,1,0),A(CoTaskMemFree,h_zero,1,0),
A(timeGetTime,h_GetTickCount,0,0),A(PlaySoundA,h_one,3,0),
// UCRT / MSVCRT (cdecl)
A(__acrt_iob_func,h___acrt_iob_func,0,CD),A(__p__commode,h___p__commode,0,CD),A(__p__fmode,h___p__fmode,0,CD),
A(__p__environ,h___p__environ,0,CD),A(__p__wenviron,h___p__environ,0,CD),
A(__p___argc,h___p___argc,0,CD),A(__p___argv,h___p___argv,0,CD),A(__p___wargv,h___p___argv,0,CD),
A(_configure_narrow_argv,h_zero,1,CD),A(_configure_wide_argv,h_zero,1,CD),
A(_initialize_narrow_environment,h_zero,0,CD),A(_initialize_wide_environment,h_zero,0,CD),
A(_get_initial_narrow_environment,h_initial_env,0,CD),A(_get_initial_wide_environment,h_initial_env,0,CD),
A(_control87,h_zero,2,CD),A(_controlfp,h_zero,2,CD),A(_controlfp_s,h_zero,3,CD),A(_fpreset,h_zero,0,CD),
A(_crt_atexit,h_zero,1,CD),A(_crt_at_quick_exit,h_zero,1,CD),A(_initterm,h_zero,2,CD),A(_initterm_e,h_zero,2,CD),
A(_seh_filter_exe,h_zero,2,CD),A(_set_app_type,h_zero,1,CD),A(_set_invalid_parameter_handler,h_zero,1,CD),
A(_set_thread_local_invalid_parameter_handler,h_zero,1,CD),A(_register_thread_local_exe_atexit_callback,h_zero,1,CD),
A(_set_new_mode,h_zero,1,CD),A(_set_fmode,h_zero,1,CD),A(_setmode,h_zero,2,CD),
A(_configthreadlocale,h_zero,1,CD),A(_set_abort_behavior,h_zero,2,CD),A(__setusermatherr,h_zero,1,CD),
A(_initialize_onexit_table,h_zero,1,CD),A(_register_onexit_function,h_zero,2,CD),A(_execute_onexit_table,h_zero,1,CD),
A(abort,h_abort,0,CD),A(exit,h_exit,1,CD),A(_exit,h_exit,1,CD),A(_Exit,h_exit,1,CD),
A(_cexit,h_zero,0,CD),A(_c_exit,h_zero,0,CD),
A(malloc,h_malloc,1,CD),A(calloc,h_calloc,2,CD),A(realloc,h_realloc,2,CD),A(free,h_zero,1,CD),
A(memcpy,h_memcpy,3,CD),A(memmove,h_memmove,3,CD),A(memset,h_memset,3,CD),A(memcmp,h_zero,3,CD),A(memchr,h_zero,3,CD),
A(strlen,h_strlen,1,CD),A(strnlen,h_strlen,2,CD),A(strcpy,h_strcpy,2,CD),A(strncpy,h_strcpy,3,CD),
A(strcat,h_zero,2,CD),A(strncat,h_zero,3,CD),A(strcmp,h_strcmp,2,CD),A(strncmp,h_strcmp,3,CD),
A(strchr,h_zero,2,CD),A(strrchr,h_zero,2,CD),A(strstr,h_zero,2,CD),A(wcslen,h_strlen,1,CD),
A(wcscpy,h_zero,2,CD),A(wcscmp,h_zero,2,CD),
A(puts,h_puts,1,CD),A(putchar,h_putchar,1,CD),A(printf,h_printf,0,CD),A(fprintf,h_fprintf,0,CD),
A(sprintf,h_sprintf,0,CD),A(snprintf,h_snprintf,0,CD),A(vsnprintf,h_vsnprintf,0,CD),A(_vsnprintf,h_vsnprintf,0,CD),
A(__stdio_common_vfprintf,h___stdio_common_vfprintf,0,CD),
A(__stdio_common_vsprintf,h___stdio_common_vsprintf,0,CD),
A(__stdio_common_vsprintf_s,h___stdio_common_vsprintf,0,CD),
A(__stdio_common_vsnprintf_s,h___stdio_common_vsprintf,0,CD),
A(fflush,h_fflush,1,CD),A(setvbuf,h_setvbuf,4,CD),A(fwrite,h_zero,4,CD),A(fputs,h_zero,2,CD),
A(fputc,h_putchar,2,CD),A(fgets,h_zero,3,CD),A(fopen,h_zero,2,CD),A(fclose,h_zero,1,CD),
A(fread,h_zero,4,CD),A(feof,h_one,1,CD),A(ferror,h_zero,1,CD),A(clearerr,h_zero,1,CD),
A(__errno,h___p__fmode,0,CD),A(_errno,h___p__fmode,0,CD),A(__doserrno,h___p__fmode,0,CD),
A(strerror,h_zero,1,CD),A(signal,h_zero,2,CD),A(_beginthread,h_zero,3,CD),A(_endthread,h_zero,0,CD),
A(time,h_time,1,CD),A(clock,h_GetTickCount,0,CD),A(srand,h_zero,1,CD),A(rand,h_rand,0,CD),
A(atoi,h_zero,1,CD),A(atol,h_zero,1,CD),A(strtol,h_zero,3,CD),A(strtoul,h_zero,3,CD),
A(qsort,h_zero,5,CD),A(bsearch,h_zero,5,CD),
};
#undef A
#undef CD
int win32_api_lookup(const char *name,unsigned *argbytes,unsigned *flags){
    unsigned n=sizeof win_apis/sizeof win_apis[0];
    for(unsigned i=0;i<n;i++){
        if(win_weq(name,win_apis[i].name)){
            int cd=(win_apis[i].flags&1)!=0;
            *argbytes=cd?0:(unsigned)win_apis[i].nargs*4;
            *flags=win_apis[i].flags;
            return (int)i;
        }
    }
    *argbytes=0;*flags=0;return -1;
}
static u32 win32_call(Frame *f,u32 api){
    WinState *w=&win_state[current];
    if(!w->active || api>WIN_MAX_IMPORTS)return 0;
    u8 *meta=(u8*)(u64)(w->imports_va+api*WIN_META_SIZE);
    if(!valid((u32)(u64)meta,WIN_META_SIZE,0))return 0;
    u32 handler=*(u32*)(meta+4);
    if(handler==0xffffffffu){
        // Unknown import: report once to the serial console and return 0.
        char nm[48];u32 nv=*(u32*)(meta+0);
        if(nv && win_str(nv,nm,sizeof nm)){win_puts("[win stub] ");win_puts(nm);win_puts("\r\n");}
        return 0;
    }
    if(handler==0xfffffffeu){win_exit_proc(0);return 0;}
    if(handler>=sizeof win_apis/sizeof win_apis[0])return 0;
    u32 args[16];
    for(unsigned k=0;k<16;k++){
        u64 va=f->usp+4+4ull*k;
        if(va<0x10000 || !valid((u32)va,4,0)){args[k]=0;continue;}
        args[k]=*(u32*)va;
    }
    return win_apis[handler].fn(f,args);
}
