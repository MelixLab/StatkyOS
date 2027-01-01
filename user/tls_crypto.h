// Minimal freestanding crypto for StatkyOS WebDeck TLS 1.2 / 1.3:
// SHA-256, HMAC/HKDF, AES-128-GCM, X25519.  No 64-bit division or libc.
#pragma once

// ---- SHA-256 --------------------------------------------------------------
typedef struct { u32 h[8]; u32 len; u8 buf[64]; unsigned n; } Sh256;
static const u32 sha_k[64]={
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};
static u32 shr32(u32 x,unsigned n){return (x>>n)|(x<<(32u-n));}
static void sha256_block(Sh256 *ctx,const u8 *p){
    u32 w[64];
    for(int i=0;i<16;i++)w[i]=((u32)p[i*4]<<24)|((u32)p[i*4+1]<<16)|((u32)p[i*4+2]<<8)|p[i*4+3];
    for(int i=16;i<64;i++){
        u32 a=w[i-15],b=w[i-2];
        u32 s0=shr32(a,7)^shr32(a,18)^(a>>3);
        u32 s1=shr32(b,17)^shr32(b,19)^(b>>10);
        w[i]=w[i-16]+s0+w[i-7]+s1;
    }
    u32 a=ctx->h[0],b=ctx->h[1],c=ctx->h[2],d=ctx->h[3],e=ctx->h[4],f=ctx->h[5],g=ctx->h[6],h=ctx->h[7];
    for(int i=0;i<64;i++){
        u32 s1=shr32(e,6)^shr32(e,11)^shr32(e,25);
        u32 ch=(e&f)^((~e)&g);
        u32 t1=h+s1+ch+sha_k[i]+w[i];
        u32 s0=shr32(a,2)^shr32(a,13)^shr32(a,22);
        u32 maj=(a&b)^(a&c)^(b&c);
        u32 t2=s0+maj;
        h=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
    }
    ctx->h[0]+=a;ctx->h[1]+=b;ctx->h[2]+=c;ctx->h[3]+=d;
    ctx->h[4]+=e;ctx->h[5]+=f;ctx->h[6]+=g;ctx->h[7]+=h;
}
static void sha_init(Sh256 *c){
    c->h[0]=0x6a09e667u;c->h[1]=0xbb67ae85u;c->h[2]=0x3c6ef372u;c->h[3]=0xa54ff53au;
    c->h[4]=0x510e527fu;c->h[5]=0x9b05688cu;c->h[6]=0x1f83d9abu;c->h[7]=0x5be0cd19u;
    c->len=0;c->n=0;
}
static void sha_update(Sh256 *c,const u8 *p,unsigned n){
    c->len+=n;
    while(n){
        unsigned take=64-c->n;if(take>n)take=n;
        for(unsigned i=0;i<take;i++)c->buf[c->n+i]=p[i];
        c->n+=take;p+=take;n-=take;
        if(c->n==64){sha256_block(c,c->buf);c->n=0;}
    }
}
static void sha_final(Sh256 *c,u8 *out){
    u32 bits=c->len<<3;
    u8 pad[72];unsigned pn=0;
    pad[pn++]=0x80;
    while((c->n+pn)%64!=56)pad[pn++]=0;
    pad[pn++]=0;pad[pn++]=0;pad[pn++]=0;pad[pn++]=0;
    pad[pn++]=(u8)(bits>>24);pad[pn++]=(u8)(bits>>16);pad[pn++]=(u8)(bits>>8);pad[pn++]=(u8)bits;
    sha_update(c,pad,pn);
    for(int i=0;i<8;i++){
        out[i*4]=(u8)(c->h[i]>>24);out[i*4+1]=(u8)(c->h[i]>>16);
        out[i*4+2]=(u8)(c->h[i]>>8);out[i*4+3]=(u8)c->h[i];
    }
}
static void sha256(const u8 *p,unsigned n,u8 *out){Sh256 c;sha_init(&c);sha_update(&c,p,n);sha_final(&c,out);}

