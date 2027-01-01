// NetSvc.stx ? user-mode network service host (slot SVC_SLOT, SYSTEM level).
// The kernel NIC driver only moves raw Ethernet frames; this service owns the
// whole IPv4 stack used by StatkyOS: DHCP lease acquisition, ARP, DNS over
// UDP, a small TCP client and an HTTP/1.0 page fetcher.  All waits are done
// with the timeout form of WAIT, so the desktop keeps animating while a page
// is loading.
#include "ui.h"
#include "inflate.h"

#define PKT_MAX 1600
#define HTTP_RAW_MAX 524288

static u8 rxp[PKT_MAX];
static u8 frame_out[PKT_MAX];
static u8 ip_buf[1500];
static u8 udp_buf[1500];
static u8 tcp_buf[1500];
static u8 http_raw[HTTP_RAW_MAX];
static unsigned http_raw_len;
static u8 dec_buf[HTTP_RAW_MAX];
static u8 tls_raw[HTTP_RAW_MAX];static int http_final_secure;
static unsigned tls_raw_len;
static int tls_mode;

static int net_ready;                 // DHCP finished, IP configured
static u8 my_mac[6];
static u32 my_ip,netmask,gw_ip,dns_ip;

static u32 arp_ip[8]; static u8 arp_mac[8][6]; static int arp_used[8];
static u32 arp_want; static int arp_got; static u8 arp_got_mac[6];

static u32 dhcp_xid,dhcp_offer_ip,dhcp_server,dhcp_mask,dhcp_gw,dhcp_dns;
static int dhcp_offer_ok,dhcp_ack_ok;

static u16 dns_txid,dns_lport; static int dns_done; static u32 dns_answer;

static int tcp_active,tcp_connected,tcp_closed,tcp_failed;
static u32 tcp_rip,tcp_seq,tcp_ack,tcp_rcv_nxt,tcp_snd_nxt,tcp_iss;
static u16 tcp_lport,tcp_rport;
static u8 tcp_peer_mac[6];

static char loc_buf[192]; static unsigned loc_len;
static u32 net_epoch;                 // monotonic id for unique ports / ISNs / txids

static void z(void *d,unsigned n){u8 *p=d;while(n--)*p++=0;}
static void mc(void *d,const void *s,unsigned n){u8 *a=d;const u8 *b=s;while(n--)*a++=*b++;}
static void pump_frames(void);
static int net_ensure(void);
static int sl(const char *s){int n=0;while(s&&s[n])n++;return n;}
static int lc(int c){return c>='A'&&c<='Z'?c+32:c;}
static int sw(const char *s,const char *p){while(*p){if(*s++!=*p++)return 0;}return 1;}
static int ceq(const char *a,const char *b){while(*a&&*b){if(lc((unsigned char)*a)!=lc((unsigned char)*b))return 0;a++;b++;}return !*a&&!*b;}
static void scpy(char *d,int max,const char *s){int i=0;if(!s)s="";while(s[i]&&i<max-1){d[i]=s[i];i++;}d[i]=0;}
static void scat(char *d,int max,const char *s){int k=sl(d);while(*s&&k<max-1)d[k++]=*s++;d[k]=0;}

static u16 g16(const u8 *p){return (u16)(((u16)p[0]<<8)|p[1]);}
static u32 g32(const u8 *p){return ((u32)p[0]<<24)|((u32)p[1]<<16)|((u32)p[2]<<8)|p[3];}
static void p16(u8 *p,u16 v){p[0]=(u8)(v>>8);p[1]=(u8)v;}
static void p32(u8 *p,u32 v){p[0]=(u8)(v>>24);p[1]=(u8)(v>>16);p[2]=(u8)(v>>8);p[3]=(u8)v;}
static u32 ip4(unsigned a,unsigned b,unsigned c,unsigned d){return (a<<24)|(b<<16)|(c<<8)|d;}
static u32 ip_bytes(const u8 *p){return ((u32)p[0]<<24)|((u32)p[1]<<16)|((u32)p[2]<<8)|p[3];}
static void put_ip(u8 *p,u32 ip){p[0]=(u8)(ip>>24);p[1]=(u8)(ip>>16);p[2]=(u8)(ip>>8);p[3]=(u8)ip;}

static void nr_clear(NetReq *r){z(r,sizeof(*r));}

// ---- raw NIC access (NETTX op SEND / RECV) -------------------------------
static int nic_send(const u8 *f,unsigned n){
    NetReq r;nr_clear(&r);r.op=NET_OP_SEND;r.buf=(u32)f;r.len=n;
    call(NETTX,(u32)&r);
    return r.result?1:0;
}
static int nic_recv(u8 *f,unsigned cap){
    NetReq r;nr_clear(&r);r.op=NET_OP_RECV;r.buf=(u32)f;r.cap=cap;
    call(NETTX,(u32)&r);
    return r.result?(int)r.len:0;
}

