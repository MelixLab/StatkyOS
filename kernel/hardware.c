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
static void pci_address(char *dest,unsigned slot){
    const char *hex="0123456789abcdef";
    trim(dest,"00:00.0",8);
    dest[3]=hex[slot>>7];dest[4]=hex[(slot>>3)&15];dest[6]=hex[slot&7];
}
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
    pci_address(s->gpuBus,video.pciSlot);
    if(gpu_ready)pci_address(s->renderBus,gpu_slot);
}
