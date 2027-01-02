// Minimal IPv4 TCP/UDP client stack for Linux x86-64 programs. The NIC is
// shared with NetSvc: frames this stack does not recognise are queued and
// handed back through the NETTX receive path. QEMU's user network uses the
// conventional 10.0.2.0/24 configuration; no DHCP is needed for client use.
enum { LN_SOCKS=8, LN_BUF=16384, LN_FQUEUE=24, LN_ARP=8 };
enum { LN_FREE=0, LN_SYN=1, LN_EST=2, LN_CWAIT=3, LN_SHUT=4, LN_FAIL=5 };
enum { LN_IP=0x0a00020fu, LN_GW=0x0a000202u, LN_DNS=0x0a000203u };
typedef struct {
    u8 used,type,state,eof,err,retries,macok;
    u16 lport,rport;
    u32 rip,seq,rcv_nxt,retry_at;
    u16 rxlen;
    u8 mac[6];
    u16 plen,pport;
    u32 pip;
    u8 pbuf[1200];
} LnSock;
static LnSock ln_socks[LN_SOCKS];
static u8 ln_buf[LN_SOCKS][LN_BUF] __attribute__((section(".lnbss")));
static u8 ln_q[LN_FQUEUE][1600] __attribute__((section(".lnbss")));
static u16 ln_qlen[LN_FQUEUE];
static unsigned ln_qh,ln_qt,ln_qn,ln_next_port=41000;
static struct { u32 ip; u8 mac[6],ok; } ln_arp[LN_ARP];
static unsigned ln_arp_next;
static u8 ln_seg[1480],ln_frame[1600],ln_rxframe[1600];
static u16 ln_be16(const u8 *p){return (u16)((p[0]<<8)|p[1]);}
static u32 ln_be32(const u8 *p){return ((u32)p[0]<<24)|((u32)p[1]<<16)|((u32)p[2]<<8)|p[3];}
static void ln_put16(u8 *p,u16 v){p[0]=(u8)(v>>8);p[1]=(u8)v;}
static void ln_put32(u8 *p,u32 v){p[0]=(u8)(v>>24);p[1]=(u8)(v>>16);p[2]=(u8)(v>>8);p[3]=(u8)v;}
static void ln_mac(u8 *d,const u8 *s){for(unsigned i=0;i<6;i++)d[i]=s[i];}
static void ln_csum_add(u32 *sum,const u8 *p,unsigned n){
    while(n>1){*sum+=ln_be16(p);p+=2;n-=2;}
    if(n)*sum+=(u16)(p[0]<<8);
}
static u16 ln_csum_fin(u32 s){while(s>>16)s=(s&0xffff)+(s>>16);return (u16)~s;}
static int ln_find_mac(u32 ip,u8 *mac){
    for(unsigned i=0;i<LN_ARP;i++)if(ln_arp[i].ok && ln_arp[i].ip==ip){ln_mac(mac,ln_arp[i].mac);return 1;}
    return 0;
}
static void ln_ether(u8 *f,const u8 *dst,u16 type){
    ln_mac(f,dst);ln_mac(f+6,net.mac);ln_put16(f+12,type);
}
static void ln_arp_send(u32 ip){
    u8 *f=ln_frame;for(unsigned i=0;i<60;i++)f[i]=0;
    static const u8 bc[6]={255,255,255,255,255,255};
    ln_ether(f,bc,0x0806);ln_put16(f+14,1);ln_put16(f+16,0x0800);f[18]=6;f[19]=4;
    ln_put16(f+20,1);ln_mac(f+22,net.mac);ln_put32(f+28,LN_IP);
    ln_mac(f+32,0);ln_put32(f+38,ip);if(net.send)net.send(f,60);
}
static u32 ln_route(u32 ip){return ((ip>>8)==(LN_IP>>8))?ip:LN_GW;}
static void ln_tx_ip(u32 rip,const u8 *dst_mac,u8 proto,const u8 *body,unsigned blen);
static void ln_arp_send(u32 ip);
static void ln_arp_note(u32 ip,const u8 *mac){
    unsigned at=LN_ARP;for(unsigned i=0;i<LN_ARP;i++){if(ln_arp[i].ok && ln_arp[i].ip==ip)at=i;else if(at==LN_ARP && !ln_arp[i].ok)at=i;}
    if(at==LN_ARP)at=ln_arp_next++%LN_ARP;
    ln_arp[at].ip=ip;ln_mac(ln_arp[at].mac,mac);ln_arp[at].ok=1;
    // Flush one UDP datagram per socket that was waiting for this ARP entry.
    for(unsigned k=0;k<LN_SOCKS;k++){
        LnSock *s=&ln_socks[k];if(!s->used || !s->plen || s->pip!=ip)continue;
        u8 *seg=ln_seg;unsigned len=s->plen;
        for(unsigned i=0;i<8;i++)seg[i]=0;
        ln_put16(seg,s->lport);ln_put16(seg+2,s->pport);ln_put16(seg+4,(u16)(8+len));
        for(unsigned i=0;i<len;i++)seg[8+i]=s->pbuf[i];
        u32 sum=0;u8 ph[12];ln_put32(ph,LN_IP);ln_put32(ph+4,ip);ph[8]=0;ph[9]=17;ln_put16(ph+10,(u16)(8+len));
        ln_csum_add(&sum,ph,12);ln_csum_add(&sum,seg,8+len);u16 ck=ln_csum_fin(sum);if(!ck)ck=0xffff;ln_put16(seg+6,ck);
        ln_tx_ip(ip,mac,17,seg,8+len);s->plen=0;
    }
}
static void ln_arp_send(u32 ip);
static int ln_foreign_push(const u8 *f,unsigned n){
    if(ln_qn>=LN_FQUEUE)return 0;
    for(unsigned i=0;i<n;i++)ln_q[ln_qt][i]=f[i];
    ln_qlen[ln_qt]=(u16)n;ln_qt=(ln_qt+1)%LN_FQUEUE;ln_qn++;return 1;
}
static int ln_foreign_pop(u8 *out,unsigned cap){
    if(!ln_qn)return 0;
    unsigned n=ln_qlen[ln_qh];if(n>cap)n=cap;
    for(unsigned i=0;i<n;i++)out[i]=ln_q[ln_qh][i];
    ln_qh=(ln_qh+1)%LN_FQUEUE;ln_qn--;return (int)n;
}
static void ln_wake(void){
    for(unsigned t=0;t<COUNT;t++){
        if(!tasks[t].alive || !tasks[t].sleeping || wait_kind[t]!=9 || !tasks[t].saved)continue;
        tasks[t].saved->ip-=2;tasks[t].saved->rax=retry_nr[t];tasks[t].sleeping=0;wait_kind[t]=0;
    }
}
static LnSock *ln_get(unsigned k){return k<LN_SOCKS && ln_socks[k].used?&ln_socks[k]:0;}
static int ln_readable(LnSock *s){return s->rxlen || s->eof || s->err || s->state==LN_FAIL || s->state==LN_CWAIT || s->state==LN_SHUT;}
static int ln_writable(LnSock *s){return s->type==2 || s->state==LN_EST || s->err || s->state==LN_FAIL;}
static int ln_any(void){for(unsigned i=0;i<LN_SOCKS;i++)if(ln_socks[i].used)return 1;return 0;}
static void ln_tx_ip(u32 rip,const u8 *dst_mac,u8 proto,const u8 *body,unsigned blen){
    u8 *f=ln_frame;if(blen+34>1600)return;
    ln_ether(f,dst_mac,0x0800);
    u8 *ip=f+14;for(unsigned i=0;i<20;i++)ip[i]=0;
    ip[0]=0x45;ln_put16(ip+2,(u16)(20+blen));ln_put16(ip+4,(u16)(0x1234));ip[8]=64;ip[9]=proto;
    ln_put32(ip+12,LN_IP);ln_put32(ip+16,rip);ln_put16(ip+10,0);
    u32 s=0;ln_csum_add(&s,ip,20);ln_put16(ip+10,ln_csum_fin(s));
    for(unsigned i=0;i<blen;i++)ip[20+i]=body[i];
    if(net.send)net.send(f,34+blen);
}
static void ln_tcp_out(LnSock *s,u8 flags,const u8 *data,unsigned dlen){
    u8 *seg=ln_seg;
    unsigned hl=(flags&2)?24:20;if(dlen+hl>sizeof seg)dlen=sizeof seg-hl;
    for(unsigned i=0;i<hl;i++)seg[i]=0;
    ln_put16(seg,s->lport);ln_put16(seg+2,s->rport);ln_put32(seg+4,s->seq);ln_put32(seg+8,s->rcv_nxt);
    seg[12]=(u8)((hl/4)<<4);seg[13]=flags;ln_put16(seg+14,64240);
    if(hl==24){seg[20]=2;seg[21]=4;ln_put16(seg+22,1460);}
    for(unsigned i=0;i<dlen;i++)seg[hl+i]=data[i];
    u32 sum=0;u8 ph[12];ln_put32(ph,LN_IP);ln_put32(ph+4,s->rip);ph[8]=0;ph[9]=6;ln_put16(ph+10,(u16)(hl+dlen));
    ln_csum_add(&sum,ph,12);ln_csum_add(&sum,seg,hl+dlen);ln_put16(seg+16,ln_csum_fin(sum));
    u32 hop=ln_route(s->rip);u8 mac[6];
    if(!ln_find_mac(hop,mac)){ln_arp_send(hop);return;}
    ln_tx_ip(s->rip,mac,6,seg,hl+dlen);
    (void)s;
}
static void ln_tcp_in(LnSock *s,u32 seq,u8 flags,const u8 *p,unsigned n){
    if(flags&4){s->state=LN_FAIL;s->err=104;ln_wake();return;}
    if(s->state==LN_SYN)return;
    if(n){
        if(seq<s->rcv_nxt){unsigned skip=s->rcv_nxt-seq;if(skip>=n)return;p+=skip;n-=skip;seq=s->rcv_nxt;}
        if(seq==s->rcv_nxt){
            unsigned room=LN_BUF-s->rxlen;if(room>n)room=n;
            for(unsigned i=0;i<room;i++)ln_buf[s-ln_socks][s->rxlen+i]=p[i];
            s->rxlen=(u16)(s->rxlen+room);s->rcv_nxt+=room;ln_tcp_out(s,0x10,0,0);ln_wake();
        }
    }
    if(flags&1){
        s->rcv_nxt++;s->eof=1;if(s->state==LN_EST)s->state=LN_CWAIT;ln_tcp_out(s,0x10,0,0);ln_wake();
    }
}
static int ln_input(const u8 *f,unsigned n){
    if(n<14)return 0;
    u16 et=ln_be16(f+12);
    if(et==0x0806 && n>=42){
        if(ln_be16(f+20)!=2)return 0;
        ln_arp_note(ln_be32(f+28),f+22);return 0;
    }
    if(et!=0x0800 || n<34)return 0;
    const u8 *ip=f+14;unsigned ihl=(ip[0]&15)*4,tot=ln_be16(ip+2);
    if(ihl<20 || tot<ihl || 14+tot>n)return 0;
    u32 src=ln_be32(ip+12),dst=ln_be32(ip+16);
    if(dst!=LN_IP && dst!=0xffffffffu)return 0;
    const u8 *p=ip+ihl;unsigned plen=tot-ihl;
    if(ip[9]==6 && plen>=20){
        u16 sport=ln_be16(p),dport=ln_be16(p+2);u32 seq=ln_be32(p+4),ack=ln_be32(p+8);
        unsigned off=(p[12]>>4)*4;if(off<20 || off>plen)return 0;
        u8 flags=p[13];
        for(unsigned k=0;k<LN_SOCKS;k++){
            LnSock *s=&ln_socks[k];if(!s->used || s->type!=1 || s->lport!=dport)continue;
            if(s->rip!=src || (s->rport && s->rport!=sport))continue;
            if(s->state==LN_SYN){
                if((flags&0x12)==0x12 && ack==s->seq+1){
                    s->rport=sport;s->rcv_nxt=seq+1;s->seq=ack;s->state=LN_EST;s->retries=0;ln_tcp_out(s,0x10,0,0);ln_wake();
                }
            }else ln_tcp_in(s,seq,flags,p+off,plen-off);
            return 1;
        }
    }else if(ip[9]==17 && plen>=8){
        u16 sport=ln_be16(p),dport=ln_be16(p+2);unsigned ulen=ln_be16(p+4);if(ulen<8 || ulen>plen)return 0;
        for(unsigned k=0;k<LN_SOCKS;k++){
            LnSock *s=&ln_socks[k];if(!s->used || s->type!=2 || s->lport!=dport)continue;
            if(s->rip && (s->rip!=src || s->rport!=sport))continue;
            s->rip=src;s->rport=sport;
            unsigned room=LN_BUF-s->rxlen,dn=ulen-8;if(room>dn)room=dn;
            for(unsigned i=0;i<room;i++)ln_buf[k][s->rxlen+i]=p[8+i];
            s->rxlen=(u16)(s->rxlen+room);ln_wake();return 1;
        }
    }
    return 0;
}
// Drain the NIC, deliver our packets, and retain everything else for NetSvc.
static void ln_pump(void){
    if(!ln_any() || !net.recv)return;
    u8 *f=ln_rxframe;
    for(unsigned spin=0;spin<32;spin++){
        int n=net.recv(f,1600);if(n<=0)break;
        if(!ln_input(f,(unsigned)n))ln_foreign_push(f,(unsigned)n);
    }
}
static int ln_netrecv(u8 *out,unsigned cap){
    if(!ln_any())return net.recv?net.recv(out,cap):0;
    ln_pump();return ln_foreign_pop(out,cap);
}
static void ln_service(void){
    if(!ln_any())return;
    ln_pump();
    for(unsigned k=0;k<LN_SOCKS;k++){
        LnSock *s=&ln_socks[k];if(!s->used || s->type!=1 || s->state!=LN_SYN)continue;
        if((int)(ticks-s->retry_at)>=0){
            if(s->retries>=5){s->state=LN_FAIL;s->err=110;ln_wake();continue;}
            s->retries++;s->retry_at=ticks+100;ln_tcp_out(s,2,0,0);
        }
    }
}
static int ln_free_slot(void){for(unsigned i=0;i<LN_SOCKS;i++)if(!ln_socks[i].used)return (int)i;return -1;}
static u16 ln_port(void){
    for(unsigned tries=0;tries<200;tries++){
        u16 p=(u16)ln_next_port++;if(ln_next_port>60000)ln_next_port=41000;
        int busy=0;for(unsigned i=0;i<LN_SOCKS;i++)if(ln_socks[i].used && ln_socks[i].lport==p)busy=1;
        if(!busy)return p;
    }
    return 41000;
}
static int ln_socket(unsigned type){
    if(type!=1 && type!=2)return -94;
    int k=ln_free_slot();if(k<0)return -24;
    for(unsigned i=0;i<sizeof(LnSock);i++)((u8*)&ln_socks[k])[i]=0;
    ln_socks[k].used=1;ln_socks[k].type=(u8)type;ln_socks[k].lport=ln_port();ln_socks[k].state=LN_FREE;
    ln_arp_send(LN_GW);
    return linux_fd_install(MM(current),(LinuxFile){(unsigned)k,0,1,0,11,1,0,0,0});
}
static int ln_parse_addr(u64 ptr,u64 len,u32 *ip,u16 *port){
    if(len<16 || !linux_range(ptr,16,0))return -22;
    u8 *p=(u8*)ptr;if(ln_be16(p)!=2)return -97;
    *port=ln_be16(p+2);*ip=ln_be32(p+4);return 0;
}
static void ln_block(u64 nr,int flags){
    if(flags&0x40)return;
    retry_nr[current]=nr;wait_kind[current]=9;tasks[current].sleeping=1;
}
static s64 ln_connect(LinuxFile *fd,u64 addr,u64 len){
    LnSock *s=ln_get(fd->inode);if(!s)return -9;
    u32 ip;u16 port;int rc=ln_parse_addr(addr,len,&ip,&port);if(rc)return rc;
    if(!ip || !port)return -101;
    if(s->type==2){s->rip=ip;s->rport=port;s->state=LN_EST;return 0;}
    if(s->state==LN_EST)return -106;
    if(s->state!=LN_SYN){
        s->rip=ip;s->rport=port;s->seq=(u32)(ticks*2654435761u+0x12345678u+fd->inode*997u);
        s->rcv_nxt=0;s->state=LN_SYN;s->retries=0;s->retry_at=ticks+100;ln_tcp_out(s,2,0,0);
    }
    if(fd->nonblock)return -115;
    if(s->state==LN_EST)return 0;
    if(s->state==LN_FAIL)return -s->err?s->err:-111;
    ln_block(42,0);return 0;
}
static s64 ln_recv(LinuxFile *fd,u64 ptr,u64 len,u64 flags,u64 src,u64 slen,u64 nr){
    LnSock *s=ln_get(fd->inode);if(!s)return -9;
    if(!len)return 0;
    if(!linux_range(ptr,len,1))return -14;
    if(!s->rxlen){
        if(s->err)return -s->err;
        if(s->eof || s->state==LN_CWAIT || s->state==LN_SHUT)return 0;
        if(s->state==LN_FAIL)return -s->err?s->err:-104;
        if(fd->nonblock || (flags&0x40))return -11;
        ln_block(nr?nr:45,0);return 0;
    }
    u64 n=len<s->rxlen?len:s->rxlen;
    unsigned k=fd->inode;
    for(u64 i=0;i<n;i++)((u8*)ptr)[i]=ln_buf[k][i];
    for(unsigned i=(unsigned)n;i<s->rxlen;i++)ln_buf[k][i-(unsigned)n]=ln_buf[k][i];
    s->rxlen=(u16)(s->rxlen-n);
    if(src){
        if(!linux_range(src,16,1) || !slen || !linux_range(slen,4,1))return -14;
        u8 *p=(u8*)src;for(unsigned i=0;i<16;i++)p[i]=0;ln_put16(p,2);ln_put16(p+2,s->rport);ln_put32(p+4,s->rip);*(u32*)slen=16;
    }
    return (s64)n;
}
static s64 ln_sendto(LinuxFile *fd,u64 ptr,u64 len,u64 flags,u64 dest,u64 dlen){
    LnSock *s=ln_get(fd->inode);if(!s)return -9;
    if(flags&~0x4040ull)return -95;
    if(s->type==1){
        if(s->state==LN_SYN){if(fd->nonblock)return -11;ln_block(44,flags);return 0;}
        if(s->state!=LN_EST)return s->err?-s->err:-32;
        if(!linux_range(ptr,len,0))return -14;
        u32 total=0;
        while(total<len){
            unsigned chunk=(unsigned)(len-total);if(chunk>1400)chunk=1400;
            ln_tcp_out(s,0x18,(u8*)ptr+total,chunk);s->seq+=chunk;total+=chunk;
        }
        return total;
    }
    u32 ip=s->rip;u16 port=s->rport;
    if(dest){int rc=ln_parse_addr(dest,dlen,&ip,&port);if(rc)return rc;}
    if(!ip || !port)return -89;
    if(!linux_range(ptr,len,0))return -14;
    if(len>1472)len=1472;
    u8 *seg=ln_seg;u8 mac[6];
    if(len>1200)len=1200;
    if(!ln_find_mac(ln_route(ip),mac)){
        s->pip=ip;s->pport=port;s->plen=(u16)len;for(unsigned i=0;i<len;i++)s->pbuf[i]=((u8*)ptr)[i];
        ln_arp_send(ln_route(ip));return (s64)len;
    }
    for(unsigned i=0;i<8;i++)seg[i]=0;
    ln_put16(seg,s->lport);ln_put16(seg+2,port);ln_put16(seg+4,(u16)(8+len));
    for(u64 i=0;i<len;i++)seg[8+i]=((u8*)ptr)[i];
    u32 sum=0;u8 ph[12];ln_put32(ph,LN_IP);ln_put32(ph+4,ip);ph[8]=0;ph[9]=17;ln_put16(ph+10,(u16)(8+len));
    ln_csum_add(&sum,ph,12);ln_csum_add(&sum,seg,8+len);u16 ck=ln_csum_fin(sum);if(!ck)ck=0xffff;ln_put16(seg+6,ck);
    ln_tx_ip(ip,mac,17,seg,8+(unsigned)len);
    return (s64)len;
}