static u16 csum_finish(u32 sum){while(sum>>16)sum=(sum&0xffff)+(sum>>16);return (u16)~sum;}
static u16 csum_buf(const u8 *p,unsigned n){
    u32 s=0;for(unsigned i=0;i+1<n;i+=2)s+=((u32)p[i]<<8)|p[i+1];
    if(n&1)s+=(u32)p[n-1]<<8;
    return csum_finish(s);
}

// ---- ARP cache ------------------------------------------------------------
static int arp_lookup(u32 ip,u8 *mac){
    for(int i=0;i<8;i++)if(arp_used[i]&&arp_ip[i]==ip){mc(mac,arp_mac[i],6);return 1;}
    return 0;
}
static void arp_put(u32 ip,const u8 *mac){
    if(!ip||ip==0xffffffffu)return;
    int slot=-1;
    for(int i=0;i<8;i++){
        if(arp_used[i]&&arp_ip[i]==ip){mc(arp_mac[i],mac,6);return;}
        if(!arp_used[i]&&slot<0)slot=i;
    }
    if(slot<0)slot=0;
    arp_used[slot]=1;arp_ip[slot]=ip;mc(arp_mac[slot],mac,6);
}

// ---- Ethernet / IPv4 / UDP builders --------------------------------------
static int eth_send(const u8 *dst,u16 type,const u8 *payload,unsigned plen){
    if(plen>1580)return 0;
    mc(frame_out,dst,6);mc(frame_out+6,my_mac,6);
    p16(frame_out+12,type);
    mc(frame_out+14,payload,plen);
    unsigned total=14+plen;
    if(total<60){z(frame_out+total,60-total);total=60;}
    return nic_send(frame_out,total);
}
static int send_ip(const u8 *dmac,u32 dip,u8 proto,const u8 *pay,unsigned plen){
    if(plen>1480)return 0;
    z(ip_buf,20);
    unsigned total=20+plen;
    ip_buf[0]=0x45;ip_buf[1]=0;
    p16(ip_buf+2,(u16)total);
    static u16 ipid=1;p16(ip_buf+4,ipid++);
    ip_buf[6]=0x40;ip_buf[7]=0;ip_buf[8]=64;ip_buf[9]=proto;
    put_ip(ip_buf+12,my_ip);put_ip(ip_buf+16,dip);
    p16(ip_buf+10,csum_buf(ip_buf,20));
    mc(ip_buf+20,pay,plen);
    return eth_send(dmac,0x0800,ip_buf,total);
}
static int send_udp(const u8 *dmac,u32 dip,u16 sport,u16 dport,const u8 *data,unsigned dlen){
    if(dlen>1460)return 0;
    p16(udp_buf,sport);p16(udp_buf+2,dport);p16(udp_buf+4,(u16)(8+dlen));p16(udp_buf+6,0);
    mc(udp_buf+8,data,dlen);
    return send_ip(dmac,dip,17,udp_buf,8+dlen);
}
static void send_arp_packet(u16 op,const u8 *dmac,const u8 *tha,u32 tpa){
    u8 a[28];z(a,sizeof a);
    p16(a,1);p16(a+2,0x0800);a[4]=6;a[5]=4;p16(a+6,op);
    mc(a+8,my_mac,6);put_ip(a+14,my_ip);
    if(tha)mc(a+18,tha,6);else z(a+18,6);
    put_ip(a+24,tpa);
    eth_send(dmac,0x0806,a,28);
}
static void arp_request(u32 ip){
    u8 b[6];for(int i=0;i<6;i++)b[i]=0xff;
    arp_want=ip;arp_got=0;
    send_arp_packet(1,b,0,ip);
}
static int arp_resolve(u32 ip,u8 *out){
    if(arp_lookup(ip,out))return 1;
    pump_frames();                 // clear stale idle traffic before sending
    for(int attempt=0;attempt<5;attempt++){
        arp_request(ip);
        for(int i=0;i<24;i++){
            pump_frames();
            if(arp_got){mc(out,arp_got_mac,6);return 1;}
            call(WAIT,1);
        }
    }
    return 0;
}

