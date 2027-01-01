// StatkyOS WebDeck TLS client (TLS 1.2 + TLS 1.3).
// Integrates with NetSvc's minimal TCP client. Supports X25519 + AES-128-GCM
// with SHA-256 (TLS_AES_128_GCM_SHA256 / ECDHE_*_AES_128_GCM_SHA256).
// Certificate chains and CertificateVerify signatures are parsed/skipped;
// this is a compatibility transport, not a hardened trust store.
#pragma once
#include "tls_crypto.h"
#include "p256.h"

#define TLS_BUF_MAX 32768
#define TLS_REC_MAX 16640

// Provided by netsvc.c (declared before including this header):
//   static u8 tls_raw[TLS_BUF_MAX]; static unsigned tls_raw_len; static int tls_mode;
//   static u32 tcp_snd_nxt, tcp_rcv_nxt, tcp_seq, tcp_ack;
//   static void pump_frames(void);
//   static void tcp_send(u8 flags,const u8 *data,unsigned dlen);

static struct {
    int active,is13,cipher,ems;
    int group;
    int tx_level,rx_level;
    u8 crand[32],srand[32],sid[32];
    u8 cpriv[32],cpub[32],spub[32],shared[32];
    u8 spub65[65];
    u8 hs_secret[32],master[48],c12_key[16],s12_key[16],c12_iv[4],s12_iv[4];
    u8 c_hs_key[16],c_hs_iv[12],s_hs_key[16],s_hs_iv[12];
    u8 c_ap_key[16],c_ap_iv[12],s_ap_key[16],s_ap_iv[12];
    u32 cseq_lo,cseq_hi,sseq_lo,sseq_hi;
    Sh256 tr;
} tls;

static u8 tls_frag[TLS_REC_MAX];
static u8 tls_dec[TLS_REC_MAX];
static u8 tls_tx[TLS_BUF_MAX];
static u8 tls_wr[TLS_BUF_MAX];
static u8 tls_hs[TLS_BUF_MAX];
static unsigned tls_hs_len;
static int tls_err;
static int tls_allow13=1;

static unsigned tls_rdtsc(void){
    u32 lo,hi;__asm__ volatile("rdtsc":"=a"(lo),"=d"(hi));return lo^hi;
}
static void tls_rand(u8 *out,unsigned n){
    static u32 s;
    u32 x=s^(u32)call(TIME,0)^(net_epoch*0x9e3779b9u)^tls_rdtsc()^((u32)my_mac[0]<<24)^((u32)my_mac[5]<<8);
    for(unsigned i=0;i<n;i++){
        x^=x<<13;x^=x>>17;x^=x<<5;
        out[i]=(u8)(x>>16);
    }
    s=x;
}
static void tls_seq_clear_rx(void){tls.sseq_lo=0;tls.sseq_hi=0;}
static void tls_seq_clear_tx(void){tls.cseq_lo=0;tls.cseq_hi=0;}
static void tls_seq_inc_rx(void){tls.sseq_lo++;if(!tls.sseq_lo)tls.sseq_hi++;}
static void tls_seq_inc_tx(void){tls.cseq_lo++;if(!tls.cseq_lo)tls.cseq_hi++;}
static void tls_seq_bytes(u32 hi,u32 lo,u8 out[8]){
    out[0]=(u8)(hi>>24);out[1]=(u8)(hi>>16);out[2]=(u8)(hi>>8);out[3]=(u8)hi;
    out[4]=(u8)(lo>>24);out[5]=(u8)(lo>>16);out[6]=(u8)(lo>>8);out[7]=(u8)lo;
}
static void tls_hash_copy(Sh256 *c,u8 out[32]){Sh256 tmp=*c;sha_final(&tmp,out);}

