#include "statky_api.h"
#define SK_BUNDLE_VADDR 0x04080000u
void app(void){
    SkBundle *b=(SkBundle*)SK_BUNDLE_VADDR;
    if(!stk_api())for(;;)stk_wait(0);
    u32 sum=0;
    for(u32 i=1;i<=100;i++)sum+=i;
    (void)sum;
    (void)b;
    stk_exit();
    for(;;)stk_wait(0);
}