// ---- DHCP client ----------------------------------------------------------
static void dhcp_send(u8 type){
    static u8 d[320];
    z(d,300);
    d[0]=1;d[1]=1;d[2]=6;d[3]=0;
    p32(d+4,dhcp_xid);
    p16(d+10,0x8000);              // broadcast flag
    mc(d+28,my_mac,6);
    p32(d+236,0x63825363u);
    unsigned o=240;
    d[o++]=53;d[o++]=1;d[o++]=type;
    if(type==3){
        d[o++]=50;d[o++]=4;put_ip(d+o,dhcp_offer_ip);o+=4;
        u32 srv=dhcp_server?dhcp_server:dhcp_gw;
        if(srv){d[o++]=54;d[o++]=4;put_ip(d+o,srv);o+=4;}
    }
    d[o++]=55;d[o++]=3;d[o++]=1;d[o++]=3;d[o++]=6;
    d[o++]=255;
    u8 bm[6];for(int i=0;i<6;i++)bm[i]=0xff;
    send_udp(bm,0xffffffffu,68,67,d,300);
}
static void dhcp_parse(const u8 *d,unsigned len){
    if(len<244)return;
    if(d[0]!=2||d[1]!=1||d[2]!=6)return;
    if(g32(d+4)!=dhcp_xid)return;
    for(int i=0;i<6;i++)if(d[28+i]!=my_mac[i])return;
    if(g32(d+236)!=0x63825363u)return;
    u32 yi=ip_bytes(d+16);
    u32 mask=0,router=0,dns=0,server=0;
    unsigned o=240;int mt=0;
    while(o<len){
        u8 c=d[o++];if(c==0)continue;if(c==255)break;
        if(o>=len)break;u8 l=d[o++];if(o+l>len)break;
        if(c==53&&l>=1)mt=d[o];
        else if(c==1&&l>=4)mask=ip_bytes(d+o);
        else if(c==3&&l>=4)router=ip_bytes(d+o);
        else if(c==6&&l>=4)dns=ip_bytes(d+o);
        else if(c==54&&l>=4)server=ip_bytes(d+o);
        o+=l;
    }
    if(mt==2&&yi){
        dhcp_offer_ip=yi;dhcp_mask=mask?mask:ip4(255,255,255,0);
        dhcp_gw=router;dhcp_dns=dns;dhcp_server=server;
        dhcp_offer_ok=1;
    }else if(mt==5&&yi){
        dhcp_offer_ip=yi;dhcp_mask=mask?mask:ip4(255,255,255,0);
        if(router)dhcp_gw=router;if(dns)dhcp_dns=dns;if(server)dhcp_server=server;
        dhcp_ack_ok=1;
    }
}

// ---- DNS client -----------------------------------------------------------
static unsigned dns_skip_name(const u8 *p,unsigned len,unsigned o){
    int guard=0;
    while(o<len && guard++<128){
        u8 c=p[o];
        if(c==0)return o+1;
        if((c&0xc0)==0xc0)return o+2;
        if(c&0xc0)return len;
        o+=1+c;
    }
    return len;
}
static void dns_parse(const u8 *d,unsigned len){
    if(len<12)return;
    if(g16(d)!=dns_txid)return;
    unsigned fl=g16(d+2);
    if(!(fl&0x8000))return;        // response
    u32 ans=0;
    if((fl&0x000f)==0){
        unsigned qd=g16(d+4),an=g16(d+6);
        unsigned o=12;
        for(unsigned i=0;i<qd&&o<len;i++){
            o=dns_skip_name(d,len,o);
            if(o+4>len)break;o+=4;
        }
        for(unsigned i=0;i<an&&o<len;i++){
            o=dns_skip_name(d,len,o);
            if(o+10>len)break;
            u16 ty=g16(d+o);u16 cl=g16(d+o+2);u16 rl=g16(d+o+8);
            o+=10;
            if(o+rl>len)break;
            if(ty==1&&cl==1&&rl==4){ans=ip_bytes(d+o);break;}
            o+=rl;
        }
    }
    dns_answer=ans;dns_done=1;
}
static int parse_ip_literal(const char *s,u32 *out){
    u32 v=0;int parts=0,digits=0;unsigned n=0;
    while(*s){
        char c=*s++;
        if(c>='0'&&c<='9'){
            n=n*10+(unsigned)(c-'0');digits++;
            if(n>255||digits>3)return 0;
        }else if(c=='.'){
            if(!digits)return 0;
            v=(v<<8)|n;n=0;digits=0;parts++;
            if(parts>3)return 0;
        }else return 0;
    }
    if(!digits||parts!=3)return 0;
    v=(v<<8)|n;*out=v;return 1;
}
static int dns_resolve(const char *host,u32 *out){
    
    if(parse_ip_literal(host,out))return 1;
    if(sl(host)>=120){return 0;}
    if(!net_ensure()||!dns_ip){return 0;}
    u32 hop=((dns_ip&netmask)==(my_ip&netmask))?dns_ip:gw_ip;
    u8 mac[6];if(!arp_resolve(hop,mac)){return 0;}
    static u8 q[300];z(q,sizeof q);
    unsigned t=call(TIME,0);
    net_epoch++;
    dns_txid=(u16)(0x5100u+((t+net_epoch*13u^0x1a2bu)&0x0fffu));
    dns_lport=(u16)(39000u+((dns_txid+net_epoch*7u)&0x0fffu));
    p16(q,dns_txid);p16(q+2,0x0100);p16(q+4,1);
    unsigned o=12;
    const char *h=host;
    while(*h){
        const char *dot=h;while(*dot&&*dot!='.')dot++;
        int l=(int)(dot-h);
        if(l<=0||l>63||o+1+l+1>=sizeof q)return 0;
        q[o++]=(u8)l;for(int i=0;i<l;i++)q[o++]=(u8)h[i];
        h=dot;if(*h=='.')h++;
    }
    if(o+5>=sizeof q){return 0;}
    q[o++]=0;p16(q+o,1);o+=2;p16(q+o,1);o+=2;
    for(int attempt=0;attempt<4;attempt++){
        pump_frames();
        dns_done=0;dns_answer=0;
        send_udp(mac,dns_ip,dns_lport,53,q,o);
        for(int i=0;i<60;i++){
            pump_frames();
            if(dns_done){if(dns_answer){*out=dns_answer;return 1;}break;}
            call(WAIT,1);
        }
    }
    
    return 0;
}