// ---- raw transport over NetSvc TCP ---------------------------------------
static int tls_tr_read(u8 *out,unsigned n){
    for(int i=0;i<900;i++){
        pump_frames();
        if(tls_raw_len>=n){
            mc(out,tls_raw,n);
            if(tls_raw_len>n)mc(tls_raw,tls_raw+n,tls_raw_len-n);
            tls_raw_len-=n;
            return 1;
        }
        if(tcp_failed)return -1;
        if(tcp_closed&&tls_raw_len<n)return -1;
        call(WAIT,1);
    }
    return 0;
}
static int tls_tr_send(const u8 *d,unsigned n){
    unsigned off=0;
    while(off<n){
        unsigned take=n-off;if(take>1400)take=1400;
        tcp_seq=tcp_snd_nxt;tcp_ack=tcp_rcv_nxt;
        tcp_send(0x18,d+off,take);
        tcp_snd_nxt+=take;off+=take;
    }
    return 1;
}
static int tls_send_record_plain(u8 type,const u8 *d,unsigned n){
    if(n+5>sizeof tls_tx)return 0;
    tls_tx[0]=type;tls_tx[1]=3;tls_tx[2]=3;p16(tls_tx+3,(u16)n);
    mc(tls_tx+5,d,n);
    return tls_tr_send(tls_tx,n+5);
}
static void tls13_key_iv(const u8 *secret,u8 key[16],u8 iv[12]){
    tls13_expand_label(key,16,secret,"key",0,0);
    tls13_expand_label(iv,12,secret,"iv",0,0);
}
static int tls_send12(u8 type,const u8 *d,unsigned n){
    if(n+29>sizeof tls_tx)return 0;
    u8 seq[8],nonce[12],aad[13],tag[16];
    tls_seq_bytes(tls.cseq_hi,tls.cseq_lo,seq);
    for(int i=0;i<4;i++)nonce[i]=tls.c12_iv[i];
    for(int i=0;i<8;i++)nonce[4+i]=seq[i];
    mc(aad,seq,8);aad[8]=type;aad[9]=3;aad[10]=3;aad[11]=(u8)(n>>8);aad[12]=(u8)n;
    tls_tx[0]=type;tls_tx[1]=3;tls_tx[2]=3;p16(tls_tx+3,(u16)(8+n+16));
    mc(tls_tx+5,seq,8);
    aes_gcm_encrypt(tls.c12_key,nonce,aad,13,d,n,tls_tx+13,tag);
    mc(tls_tx+13+n,tag,16);
    tls_seq_inc_tx();
    return tls_tr_send(tls_tx,5+8+n+16);
}
static int tls_send13(u8 inner,const u8 *d,unsigned n){
    if(n+22>sizeof tls_tx)return 0;
    u8 nonce[12],seqb[8],tag[16];
    tls_seq_bytes(tls.cseq_hi,tls.cseq_lo,seqb);
    const u8 *key=tls.tx_level==1?tls.c_hs_key:tls.c_ap_key;
    const u8 *iv=tls.tx_level==1?tls.c_hs_iv:tls.c_ap_iv;
    for(int i=0;i<12;i++)nonce[i]=iv[i];
    for(int i=0;i<8;i++)nonce[4+i]^=seqb[i];
    tls_tx[0]=23;tls_tx[1]=3;tls_tx[2]=3;p16(tls_tx+3,(u16)(n+1+16));
    mc(tls_wr,d,n);tls_wr[n]=inner;
    aes_gcm_encrypt(key,nonce,tls_tx,5,tls_wr,n+1,tls_tx+5,tag);
    mc(tls_tx+5+n+1,tag,16);
    tls_seq_inc_tx();
    return tls_tr_send(tls_tx,5+n+1+16);
}
static int tls_send_app(const u8 *d,unsigned n){
    return tls.is13?tls_send13(23,d,n):tls_send12(23,d,n);
}

