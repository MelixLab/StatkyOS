#include "statky_api.h"
#define SK_BUNDLE_VADDR 0x04080000u
static void putnum(u32 v){
    char buf[12];int k=11;buf[k]=0;
    do{buf[--k]=(char)('0'+(v%10u));v/=10u;}while(v && k>0);
    stk_println(buf+k);
}
void app(void){
    SkBundle *b=(SkBundle*)SK_BUNDLE_VADDR;
    if(!stk_api())for(;;)stk_wait(0);
    if(b->magic==SK_BUNDLE_MAGIC && b->design.magic==SK_DESIGN_MAGIC){
        stk_println(b->design.title[0]?b->design.title:"Statky IDE 终端程序");
        stk_print("statky.slib ABI 1.0 · 系统时间 tick = ");
        putnum(stk_ticks());
    }else{
        stk_println("Statky IDE 终端程序");
    }
    stk_exit();
    for(;;)stk_wait(0);
}