// ---- HMAC / HKDF / TLS PRF ------------------------------------------------
static void hmac_sha256(const u8 *key,unsigned klen,const u8 *d0,unsigned dlen,const u8 *d1,unsigned d1len,u8 *out){
    u8 k[64],ip[64],op[64],tmp[32];Sh256 c;
    for(int i=0;i<64;i++)k[i]=0;
    if(klen>64){sha256(key,klen,k);klen=32;}
    for(unsigned i=0;i<klen;i++)k[i]=key[i];
    for(int i=0;i<64;i++){ip[i]=k[i]^0x36;op[i]=k[i]^0x5c;}
    sha_init(&c);sha_update(&c,ip,64);
    if(dlen)sha_update(&c,d0,dlen);
    if(d1len)sha_update(&c,d1,d1len);
    sha_final(&c,tmp);
    sha_init(&c);sha_update(&c,op,64);sha_update(&c,tmp,32);sha_final(&c,out);
}
static void hkdf_expand(const u8 *prk,const u8 *info,unsigned ilen,u8 *out,unsigned olen){
    u8 t[32],buf[32],ib[192];unsigned pos=0,tlen=0;unsigned ctr=1;
    while(pos<olen){
        unsigned n=0;
        if(tlen){for(unsigned i=0;i<32;i++)ib[n++]=t[i];}
        for(unsigned i=0;i<ilen&&n<sizeof ib-1;i++)ib[n++]=info[i];
        ib[n++]=(u8)ctr++;
        hmac_sha256(prk,32,ib,n,0,0,buf);
        for(int i=0;i<32;i++)t[i]=buf[i];tlen=32;
        unsigned take=olen-pos;if(take>32)take=32;
        for(unsigned i=0;i<take;i++)out[pos+i]=buf[i];
        pos+=take;
    }
}
static void hkdf_extract(const u8 *salt,const u8 *ikm,unsigned ilen,u8 *out){
    hmac_sha256(salt,32,ikm,ilen,0,0,out);
}
static void tls12_prf(const u8 *secret,unsigned slen,const char *label,const u8 *seed,unsigned seedlen,u8 *out,unsigned olen){
    // P_SHA256(secret, label || seed)
    u8 lb[160];unsigned ll=0;
    while(label[ll]){lb[ll]=(u8)label[ll];ll++;}
    for(unsigned i=0;i<seedlen&&ll+i<sizeof lb;i++)lb[ll+i]=seed[i];
    unsigned llen=ll+seedlen;
    u8 a[32],tmp[32];unsigned pos=0;
    hmac_sha256(secret,slen,lb,llen,0,0,a);
    while(pos<olen){
        hmac_sha256(secret,slen,a,32,lb,llen,tmp);
        unsigned take=olen-pos;if(take>32)take=32;
        for(unsigned i=0;i<take;i++)out[pos+i]=tmp[i];
        pos+=take;
        hmac_sha256(secret,slen,a,32,0,0,tmp);
        for(int i=0;i<32;i++)a[i]=tmp[i];
    }
}
static void tls13_expand_label(u8 *out,unsigned olen,const u8 *secret,const char *label,const u8 *ctx,unsigned ctxlen){
    u8 info[128];unsigned n=0;
    info[n++]=(u8)(olen>>8);info[n++]=(u8)olen;
    unsigned ll=0;while(label[ll])ll++;
    info[n++]=(u8)(6+ll);
    const char *pfx="tls13 ";
    for(unsigned i=0;i<6;i++)info[n++]=(u8)pfx[i];
    for(unsigned i=0;i<ll;i++)info[n++]=(u8)label[i];
    info[n++]=(u8)ctxlen;for(unsigned i=0;i<ctxlen;i++)info[n++]=ctx[i];
    hkdf_expand(secret,info,n,out,olen);
}

// ---- AES-128 --------------------------------------------------------------
static const u8 aes_sbox[256]={
0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};
static u8 xtime(u8 x){return (u8)((x<<1)^((x&0x80)?0x1b:0));}
static void aes128_expand(const u8 key[16],u8 rk[176]){
    for(int i=0;i<16;i++)rk[i]=key[i];
    u8 rcon=1;unsigned n=16;
    while(n<176){
        u8 t[4];for(int i=0;i<4;i++)t[i]=rk[n-4+i];
        if(n%16==0){
            u8 x=t[0];t[0]=aes_sbox[t[1]]^rcon;t[1]=aes_sbox[t[2]];t[2]=aes_sbox[t[3]];t[3]=aes_sbox[x];
            rcon=xtime(rcon);
        }
        for(int i=0;i<4;i++){rk[n]=rk[n-16]^t[i];n++;}
    }
}
static void aes128_encrypt(const u8 rk[176],const u8 in[16],u8 out[16]){
    u8 s[16];
    for(int i=0;i<16;i++)s[i]=in[i]^rk[i];
    for(int r=1;r<=10;r++){
        for(int i=0;i<16;i++)s[i]=aes_sbox[s[i]];
        u8 t;
        t=s[1];s[1]=s[5];s[5]=s[9];s[9]=s[13];s[13]=t;
        t=s[2];s[2]=s[10];s[10]=t;t=s[6];s[6]=s[14];s[14]=t;
        t=s[3];s[3]=s[15];s[15]=s[11];s[11]=s[7];s[7]=t;
        if(r!=10){
            for(int c=0;c<4;c++){
                u8 *p=s+c*4;u8 a0=p[0],a1=p[1],a2=p[2],a3=p[3];
                u8 x=a0^a1^a2^a3;
                p[0]^=x^xtime(a0^a1);p[1]^=x^xtime(a1^a2);
                p[2]^=x^xtime(a2^a3);p[3]^=x^xtime(a3^a0);
            }
        }
        for(int i=0;i<16;i++)s[i]^=rk[r*16+i];
    }
    for(int i=0;i<16;i++)out[i]=s[i];
}