// Decode one raw TLS record (header already read). Returns: 1 payload in out,
// 0 skipped (CCS), -1 error. Handles decryption per negotiated state.
static int tls_decode(const u8 *hdr,const u8 *frag,unsigned flen,u8 *out,unsigned *outlen,u8 *type){
    u8 typ=hdr[0];
    *outlen=0;
    if(typ==20){ // ChangeCipherSpec
        if(!tls.is13&&tls.rx_level==0){tls.rx_level=1;tls_seq_clear_rx();}
        return 0;
    }
    if(tls.rx_level==0){
        if(typ==22||typ==23){mc(out,frag,flen);*outlen=flen;*type=typ;return 1;}
        if(typ==21){tls_err=100+(flen>=2?frag[1]:0);return -1;}
        return 0;
    }
    if(tls.is13){
        if(typ!=23){ if(typ==21){tls_err=31;return -1;} return 0; }
        if(flen<17){tls_err=32;return -1;}
        unsigned clen=flen-16;
        const u8 *key=tls.rx_level==1?tls.s_hs_key:tls.s_ap_key;
        const u8 *iv=tls.rx_level==1?tls.s_hs_iv:tls.s_ap_iv;
        u8 nonce[12],seqb[8];
        tls_seq_bytes(tls.sseq_hi,tls.sseq_lo,seqb);
        for(int i=0;i<12;i++)nonce[i]=iv[i];
        for(int i=0;i<8;i++)nonce[4+i]^=seqb[i];
        if(!aes_gcm_decrypt(key,nonce,hdr,5,frag,clen,frag+clen,out)){tls_err=33;return -1;}
        tls_seq_inc_rx();
        int idx=(int)clen-1;
        while(idx>=0&&out[idx]==0)idx--;
        if(idx<0){tls_err=34;return -1;}
        *type=out[idx];
        *outlen=(unsigned)idx;
        if(*type==21){
            if(idx>=2&&out[1]==0){tcp_closed=1;return 0;}
            tls_err=35;return -1;
        }
        return 1;
    }
    // TLS 1.2 generic AEAD record (outer type = actual content type)
    if(typ!=22&&typ!=23&&typ!=21){return 0;}
    if(flen<8+16){tls_err=36;return -1;}
    unsigned clen=flen-8-16;
    u8 nonce[12],aad[13],seq[8];
    for(int i=0;i<4;i++)nonce[i]=tls.s12_iv[i];
    for(int i=0;i<8;i++)nonce[4+i]=frag[i];
    tls_seq_bytes(tls.sseq_hi,tls.sseq_lo,seq);
    mc(aad,seq,8);aad[8]=typ;aad[9]=hdr[1];aad[10]=hdr[2];aad[11]=(u8)(clen>>8);aad[12]=(u8)clen;
    if(!aes_gcm_decrypt(tls.s12_key,nonce,aad,13,frag+8,clen,frag+8+clen,out)){tls_err=37;return -1;}
    tls_seq_inc_rx();
    *outlen=clen;*type=typ;
    if(typ==21){
        if(clen>=2&&out[1]==0){tcp_closed=1;return 0;}
        tls_err=38;return -1;
    }
    return 1;
}
static int tls_need_raw(unsigned n){
    if(tls_raw_len>=n)return 1;
    for(int i=0;i<900;i++){
        pump_frames();
        if(tls_raw_len>=n)return 1;
        if(tcp_failed)return -1;
        if(tcp_closed&&tls_raw_len<n)return -1;
        call(WAIT,1);
    }
    return 0;
}
static int tls_record_blocking(u8 *type,u8 *out,unsigned *outlen){
    for(int guard=0;guard<32;guard++){
        u8 hdr[5];
        int r=tls_need_raw(5);
        if(r<=0){tls_err=r<0?48:40;return 0;}
        mc(hdr,tls_raw,5);
        unsigned rlen=g16(hdr+3);
        if(rlen>TLS_REC_MAX||hdr[1]!=3){tls_err=41;return 0;}
        r=tls_need_raw(5+rlen);
        if(r<=0){tls_err=r<0?49:42;return 0;}
        mc(tls_frag,tls_raw+5,rlen);
        if(tls_raw_len>5+rlen)mc(tls_raw,tls_raw+5+rlen,tls_raw_len-5-rlen);
        tls_raw_len-=5+rlen;
        int d=tls_decode(hdr,tls_frag,rlen,out,outlen,type);
        if(d<0)return 0;
        if(d==0)continue;
        return 1;
    }
    tls_err=43;return 0;
}

// ---- handshake message stream --------------------------------------------
static void tls_hs_consume(unsigned n){
    if(tls_hs_len>n)mc(tls_hs,tls_hs+n,tls_hs_len-n);
    tls_hs_len-=n;
}
static int tls_hs_fill(void){
    for(int guard=0;guard<16;guard++){
        u8 typ;unsigned n;
        if(!tls_record_blocking(&typ,tls_dec,&n))return 0;
        if(typ==22){
            if(tls_hs_len+n>sizeof tls_hs){tls_err=44;return 0;}
            mc(tls_hs+tls_hs_len,tls_dec,n);
            tls_hs_len+=n;
            return 1;
        }
        // ignore unexpected application data while handshaking
    }
    tls_err=45;return 0;
}
static int tls_next_hs(u8 **msg,unsigned *total){
    for(int guard=0;guard<32;guard++){
        if(tls_hs_len>=4){
            unsigned bl=((unsigned)tls_hs[1]<<16)|((unsigned)tls_hs[2]<<8)|tls_hs[3];
            if(bl>sizeof tls_hs-4){tls_err=46;return 0;}
            if(tls_hs_len>=4+bl){*msg=tls_hs;*total=4+bl;return 1;}
        }
        if(!tls_hs_fill())return 0;
    }
    tls_err=47;return 0;
}

