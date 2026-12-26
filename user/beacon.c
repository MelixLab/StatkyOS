#include "../abi.h"
// The supervisor heartbeat remains independent of user recovery decisions.
void app(void){
    for(;;)call(WAIT,0);
}
