// NetSvc.stx — user-mode network service host (slot SVC_SLOT, SYSTEM level).
// It owns the only path from programs to the NIC: clients submit a NetReq
// through the kernel mailbox (NETREQ), this service performs the work by
// asking the kernel network driver (NETTX/NETINFO) and posts the reply
// (NETREPLY). It also syncs the Internet clock at start-up (NETSETTIME) and
// re-syncs periodically.
#include "ui.h"

static void sync_time(void){
    // Ask the kernel driver to poll NTP; publish the result so Stats.netTime
    // works for every program (taskbar clock, tray panel, ...).
    NetReq r;
    r.op=NET_OP_TIME;r.ip=0;r.result=0;r.value=0;r.text[0]=0;
    if(call(NETTX,(u32)&r)==0 && r.result && r.value){
        call(NETSETTIME,r.value);
    }
}

void app(void){
    sync_time();
    unsigned lastSync=call(TIME,0);
    for(;;){
        // Handle client requests from the kernel mailbox.
        NetReq req;
        if(call(NETPOLL,(u32)&req)==1){
            NetReq rep;
            rep.op=req.op;rep.ip=req.ip;rep.result=-1;rep.value=0;rep.text[0]=0;
            if(req.op==NET_OP_TIME){
                // Always return current local time; the kernel tracks the clock.
                NetInfo ni;
                ni.present=0;ni.link=0;ni.speed=0;ni.timeOk=0;ni.localTime=0;ni.ip=0;ni.gw=0;
                for(int k=0;k<6;k++)ni.mac[k]=0;
                call(NETINFO,(u32)&ni);
                rep.result=ni.timeOk?1:0;
                rep.value=ni.localTime;
            }else if(req.op==NET_OP_PING){
                NetInfo ni;
                ni.present=0;ni.link=0;ni.speed=0;ni.timeOk=0;ni.localTime=0;ni.ip=0;ni.gw=0;
                for(int k=0;k<6;k++)ni.mac[k]=0;
                call(NETINFO,(u32)&ni);
                rep.result=ni.present?1:0;
                rep.value=ni.speed;
            }else if(req.op==NET_OP_DNS){
                // Resolve the hostname through the kernel network driver.
                NetReq q;
                q.op=NET_OP_DNS;q.ip=0;q.result=0;q.value=0;q.text[0]=0;
                for(int k=0;k<27;k++)q.text[k]=req.text[k];
                q.text[27]=0;
                if(call(NETTX,(u32)&q)==0){rep.result=q.result;rep.value=q.value;}
            }
            call(NETREPLY,(u32)&rep);
        }
        // Periodic re-sync every 30 minutes (ticks are 10 ms each).
        unsigned now=call(TIME,0);
        if(now-lastSync>1500*100*60*30){
            lastSync=now;
            sync_time();
        }
        call(WAIT,0);
    }
}