// ---- TCP client ----------------------------------------------------------
static u16 tcp_cksum(u32 sip,u32 dip,const u8 *p,unsigned n){
    u32 s=((sip>>16)&0xffff)+(sip&0xffff)+((dip>>16)&0xffff)+(dip&0xffff)+6+n;
    for(unsigned i=0;i+1<n;i+=2)s+=((u32)p[i]<<8)|p[i+1];
    if(n&1)s+=(u32)p[n-1]<<8;
    return csum_finish(s);
}
static void tcp_rst(void){z(tcp_buf,20);p16(tcp_buf,tcp_lport);p16(tcp_buf+2,tcp_rport);p32(tcp_buf+4,tcp_seq);p32(tcp_buf+8,tcp_ack);tcp_buf[12]=0x50;tcp_buf[13]=0x04;send_ip(tcp_peer_mac,tcp_rip,6,tcp_buf,20);}
static void tcp_send(u8 flags,const u8 *data,unsigned dlen){
    unsigned opt=(flags&0x02)?4:0;
    unsigned hl=20+opt;
    z(tcp_buf,hl);
    p16(tcp_buf,tcp_lport);p16(tcp_buf+2,tcp_rport);
    p32(tcp_buf+4,tcp_seq);p32(tcp_buf+8,tcp_ack);
    tcp_buf[12]=(u8)((hl/4)<<4);tcp_buf[13]=flags;
    p16(tcp_buf+14,64240);p16(tcp_buf+16,0);p16(tcp_buf+18,0);
    if(opt){tcp_buf[20]=2;tcp_buf[21]=4;p16(tcp_buf+22,1460);}
    if(dlen)mc(tcp_buf+hl,data,dlen);
    p16(tcp_buf+16,tcp_cksum(my_ip,tcp_rip,tcp_buf,hl+dlen));
    send_ip(tcp_peer_mac,tcp_rip,6,tcp_buf,hl+dlen);
}
static void tcp_parse(const u8 *seg,unsigned len){
    if(!tcp_active||len<20)return;
    u16 sp=g16(seg),dp=g16(seg+2);
    if(sp!=tcp_rport||dp!=tcp_lport)return;
    u32 seq=g32(seg+4),ack=g32(seg+8);
    unsigned doff=(unsigned)(seg[12]>>4)*4u;
    u8 flags=seg[13];
    if(doff<20||doff>len)return;
    const u8 *pay=seg+doff;unsigned plen=len-doff;
    if(flags&0x04){tcp_failed=1;tcp_closed=1;return;}
    if(!tcp_connected){
        if((flags&0x12)==0x12&&ack==tcp_iss+1){
            tcp_rcv_nxt=seq+1;tcp_ack=tcp_rcv_nxt;tcp_connected=1;
            tcp_seq=tcp_iss+1;tcp_send(0x10,0,0);
        }
        return;
    }
    if(plen){
        if(seq==tcp_rcv_nxt){
            u8 *dst=tls_mode?tls_raw:http_raw;
            unsigned *dl=tls_mode?&tls_raw_len:&http_raw_len;
            unsigned room=HTTP_RAW_MAX-*dl;
            unsigned take=plen<room?plen:room;
            if(take){mc(dst+*dl,pay,take);*dl+=take;}
            tcp_rcv_nxt+=plen;tcp_ack=tcp_rcv_nxt;
            tcp_seq=tcp_snd_nxt;tcp_send(0x10,0,0);
        }else{
            tcp_ack=tcp_rcv_nxt;tcp_seq=tcp_snd_nxt;tcp_send(0x10,0,0);
        }
    }
    if(flags&0x01){
        if(seq+plen==tcp_rcv_nxt){
            tcp_rcv_nxt++;tcp_ack=tcp_rcv_nxt;
            tcp_seq=tcp_snd_nxt;tcp_send(0x10,0,0);
            tcp_closed=1;
        }else if(seq+plen<tcp_rcv_nxt)tcp_closed=1;
    }
}

