#include "statky_api.h"
void app(void){
    stk_println("Statky SDK 控制台程序");
    stk_print("共享库 statky.slib: ");
    stk_println(stk_api() ? "已加载，ABI 1.0" : "未加载");
    char msg[64]="系统时间 tick = ";
    u32 t=stk_ticks();
    int n=0;while(msg[n])n++;
    char tmp[12];int k=11;tmp[k]=0;
    do{tmp[--k]=(char)('0'+t%10);t/=10;}while(t&&k>0);
    for(int i=k;tmp[i] && n<62;i++)msg[n++]=tmp[i];
    msg[n]=0;
    stk_println(msg);
    stk_exit();
}