// ---- handshake ------------------------------------------------------------
static int tls_make_client_hello(const char *host,u8 *out,unsigned cap){
    (void)cap;
    unsigned o=4; // leave room for handshake header
    out[o++]=3;out[o++]=3; // legacy_version TLS1.2
    tls_rand(out+o,32);mc(tls.crand,out+o,32);o+=32;
    // legacy_session_id: 32 random bytes for middlebox compatibility
    tls_rand(tls.sid,32);tls.sid[0]=0;
    out[o++]=32;mc(out+o,tls.sid,32);o+=32;
    // cipher suites
    p16(out+o,tls_allow13?6:4);o+=2;
    if(tls_allow13){p16(out+o,0x1301);o+=2;}
    p16(out+o,0xc02f);o+=2;
    p16(out+o,0xc02b);o+=2;
    out[o++]=1;out[o++]=0; // compression null
    unsigned extlen_pos=o;out[o++]=0;out[o++]=0;
    unsigned es=o;
    // SNI
    unsigned hl=0;while(host[hl]&&hl<120)hl++;
    p16(out+o,0);o+=2;
    p16(out+o,(u16)(hl+5));o+=2;
    p16(out+o,(u16)(hl+3));o+=2;
    out[o++]=0;p16(out+o,(u16)hl);o+=2;
    for(unsigned i=0;i<hl;i++)out[o++]=(u8)host[i];
    // supported_groups: x25519 + secp256r1 (TLS 1.2 servers such as Bing/Baidu
    // only support P-256; x25519 stays first for TLS 1.3 key_share).
    p16(out+o,0x000a);o+=2;p16(out+o,6);o+=2;p16(out+o,4);o+=2;
    p16(out+o,0x001d);o+=2;p16(out+o,0x0017);o+=2;
    // ec_point_formats: uncompressed
    p16(out+o,0x000b);o+=2;p16(out+o,2);o+=2;out[o++]=1;out[o++]=0;
    // signature_algorithms
    p16(out+o,0x000d);o+=2;
    static const u16 sigs[]={0x0804,0x0805,0x0403,0x0503,0x0806,0x0603,0x0401,0x0201};
    p16(out+o,(u16)(sizeof sigs+2));o+=2;
    p16(out+o,(u16)sizeof sigs);o+=2;
    for(unsigned i=0;i<sizeof sigs/sizeof sigs[0];i++){p16(out+o,sigs[i]);o+=2;}
    // supported_versions: TLS1.3, TLS1.2 (omit when retrying TLS1.2-only;
    // some CDNs drop a combined 1.3-offer ClientHello even though they have
    // working TLS1.2, e.g. www.bing.com).
    if(tls_allow13){
        p16(out+o,0x002b);o+=2;p16(out+o,5);o+=2;out[o++]=4;
        p16(out+o,0x0304);o+=2;p16(out+o,0x0303);o+=2;
    }
    // ALPN: http/1.1
    p16(out+o,0x0010);o+=2;p16(out+o,11);o+=2;p16(out+o,9);o+=2;out[o++]=8;
    const char *al="http/1.1";for(int i=0;i<8;i++)out[o++]=(u8)al[i];
    // extended_master_secret
    p16(out+o,0x0017);o+=2;p16(out+o,0);o+=2;
    // key_share: x25519
    tls_rand(tls.cpriv,32);
    { u8 base[32];for(int i=0;i<32;i++)base[i]=0;base[0]=9;
      x25519(tls.cpub,tls.cpriv,base); }
    if(tls_allow13){
        p16(out+o,0x0033);o+=2;p16(out+o,38);o+=2;
        p16(out+o,36);o+=2;p16(out+o,0x001d);o+=2;p16(out+o,32);o+=2;
        mc(out+o,tls.cpub,32);o+=32;
    }
    // patch ext len
    p16(out+extlen_pos,(u16)(o-es));
    // patch handshake header
    unsigned body=o-4;
    out[0]=1;out[1]=(u8)(body>>16);out[2]=(u8)(body>>8);out[3]=(u8)body;
    return (int)o;
}