// ---- frame dispatcher ----------------------------------------------------
static int http_scan(unsigned *status,unsigned *hdr_end,unsigned *body_off,unsigned *body_len,
                     u32 *clen,int *have_cl,unsigned *is_redirect){
    unsigned n=http_raw_len;
    int he=-1;
    for(unsigned i=0;i+3<n;i++)
        if(http_raw[i]=='\r'&&http_raw[i+1]=='\n'&&http_raw[i+2]=='\r'&&http_raw[i+3]=='\n'){he=(int)i+4;break;}
    if(he<0)return 0;
    unsigned p=0,st=0;
    // first line: HTTP/x.x CODE ...
    while(p<(unsigned)he&&http_raw[p]!=' ')p++;
    while(p<(unsigned)he&&http_raw[p]==' ')p++;
    for(int k=0;k<3&&p<(unsigned)he&&http_raw[p]>='0'&&http_raw[p]<='9';k++){st=st*10+(unsigned)(http_raw[p]-'0');p++;}
    u32 cl=0;int hcl=0;
    loc_len=0;
    // skip first CRLF
    while(p+1<(unsigned)he&&!(http_raw[p]=='\r'&&http_raw[p+1]=='\n'))p++;
    if(p+1<(unsigned)he)p+=2;
    while(p+1<(unsigned)he){
        unsigned ls=p,le=p;
        while(le+1<(unsigned)he&&!(http_raw[le]=='\r'&&http_raw[le+1]=='\n'))le++;
        if(le==ls)break;
        unsigned colon=ls;while(colon<le&&http_raw[colon]!=':')colon++;
        if(colon<le){
            unsigned nl=colon-ls;
            unsigned vs=colon+1;while(vs<le&&(http_raw[vs]==' '||http_raw[vs]=='\t'))vs++;
            unsigned ve=le;while(ve>vs&&(http_raw[ve-1]==' '||http_raw[ve-1]=='\t'))ve--;
            if(nl==14){
                const char *nm="Content-Length";int ok=1;
                for(unsigned k=0;k<14;k++)if(lc(http_raw[ls+k])!=lc((unsigned char)nm[k])){ok=0;break;}
                if(ok){for(unsigned k=vs;k<ve;k++)if(http_raw[k]>='0'&&http_raw[k]<='9')cl=cl*10+(u32)(http_raw[k]-'0');hcl=1;}
            }else if(nl==8){
                const char *nm="Location";int ok=1;
                for(unsigned k=0;k<8;k++)if(lc(http_raw[ls+k])!=lc((unsigned char)nm[k])){ok=0;break;}
                if(ok){unsigned l=ve-vs;if(l>=sizeof loc_buf)l=sizeof loc_buf-1;mc(loc_buf,http_raw+vs,l);loc_buf[l]=0;loc_len=l;}
            }
        }
        p=le+2;
    }
    unsigned bo=(unsigned)he;
    unsigned bl=n>bo?n-bo:0;
    if(status)*status=st;
    if(hdr_end)*hdr_end=(unsigned)he;
    if(body_off)*body_off=bo;
    if(body_len)*body_len=bl;
    if(clen)*clen=cl;if(have_cl)*have_cl=hcl;
    if(is_redirect)*is_redirect=(st==301||st==302||st==303||st==307||st==308)&&loc_len>0;
    return 1;
}
static int http_complete(void){
    unsigned st,he,bo,bl;u32 cl;int hcl=0;unsigned red=0;
    if(!http_scan(&st,&he,&bo,&bl,&cl,&hcl,&red))return http_raw_len>=HTTP_RAW_MAX;
    if(http_raw_len>=HTTP_RAW_MAX)return 1;
    if(red)return 1;
    if(st<200||st==204||st==304)return 1;
    if(hcl&&bl>=cl)return 1;
    if(tcp_closed)return 1;
    return 0;
}

static void on_frame(const u8 *pkt,unsigned len){
    if(len<14)return;
    u16 et=g16(pkt+12);
    if(et==0x0806&&len>=42){
        u16 op=g16(pkt+20);           // pkt+14 = ARP header
        u32 spa=ip_bytes(pkt+28);
        if(op==2){
            arp_put(spa,pkt+22);
            if(arp_want&&spa==arp_want){mc(arp_got_mac,pkt+22,6);arp_got=1;}
        }else if(op==1&&my_ip&&ip_bytes(pkt+38)==my_ip){
            // ARP reply to a local peer asking for our address.
            u8 reply[28];z(reply,sizeof reply);
            p16(reply,1);p16(reply+2,0x0800);reply[4]=6;reply[5]=4;p16(reply+6,2);
            mc(reply+8,my_mac,6);put_ip(reply+14,my_ip);
            mc(reply+18,pkt+22,6);put_ip(reply+24,spa);
            eth_send(pkt+6,0x0806,reply,28);
        }
        return;
    }
    if(et!=0x0800||len<34)return;
    const u8 *ip=pkt+14;
    unsigned ihl=(unsigned)(ip[0]&15u)*4u;
    if(ihl<20||len<14+ihl+8||ip[0]>>4!=4)return;
    unsigned tl=(unsigned)g16(ip+2);
    if(tl<ihl||14+tl>len)return;
    u32 dip=ip_bytes(ip+16);
    if(my_ip&&dip!=my_ip&&dip!=0xffffffffu)return;
    u8 proto=ip[9];
    const u8 *l4=ip+ihl;unsigned l4len=tl-ihl;
    if(proto==17&&l4len>=8){
        u16 sp=g16(l4),dp=g16(l4+2);
        const u8 *d=l4+8;unsigned dl=l4len-8;
        if(dp==68)dhcp_parse(d,dl);
        else if(sp==53&&dns_lport&&dp==dns_lport)dns_parse(d,dl);
    }else if(proto==6){
        tcp_parse(l4,l4len);
    }
}
static void pump_frames(void){
    for(;;){
        int n=nic_recv(rxp,sizeof rxp);
        if(n<=0)break;
        on_frame(rxp,(unsigned)n);
    }
}

