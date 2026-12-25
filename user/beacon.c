#include "../abi.h"
// Dedicated recovery service. Only the kernel can mark a target eligible.
// Applications that crash or hang wait for the user's decision in Prism;
// Beacon only brings back the compositor itself.
void app(void){
    Stats s;
    for(;;){
        if(!call(QUERY,(u32)&s)){
            if((s.late|s.failed)&1u)call(RECOVER,0);
        }
        call(WAIT,0);
    }
}