// ---- GHASH / AES-128-GCM --------------------------------------------------
static void ghash_mul(u8 *x,const u8 *y){
    u8 z[16],v[16];
    for(int i=0;i<16;i++){z[i]=0;v[i]=y[i];}
    for(int i=0;i<128;i++){
        if((x[i>>3]>>(7-(i&7)))&1)for(int k=0;k<16;k++)z[k]^=v[k];
        unsigned lsb=v[15]&1;
        for(int k=15;k>0;k--)v[k]=(u8)((v[k]>>1)|(v[k-1]<<7));
        v[0]=(u8)(v[0]>>1);
        if(lsb)v[0]^=0xe1;
    }
    for(int i=0;i<16;i++)x[i]=z[i];
}
static void ghash_block(u8 *y,const u8 *h,const u8 *blk){
    for(int i=0;i<16;i++)y[i]^=blk[i];
    ghash_mul(y,h);
}
static void ghash_data(u8 *y,const u8 *h,const u8 *d,unsigned n){
    while(n){
        u8 blk[16];unsigned take=n>16?16:n;
        for(unsigned i=0;i<16;i++)blk[i]=i<take?d[i]:0;
        ghash_block(y,h,blk);
        d+=take;n-=take;
    }
}
static void aes_gcm_crypt(const u8 key[16],const u8 nonce[12],const u8 *aad,unsigned alen,
                          const u8 *in,unsigned n,u8 *out,u8 tag[16],int encrypt){
    u8 rk[176],h[16],j0[16],ctr[16],ks[16],blk0[16],y[16],blk[16];
    aes128_expand(key,rk);
    for(int i=0;i<16;i++)blk0[i]=0;
    aes128_encrypt(rk,blk0,h);
    for(int i=0;i<12;i++)j0[i]=nonce[i];
    j0[12]=0;j0[13]=0;j0[14]=0;j0[15]=1;
    for(int i=0;i<16;i++)ctr[i]=j0[i];
    u32 c=(u32)ctr[12]<<24|(u32)ctr[13]<<16|(u32)ctr[14]<<8|ctr[15];
    for(unsigned off=0;off<n;off+=16){
        c++;
        ctr[12]=(u8)(c>>24);ctr[13]=(u8)(c>>16);ctr[14]=(u8)(c>>8);ctr[15]=(u8)c;
        aes128_encrypt(rk,ctr,ks);
        unsigned take=n-off;if(take>16)take=16;
        if(encrypt)for(unsigned i=0;i<take;i++)out[off+i]=in[off+i]^ks[i];
        else for(unsigned i=0;i<take;i++)out[off+i]=in[off+i]^ks[i];
    }
    for(int i=0;i<16;i++)y[i]=0;
    if(alen)ghash_data(y,h,aad,alen);
    if(n)ghash_data(y,h,encrypt?out:in,n);
    for(int i=0;i<16;i++)blk[i]=0;
    u32 ab=alen<<3,cb=n<<3;
    blk[4]=(u8)(ab>>24);blk[5]=(u8)(ab>>16);blk[6]=(u8)(ab>>8);blk[7]=(u8)ab;
    blk[12]=(u8)(cb>>24);blk[13]=(u8)(cb>>16);blk[14]=(u8)(cb>>8);blk[15]=(u8)cb;
    ghash_block(y,h,blk);
    u8 ej[16];aes128_encrypt(rk,j0,ej);
    for(int i=0;i<16;i++)tag[i]=y[i]^ej[i];
}
static int aes_gcm_decrypt(const u8 key[16],const u8 nonce[12],const u8 *aad,unsigned alen,
                           const u8 *ct,unsigned n,const u8 tag[16],u8 *out){
    u8 calc[16];
    aes_gcm_crypt(key,nonce,aad,alen,ct,n,out,calc,0);
    u8 d=0;for(int i=0;i<16;i++)d|=(u8)(calc[i]^tag[i]);
    if(d){for(unsigned i=0;i<n;i++)out[i]=0;return 0;}
    return 1;
}
static void aes_gcm_encrypt(const u8 key[16],const u8 nonce[12],const u8 *aad,unsigned alen,
                            const u8 *pt,unsigned n,u8 *ct,u8 tag[16]){
    aes_gcm_crypt(key,nonce,aad,alen,pt,n,ct,tag,1);
}