#include "tls.h"

// ---- DHCP / connect startup ----------------------------------------------
static int net_ensure(void){
    if(net_ready)return 1;
    NetInfo ni;z(&ni,sizeof ni);
    call(NETINFO,(u32)&ni);
    if(!ni.present||!ni.link)return 0;
    mc(my_mac,ni.mac,6);
    unsigned t=call(TIME,0);
    dhcp_xid=0x53000000u^t^(unsigned)ni.speed;
    for(int attempt=0;attempt<4&&!net_ready;attempt++){
        pump_frames();
        dhcp_offer_ok=0;dhcp_send(1);           // DISCOVER
        for(int i=0;i<60&&!dhcp_offer_ok;i++){
            pump_frames();if(dhcp_offer_ok)break;call(WAIT,1);
        }
        if(!dhcp_offer_ok)continue;
        pump_frames();
        dhcp_ack_ok=0;dhcp_send(3);             // REQUEST
        for(int i=0;i<70&&!dhcp_ack_ok;i++){
            pump_frames();if(dhcp_ack_ok)break;call(WAIT,1);
        }
        if(dhcp_ack_ok&&dhcp_offer_ip){
            my_ip=dhcp_offer_ip;netmask=dhcp_mask?dhcp_mask:ip4(255,255,255,0);
            gw_ip=dhcp_gw;dns_ip=dhcp_dns;
            if(!gw_ip)gw_ip=(my_ip&netmask)|1u;
            if(!dns_ip)dns_ip=gw_ip;
            // Lease ready; resolve the gateway MAC before returning.
            if(!arp_resolve(gw_ip,tcp_peer_mac)){
                my_ip=0;netmask=0;gw_ip=0;dns_ip=0;
                continue;
            }
            net_ready=1;
            return 1;
        }
    }
    return 0;
}

// ---- HTTP/1.0 fetcher (plain + TLS 1.2/1.3) ------------------------------
static void build_http_req(char *out,int max,const char *host,const char *path,unsigned port){
    out[0]=0;
    scat(out,max,"GET ");
    scat(out,max,path&&path[0]?path:"/");
    scat(out,max," HTTP/1.0\r\nHost: ");
    scat(out,max,host);
    if(port&&port!=80&&port!=443){
        char pb[12];int n=0;unsigned v=port;char tmp[12];int tn=0;
        if(!v)tmp[tn++]='0';while(v){tmp[tn++]=(char)('0'+v%10);v/=10;}
        while(tn>0)pb[n++]=tmp[--tn];pb[n]=0;
        scat(out,max,":");scat(out,max,pb);
    }
    // Present as a lightweight mobile WebKit client to Bing so it serves its
    // compact single-column page (far fewer stylesheets and no desktop-only
    // scripts) that the built-in StatkyWeb engine can actually lay out.
    int bing=0;
    for(const char *q=host;q&&*q;q++){
        if((q[0]=='b'||q[0]=='B')&&(q[1]=='i'||q[1]=='I')&&(q[2]=='n'||q[2]=='N')&&(q[3]=='g'||q[3]=='G')&&(q[4]=='.'||q[4]=='4')){bing=1;break;}
    }
    if(bing)
        scat(out,max,"\r\nUser-Agent: Mozilla/5.0 (Linux; U; Android 4.0.3; en-us; Galaxy Nexus Build/IML74K) AppleWebKit/534.30 (KHTML, like Gecko) Version/4.0 Mobile Safari/534.30\r\nAccept: text/html,application/xhtml+xml,text/css,*/*;q=0.8\r\nAccept-Language: zh-CN,zh;q=0.9,en;q=0.6\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n");
    else
        scat(out,max,"\r\nUser-Agent: StatkyOS WebDeck/0.6\r\nAccept: text/html,text/plain,*/*\r\nAccept-Language: zh-CN,zh;q=0.9,en;q=0.6\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n");
}
static int mem_has_ci(const u8 *p,unsigned n,const char *s){
    int sl=0;while(s[sl])sl++;
    if(sl<=0||n<(unsigned)sl)return 0;
    for(unsigned i=0;i+sl<=n;i++){
        int ok=1;
        for(int k=0;k<sl;k++)if(lc(p[i+k])!=lc((unsigned char)s[k])){ok=0;break;}
        if(ok)return 1;
    }
    return 0;
}
static unsigned http_dechunk(unsigned he,unsigned blen){
    unsigned p=he,end=he+blen,w=he;
    while(p<end){
        unsigned sz=0;int digits=0;
        while(p<end){
            u8 c=http_raw[p];int v;
            if(c>='0'&&c<='9')v=c-'0';
            else if(c>='a'&&c<='f')v=c-'a'+10;
            else if(c>='A'&&c<='F')v=c-'A'+10;
            else break;
            if(sz<0x100000u)sz=sz*16u+(unsigned)v;
            digits++;p++;
        }
        if(!digits)break;
        while(p<end&&http_raw[p]!='\n')p++;
        if(p<end)p++;
        if(!sz)break;
        unsigned take=sz;if(p+take>end)take=end-p;
        for(unsigned i=0;i<take;i++)http_raw[w++]=http_raw[p+i];
        p+=take;
        if(p+1<end&&http_raw[p]=='\r'&&http_raw[p+1]=='\n')p+=2;
        else if(p<end&&http_raw[p]=='\n')p++;
        if(take<sz)break;
    }
    return w-he;
}

