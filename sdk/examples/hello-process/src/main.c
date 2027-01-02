#include "statky_api.h"
/* Headless program: neither a window nor terminal output. Uses only the shared
 * library ABI and exits cleanly through the kernel EXIT service. */
void app(void){
    u32 sum=0;
    for(u32 i=1;i<=100;i++)sum+=i;
    (void)sum;
    stk_exit();
}
