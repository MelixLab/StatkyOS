#include "statky_api.h"
extern SkDesign g_design;
static void on_event(SkDesign *d,u32 id,u32 ev,void *user){
    (void)user;
    /* Backend event hook generated apps can extend. Built-in widget actions
     * (弹窗/递增/切换/关闭) are executed by statky.slib after this returns. */
    if(ev==SK_EV_KEY && id==2){
        /* id 2 is the input widget in design.json. */
        (void)d;
    }
}
void app(void){
    if(!stk_api())stk_exit();
    stk_run(&g_design,on_event,0);
    stk_exit();
}
