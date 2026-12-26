// Sample package: no font dependency (so it stays small enough for a .pkg).
#include "ui.h"
static u32 *const surface=(void*)PKGSURF;
void app(void){
    target(surface,PKGW,PKGH);
    for(;;){
        box(0,0,PKGW,PKGH,0,0xfbfcfe);
        box(60,50,PKGW-120,50,12,0x0067c0);
        box(60,120,PKGW-120,120,12,0xeef1f6);
        call(COMMIT,(u32)surface);
        call(WAIT,0);
    }
}