static int tls_parse_server_hello(const u8 *msg,unsigned total){
    if(total<4+38)return 0;
    const u8 *b=msg+4;unsigned bl=total-4,o=0;
    if(g16(b)!=0x0303)return 0;
    mc(tls.srand,b+2,32);o=34;
    unsigned sidl=b[o++];if(sidl>32||o+sidl+3>bl)return 0;
    o+=sidl;
    tls.cipher=g16(b+o);o+=2;o++; // compression
    if(o+2<=bl){
        unsigned el=g16(b+o);o+=2;
        if(o+el>bl)return 0;
        unsigned e=o+el;
        while(o+4<=e){
            u16 et=g16(b+o);unsigned ln=g16(b+o+2);o+=4;
            if(o+ln>e)return 0;
            if(et==0x002b&&ln==2&&g16(b+o)==0x0304)tls.is13=1;
            if(et==0x0017)tls.ems=1;
            if(et==0x0033&&ln>=36&&g16(b+o)==0x001d&&g16(b+o+2)==32)mc(tls.spub,b+o+4,32);
            o+=ln;
        }
    }
    if(tls.cipher==0x1301)tls.is13=1;
    if(tls.cipher!=0x1301&&tls.cipher!=0xc02f&&tls.cipher!=0xc02b)return 0;
    return 1;
}

// TLS 1.3 handshake secrets need full 32-byte storage; keep extra statics.
static u8 tls13_chs[32],tls13_shs[32],tls13_cap[32],tls13_sap[32],tls13_master[32];

static void tls13_calc_keys(const u8 *secret,u8 key[16],u8 iv[12]){
    tls13_expand_label(key,16,secret,"key",0,0);
    tls13_expand_label(iv,12,secret,"iv",0,0);
}
static int tls_handshake_tls13(void){
    u8 zero[32];for(int i=0;i<32;i++)zero[i]=0;
    u8 empty_hash[32];sha256((const u8*)"",0,empty_hash);
    u8 early[32],derived[32],hs[32],th[32];
    hkdf_extract(zero,zero,32,early);
    tls13_expand_label(derived,32,early,"derived",empty_hash,32);
    hkdf_extract(derived,tls.shared,32,hs);
    tls_hash_copy(&tls.tr,th);
    tls13_expand_label(tls13_chs,32,hs,"c hs traffic",th,32);
    tls13_expand_label(tls13_shs,32,hs,"s hs traffic",th,32);
    tls13_calc_keys(tls13_chs,tls.c_hs_key,tls.c_hs_iv);
    tls13_calc_keys(tls13_shs,tls.s_hs_key,tls.s_hs_iv);
    tls13_expand_label(derived,32,hs,"derived",empty_hash,32);
    hkdf_extract(derived,zero,32,tls13_master);
    // server handshake records start now
    tls.rx_level=1;tls_seq_clear_rx();
    // read EE ... Finished
    u8 *msg;unsigned total;int got_fin=0;
    for(int guard=0;guard<16&&!got_fin;guard++){
        if(!tls_next_hs(&msg,&total))return 0;
        u8 mt=msg[0];
        if(mt==20){
            u8 hash[32],fk[32],calc[32];
            tls_hash_copy(&tls.tr,hash);
            tls13_expand_label(fk,32,tls13_shs,"finished",0,0);
            hmac_sha256(fk,32,hash,32,0,0,calc);
            if(total<4+32){tls_err=50;return 0;}
            u8 d=0;for(int i=0;i<32;i++)d|=(u8)(calc[i]^msg[4+i]);
            if(d){tls_err=51;return 0;}
            sha_update(&tls.tr,msg,total);
            tls_hs_consume(total);
            got_fin=1;
            break;
        }
        // EE(8), Certificate(11), CertificateVerify(15), CertificateRequest(13)
        sha_update(&tls.tr,msg,total);
        tls_hs_consume(total);
    }
    if(!got_fin)return 0;
    // application traffic secrets
    tls_hash_copy(&tls.tr,th);
    tls13_expand_label(tls13_cap,32,tls13_master,"c ap traffic",th,32);
    tls13_expand_label(tls13_sap,32,tls13_master,"s ap traffic",th,32);
    tls13_calc_keys(tls13_cap,tls.c_ap_key,tls.c_ap_iv);
    tls13_calc_keys(tls13_sap,tls.s_ap_key,tls.s_ap_iv);
    // client Finished (encrypted with handshake key)
    u8 hash[32],fk[32],verify[32];
    tls_hash_copy(&tls.tr,hash);
    tls13_expand_label(fk,32,tls13_chs,"finished",0,0);
    hmac_sha256(fk,32,hash,32,0,0,verify);
    u8 fin[36];fin[0]=20;fin[1]=0;fin[2]=0;fin[3]=32;mc(fin+4,verify,32);
    tls.tx_level=1;tls_seq_clear_tx();
    if(!tls_send13(22,fin,36)){tls_err=52;return 0;}
    tls.tx_level=2;tls_seq_clear_tx();
    tls.rx_level=2;tls_seq_clear_rx();
    return 1;
}