static int http_get_once(const char *host,u32 ip,unsigned port,const char *path,int secure,
                         unsigned *status_out,unsigned *body_off,unsigned *body_len){
    u32 hop=((ip&netmask)==(my_ip&netmask))?ip:gw_ip;
    if(!arp_resolve(hop,tcp_peer_mac))return 0;
    tls_mode=secure?1:0;tls_raw_len=0;
    tcp_active=1;tcp_connected=0;tcp_closed=0;tcp_failed=0;
    tcp_rip=ip;tcp_rport=(u16)(port?port:(secure?443:80));
    unsigned now=call(TIME,0);
    net_epoch++;
    tcp_lport=(u16)(43000u+(((now+net_epoch*37u)^tcp_rport)&0x07ffu));
    tcp_iss=(now<<12)^0x51a7b3c9u^(net_epoch*0x9e3779b9u);tcp_iss|=1u;
    http_raw_len=0;loc_len=0;
    // SYN, with retransmits.
    int connected=0;
    for(int attempt=0;attempt<4&&!connected;attempt++){
        pump_frames();
        tcp_seq=tcp_iss;tcp_ack=0;tcp_send(0x02,0,0);
        for(int i=0;i<40;i++){
            pump_frames();
            if(tcp_connected){connected=1;break;}
            if(tcp_failed)break;
            call(WAIT,1);
        }
        if(tcp_failed)break;
    }
    if(!connected){tcp_active=0;tls_mode=0;return 0;}
    tcp_snd_nxt=tcp_iss+1u;
    static char req[768];
    build_http_req(req,sizeof req,host,path,port);
    unsigned rl=(unsigned)sl(req);
    int req_sent=0;
    if(secure){
        tls_raw_len=0;http_raw_len=0;
        if(!tls_handshake(host)){
            tls_mode=0;tls.active=0;tcp_active=0;
            return -1;
        }
        if(!tls_send_app((const u8*)req,rl)){
            tls_mode=0;tls.active=0;tcp_active=0;
            return -1;
        }
        req_sent=1;
    }else{
        tcp_snd_nxt=tcp_iss+1u+rl;
        tcp_seq=tcp_iss+1u;tcp_ack=tcp_rcv_nxt;
        pump_frames();
        tcp_send(0x18,(const u8*)req,rl);        // PSH|ACK with GET
        req_sent=1;
    }
    (void)req_sent;
    unsigned last=http_raw_len;int retry=0;int next_retry=100;
    for(int i=0;i<4000;i++){
        pump_frames();
        if(secure){
            if(!tls_process_records())break;
            if(tcp_failed)break;
            if(tcp_closed&&tls_raw_len<5)break;
        }else if(tcp_failed||tcp_closed)break;
        if(http_complete())break;
        if(http_raw_len>last){last=http_raw_len;next_retry=i+100;continue;}
        if(i>=next_retry&&retry<4){
            retry++;next_retry=i+100;
            pump_frames();
            if(secure){
                if(!tls_send_app((const u8*)req,rl))break;
            }else{
                tcp_seq=tcp_snd_nxt;tcp_ack=tcp_rcv_nxt;tcp_send(0x18,(const u8*)req,rl);
            }
            continue;
        }
        call(WAIT,1);
    }
    tls_mode=0;tls.active=0;tls_raw_len=0;tcp_active=0;
    unsigned st=0,he=0,bo=0,bl=0;u32 cl=0;int hcl=0;unsigned red=0;
    if(!http_scan(&st,&he,&bo,&bl,&cl,&hcl,&red)){return 0;}
    if(bl&&mem_has_ci(http_raw,he,"chunked")){
        unsigned nb=http_dechunk(he,bl);
        http_raw_len=he+nb;bl=nb;bo=he;
    }
    // Some sites (e.g. Bilibili video pages) send gzip even when the client
    // asks for identity. Decode it in-place through dec_buf so the browser
    // receives real HTML.
    if(bl>18 && bo+18<=HTTP_RAW_MAX && http_raw[bo]==0x1f && http_raw[bo+1]==0x8b){
        unsigned cap=HTTP_RAW_MAX-bo;
        unsigned dn=gzip_inflate(http_raw+bo,bl,dec_buf,cap);
        if(dn>0){
            for(unsigned i=0;i<dn;i++)http_raw[bo+i]=dec_buf[i];
            http_raw_len=bo+dn;bl=dn;
        }
    }
    *status_out=st;*body_off=bo;*body_len=bl;
    if(!st){return 0;}
    return 1;
}

