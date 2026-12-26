#include "drivers.h"
#include "../drivers/io.h"

static void trim(char *out,const char *text,unsigned limit){
    while(*text==' ')text++;
    unsigned n=0;
    while(n+1<limit && text[n]){out[n]=text[n];n++;}
    while(n && out[n-1]==' ')n--;
    out[n]=0;
}
static void cpuid(unsigned leaf,u32 *r){
    asm volatile("cpuid":"=a"(r[0]),"=b"(r[1]),"=c"(r[2]),"=d"(r[3]):"a"(leaf),"c"(0));
}
enum { COM2=0x2f8 };
static unsigned lastReport,active;
void hw_init(Stats *s){
    u32 r[4],brand[13]={0};
    cpuid(0x80000000,r);
    if(r[0]>=0x80000004){
        for(int i=0;i<3;i++)cpuid(0x80000002+i,brand+4*i);
    }else{
        cpuid(0,r);brand[0]=r[1];brand[1]=r[3];brand[2]=r[2];
    }
    trim(s->cpuModel,(char*)brand,sizeof s->cpuModel);
    Volume disk;
    if(!fs_stat(0,&disk)){
        trim(s->diskModel,disk.model,sizeof s->diskModel);
        s->diskCapacityKB=disk.sectors/2;
    }
    trim(s->gpuModel,gpu_ready?(gpu_model[0]?gpu_model:"VirtIO GPU"):video.name,sizeof s->gpuModel);
    logline(s->cpuModel);logline(s->diskModel);
    if(!gpu_ready || inb(COM2+5)==255)return;
    outb(COM2+1,0);outb(COM2+3,128);outb(COM2,1);outb(COM2+1,0);
    outb(COM2+3,3);outb(COM2+2,7);outb(COM2+4,3);
    active=1;
}
static int decimal(const char *p,unsigned *out){
    unsigned n=0;
    if(!*p)return 0;
    while(*p){
        if(*p<'0'||*p>'9'||n>1000000)return 0;
        n=n*10+*p++-'0';
    }
    *out=n;return 1;
}
// Optional read-only host stream, never used to change device configuration.
// Ignore malformed, stale, or unrelated adapter reports.
static void report(Stats *s,char *line){
    char *fields[7]={line};unsigned count=1;
    for(char *p=line;*p;p++)if(*p=='|'){
        if(count==7)return;
        *p=0;fields[count++]=p+1;
    }
    if(count!=7)return;
    unsigned i=0;
    while(fields[0][i] && fields[0][i]==s->gpuModel[i])i++;
    if(!i || fields[0][i] || s->gpuModel[i])return;
    unsigned pct,used,total,temp;
    if(!decimal(fields[1],&pct)||pct>100||!decimal(fields[2],&used)||
       !decimal(fields[3],&total)||!total||used>total||!decimal(fields[4],&temp)||temp>200)return;
    s->hostGpuPct=pct;s->hostUsedMiB=used;s->hostVramMiB=total;s->hostTemp=temp;
    trim(s->driverVersion,fields[5],sizeof s->driverVersion);
    trim(s->gpuBus,fields[6],sizeof s->gpuBus);
    if(!s->hostSample)logline("GPU telemetry connected");
    s->hostSample=1;lastReport=ticks;
}
void hw_poll(Stats *s){
    static char buf[160];static unsigned n;
    if(!active)return;
    for(int j=0;j<32 && (inb(COM2+5)&1);j++){
        unsigned char c=inb(COM2);
        if(c=='\n'){if(n<sizeof buf){buf[n]=0;report(s,buf);}n=0;}
        else if(c>=32 && c<127 && n<sizeof buf)buf[n++]=c;
    }
    if(ticks-lastReport>350)s->hostSample=0;
}
