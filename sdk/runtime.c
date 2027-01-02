/* Generic GUI runtime emitted by Statky Studio. It reads the compiled design
 * bundle placed at image offset 0x80000 (virtual 0x04080000) and runs it on
 * top of statky.slib. */
#include "statky_api.h"
#define SK_BUNDLE_VADDR 0x04080000u
void app(void){
    SkBundle *b=(SkBundle*)SK_BUNDLE_VADDR;
    if(!stk_api())for(;;)stk_wait(0);
    if(b->magic!=SK_BUNDLE_MAGIC || b->design.magic!=SK_DESIGN_MAGIC){
        stk_dialog("Statky 运行时","设计数据无效。",1);
        stk_exit();
    }
    stk_run(&b->design,0,0);
    stk_exit();
    for(;;)stk_wait(0);
}