static int tls_handshake_tls12(void){
    // server Certificate/ServerKeyExchange/ServerHelloDone
    int got_ske=0,got_done=0;
    u8 *msg;unsigned total;
    for(int guard=0;guard<16&&!got_done;guard++){
        if(!tls_next_hs(&msg,&total))return 0;
        u8 mt=msg[0];
        const u8 *b=msg+4;unsigned bl=total-4;
        if(mt==12){
            if(bl<4||b[0]!=3){tls_err=60;return 0;}
            int grp=(int)g16(b+1);
            if(grp==0x001d){
                if(bl<36||b[3]!=32){tls_err=60;return 0;}
                mc(tls.spub,b+4,32);
            }else if(grp==0x0017){
                if(bl<4+65||b[3]!=65||b[4]!=4){tls_err=60;return 0;}
                mc(tls.spub65,b+4,65);
            }else{tls_err=66;return 0;}
            tls.group=grp;got_ske=1;
        }else if(mt==14){got_done=1;}
        sha_update(&tls.tr,msg,total);
        tls_hs_consume(total);
    }
    if(!got_ske||!got_done)return 0;
    u8 cke[4+1+65];unsigned cklen=0;
    if(tls.group==0x001d){
        x25519(tls.shared,tls.cpriv,tls.spub);
        // ClientKeyExchange message
        cklen=37;cke[0]=16;cke[1]=0;cke[2]=0;cke[3]=33;cke[4]=32;mc(cke+5,tls.cpub,32);
    }else if(tls.group==0x0017){
        u8 priv[32],pub65[65];
        tls_rand(priv,32);priv[0]&=0x7f;priv[31]|=1;
        p256_base_pub(pub65,priv);
        if(!p256_shared(tls.shared,priv,tls.spub65)){tls_err=67;return 0;}
        cklen=70;cke[0]=16;cke[1]=0;cke[2]=0;cke[3]=66;cke[4]=65;mc(cke+5,pub65,65);
    }else{tls_err=68;return 0;}
    sha_update(&tls.tr,cke,cklen);
    if(tls.ems){
        u8 hash[32];tls_hash_copy(&tls.tr,hash);
        tls12_prf(tls.shared,32,"extended master secret",hash,32,tls.master,48);
    }else{
        u8 seed[64];mc(seed,tls.crand,32);mc(seed+32,tls.srand,32);
        tls12_prf(tls.shared,32,"master secret",seed,64,tls.master,48);
    }
    // key expansion: server_random + client_random
    u8 seed[64];mc(seed,tls.srand,32);mc(seed+32,tls.crand,32);
    u8 kb[40];tls12_prf(tls.master,48,"key expansion",seed,64,kb,40);
    mc(tls.c12_key,kb,16);mc(tls.s12_key,kb+16,16);
    mc(tls.c12_iv,kb+32,4);mc(tls.s12_iv,kb+36,4);
    // send CKE then CCS
    if(!tls_send_record_plain(22,cke,cklen)){tls_err=61;return 0;}
    u8 ccs=1;if(!tls_send_record_plain(20,&ccs,1)){tls_err=62;return 0;}
    // client Finished
    u8 hash[32],cf[16];tls_hash_copy(&tls.tr,hash);
    tls12_prf(tls.master,48,"client finished",hash,32,cf,12);
    u8 fin[16];fin[0]=20;fin[1]=0;fin[2]=0;fin[3]=12;mc(fin+4,cf,12);
    sha_update(&tls.tr,fin,16);
    tls.tx_level=1;tls_seq_clear_tx();
    if(!tls_send12(22,fin,16)){tls_err=63;return 0;}
    // server may send NewSessionTicket then CCS then Finished
    int got_sfin=0;
    for(int guard=0;guard<16&&!got_sfin;guard++){
        if(!tls_next_hs(&msg,&total))return 0;
        if(msg[0]==4){ // NewSessionTicket is part of the handshake transcript
            sha_update(&tls.tr,msg,total);
            tls_hs_consume(total);
            continue;
        }
        if(msg[0]==20){
            if(total<4+12){tls_err=64;return 0;}
            u8 sh[32],calc[12];tls_hash_copy(&tls.tr,sh);
            tls12_prf(tls.master,48,"server finished",sh,32,calc,12);
            u8 d=0;for(int i=0;i<12;i++)d|=(u8)(calc[i]^msg[4+i]);
            if(d){tls_err=65;return 0;}
            sha_update(&tls.tr,msg,total);
            tls_hs_consume(total);
            got_sfin=1;
            break;
        }
        sha_update(&tls.tr,msg,total);
        tls_hs_consume(total);
    }
    if(!got_sfin)return 0;
    return 1;
}