// ---- X25519 (Curve25519, TweetNaCl-style 16x64-bit limbs) -----------------
typedef long long gf[16];
static const gf _121665={0xDB41,1};
static void car25519(gf o){
    for(int i=0;i<16;i++){
        o[i]+=((long long)1<<16);
        long long c=o[i]>>16;
        o[(i+1)*(i<15)]+=c-1+37*(c-1)*(i==15);
        o[i]-=c<<16;
    }
}
static void sel25519(gf p,gf q,int b){
    long long c=~(long long)(b-1);
    for(int i=0;i<16;i++){long long t=c&(p[i]^q[i]);p[i]^=t;q[i]^=t;}
}
static void pack25519(u8 *o,const gf n){
    gf m,t;
    for(int i=0;i<16;i++)t[i]=n[i];
    car25519(t);car25519(t);car25519(t);
    for(int j=0;j<2;j++){
        m[0]=t[0]-0xffed;
        for(int i=1;i<15;i++){m[i]=t[i]-0xffff-((m[i-1]>>16)&1);m[i-1]&=0xffff;}
        m[15]=t[15]-0x7fff-((m[14]>>16)&1);
        int b=(int)((m[15]>>16)&1);
        m[14]&=0xffff;
        sel25519(t,m,1-b);
    }
    for(int i=0;i<16;i++){o[2*i]=(u8)(t[i]&0xff);o[2*i+1]=(u8)((t[i]>>8)&0xff);}
}
static void unpack25519(gf o,const u8 *n){
    for(int i=0;i<16;i++)o[i]=(long long)n[2*i]+(((long long)n[2*i+1])<<8);
    o[15]&=0x7fff;
}
static void gf_add(gf o,const gf a,const gf b){for(int i=0;i<16;i++)o[i]=a[i]+b[i];}
static void gf_sub(gf o,const gf a,const gf b){for(int i=0;i<16;i++)o[i]=a[i]-b[i];}
static void gf_mul(gf o,const gf a,const gf b){
    long long t[31];
    for(int i=0;i<31;i++)t[i]=0;
    for(int i=0;i<16;i++)for(int j=0;j<16;j++)t[i+j]+=a[i]*b[j];
    for(int i=0;i<15;i++)t[i]+=38*t[i+16];
    for(int i=0;i<16;i++)o[i]=t[i];
    car25519(o);car25519(o);
}
static void gf_sq(gf o,const gf a){gf_mul(o,a,a);}
static void inv25519(gf o,const gf in){
    gf c;for(int i=0;i<16;i++)c[i]=in[i];
    for(int a=253;a>=0;a--){gf_sq(c,c);if(a!=2&&a!=4)gf_mul(c,c,in);}
    for(int i=0;i<16;i++)o[i]=c[i];
}
static void x25519(u8 *q,const u8 *n,const u8 *p){
    u8 z[32];long long x[80];gf a,b,c,d,e,f;
    for(int i=0;i<31;i++)z[i]=n[i];
    z[31]=(u8)((n[31]&127)|64);z[0]&=248;
    unpack25519(x,p);
    for(int i=0;i<16;i++){b[i]=x[i];d[i]=a[i]=c[i]=0;}
    a[0]=1;d[0]=1;
    for(int i=254;i>=0;i--){
        int r=(z[i>>3]>>(i&7))&1;
        sel25519(a,b,r);sel25519(c,d,r);
        gf_add(e,a,c);gf_sub(a,a,c);gf_add(c,b,d);gf_sub(b,b,d);
        gf_sq(d,e);gf_sq(f,a);gf_mul(a,c,a);gf_mul(c,b,e);
        gf_add(e,a,c);gf_sub(a,a,c);gf_sq(b,a);gf_sub(c,d,f);
        gf_mul(a,c,_121665);gf_add(a,a,d);gf_mul(c,c,a);gf_mul(a,d,f);
        gf_mul(d,b,x);gf_sq(b,e);
        sel25519(a,b,r);sel25519(c,d,r);
    }
    for(int i=0;i<16;i++){x[i+16]=a[i];x[i+32]=c[i];x[i+48]=b[i];x[i+64]=d[i];}
    inv25519(x+32,x+32);
    gf_mul(x+16,x+16,x+32);
    pack25519(q,x+16);
}