static int parse_abs_url(const char *u,char *host,int hmax,unsigned *port,char *path,int pmax,int *secure){
    if(sw(u,"https://")){*secure=1;u+=8;}
    else if(sw(u,"http://")){*secure=0;u+=7;}
    else return 0;
    const char *e=u;
    while(*e&&*e!='/'&&*e!=':'&&*e!='?'&&*e!='#')e++;
    int hl=(int)(e-u);if(hl<=0||hl>=hmax)return 0;
    for(int i=0;i<hl;i++)host[i]=u[i];host[hl]=0;
    unsigned np=*secure?443:80;
    if(*e==':'){
        e++;np=0;int dig=0;
        while(*e>='0'&&*e<='9'){np=np*10+(unsigned)(*e-'0');e++;dig++;}
        if(!dig)return 0;
    }
    *port=np;
    if(*e=='/'||*e=='?'||*e=='#'){
        int pn=0;
        if(*e=='?')path[pn++]='/';
        while(*e&&*e!='#'&&pn<pmax-1)path[pn++]=*e++;
        path[pn]=0;
    }else path[0]=0;
    if(!path[0]){path[0]='/';path[1]=0;}
    return 1;
}

static int http_fetch(const char *host0,const char *path0,unsigned port,
                      unsigned *status_out,unsigned *body_off,unsigned *body_len){
    http_final_secure=0; if(!net_ensure())return 0;
    char host[128],path[160];
    scpy(host,sizeof host,host0);
    scpy(path,sizeof path,path0&&path0[0]?path0:"/");
    unsigned port_cur=port?port:80;
    int secure=(port_cur==443);
    for(int hop=0;hop<6;hop++){
        u32 ip=0;
        if(!dns_resolve(host,&ip))return 0;
        int got=0;
        for(int attempt=0;attempt<2&&!got;attempt++){
            pump_frames();
            got=http_get_once(host,ip,port_cur,path,secure,status_out,body_off,body_len);
            if(got<0)break;
        }
        if(got<0)return -2;
        if(!got)return 0;
        if(hop==5)break;
        unsigned st=*status_out;
        if(!((st==301||st==302||st==303||st==307||st==308)&&loc_len))break;
        char next[192];scpy(next,sizeof next,loc_buf);
        if(sw(next,"http://")||sw(next,"https://")){
            if(!parse_abs_url(next,host,sizeof host,&port_cur,path,sizeof path,&secure))break;
        }else if(next[0]=='/'){
            scpy(path,sizeof path,next);
        }else{
            break;
        }
    }
    http_final_secure=secure; return 1;
}
// ---- client request handlers ---------------------------------------------
static void handle_request(const NetReq *req,NetReq *rep){
    rep->op=req->op;rep->ip=req->ip;rep->result=0;rep->value=0;rep->len=0;
    rep->buf=0;rep->cap=0;rep->port=req->port;
    pump_frames();             // discard idle broadcast queue before a new job
    if(req->op==NET_OP_TIME){
        NetInfo ni;z(&ni,sizeof ni);call(NETINFO,(u32)&ni);
        rep->result=ni.timeOk?1:0;rep->value=ni.localTime;
    }else if(req->op==NET_OP_PING){
        NetInfo ni;z(&ni,sizeof ni);call(NETINFO,(u32)&ni);
        rep->result=ni.present?1:0;rep->value=ni.speed;
    }else if(req->op==NET_OP_DNS){
        u32 ip=0;
        if(dns_resolve(req->text,&ip)){rep->ip=ip;rep->result=1;}
        else rep->result=0;
    }else if(req->op==NET_OP_HTTP){
        unsigned st=0,bo=0,bl=0;
        int ok=http_fetch(req->text,req->path,req->port,&st,&bo,&bl);
        if(ok==-2){rep->result=2;rep->value=(unsigned)tls_err;rep->len=0;}
        else if(ok==1){
            unsigned n=bl;if(n>HTTP_RAW_MAX-bo)n=HTTP_RAW_MAX-bo;
            rep->result=1;rep->value=st;rep->buf=(u32)(http_raw+bo);rep->len=n;if(http_final_secure)rep->port=443;
        }else{
            rep->result=0;rep->value=0;
        }
    }else{
        rep->result=-1;
    }
}

void app(void){
    for(;;){
        NetReq req;
        if(call(NETPOLL,(u32)&req)==1){
            NetReq rep;nr_clear(&rep);
            handle_request(&req,&rep);
            call(NETREPLY,(u32)&rep);
        }
        // Wait until the kernel mailbox wakes us for the next request; network
        // waits inside handle_request use the timed WAIT form instead.
        call(WAIT,0);
    }
}