static int tls_handshake(const char *host){
    tls_err=0;
    for(unsigned i=0;i<sizeof tls;i++){((u8*)&tls)[i]=0;}
    sha_init(&tls.tr);
    tls_raw_len=0;tls_hs_len=0;tls.active=1;
    int chlen=tls_make_client_hello(host,tls_wr,sizeof tls_wr);
    if(chlen<=0)return 0;
    sha_update(&tls.tr,tls_wr,(unsigned)chlen);
    if(!tls_send_record_plain(22,tls_wr,(unsigned)chlen)){tls_err=10;return 0;}
    u8 *msg;unsigned total;
    if(!tls_next_hs(&msg,&total)){if(!tls_err)tls_err=11;return 0;}
    if(msg[0]!=2){tls_err=12;return 0;}
    if(!tls_parse_server_hello(msg,total)){tls_err=13;return 0;}
    sha_update(&tls.tr,msg,total);
    tls_hs_consume(total);
    if(tls.is13){
        x25519(tls.shared,tls.cpriv,tls.spub);
        if(tls.cipher!=0x1301){tls_err=14;return 0;}
        // hs traffic secrets need transcript incl. ServerHello; tls_handshake_tls13 computes
        // from tls.tr (already updated) and shared.
        if(!tls_handshake_tls13())return 0;
    }else{
        if(!tls_handshake_tls12())return 0;
    }
    return 1;
}

// Non-blocking pump of decrypted application records into http_raw.
static int tls_process_records(void){
    while(tls_raw_len>=5){
        u8 hdr[5];mc(hdr,tls_raw,5);
        unsigned rlen=g16(hdr+3);
        if(rlen>TLS_REC_MAX||hdr[1]!=3){tls_err=70;return 0;}
        if(tls_raw_len<5+rlen)break;
        mc(tls_frag,tls_raw+5,rlen);
        if(tls_raw_len>5+rlen)mc(tls_raw,tls_raw+5+rlen,tls_raw_len-5-rlen);
        tls_raw_len-=5+rlen;
        u8 typ;unsigned n;
        int d=tls_decode(hdr,tls_frag,rlen,tls_dec,&n,&typ);
        if(d<0)return 0;
        if(d==0)continue;
        if(typ==23){
            unsigned room=HTTP_RAW_MAX-http_raw_len;
            unsigned take=n<room?n:room;
            if(take){mc(http_raw+http_raw_len,tls_dec,take);http_raw_len+=take;}
        }else if(typ==22){
            // post-handshake message (NewSessionTicket / KeyUpdate); ignore
        }
    }
    return 1;
}