#include "../abi.h"
// Dedicated recovery service. Only the kernel can mark a target eligible.
void app(void){
    Stats s;
    for(;;){
        if(!call(QUERY,(u32)&s)){
            for(unsigned i=0;i<7;i++)
                if(i!=4 && ((s.late|s.failed)&(1u<<i)))call(RECOVER,i);
        }
        call(WAIT,0);
    }
}
