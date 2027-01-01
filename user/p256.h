// Minimal secp256r1 (P-256) ECDH for TLS 1.2 servers that do not offer
// X25519 (e.g. www.bing.com / www.baidu.com).  Field arithmetic uses 8x32-bit
// little-endian limbs and bitwise reduction; correctness over speed.
#pragma once

typedef struct { u32 v[8]; } P256Fe;
typedef struct { P256Fe x,y,z; } P256Pt;

static const P256Fe p256_p={{0xffffffffu,0xffffffffu,0xffffffffu,0x00000000u,0x00000000u,0x00000000u,0x00000001u,0xffffffffu}};
static const u8 p256_gx[32]={
    0x6b,0x17,0xd1,0xf2,0xe1,0x2c,0x42,0x47,0xf8,0xbc,0xe6,0xe5,0x63,0xa4,0x40,0xf2,
    0x77,0x03,0x7d,0x81,0x2d,0xeb,0x33,0xa0,0xf4,0xa1,0x39,0x45,0xd8,0x98,0xc2,0x96};
static const u8 p256_gy[32]={
    0x4f,0xe3,0x42,0xe2,0xfe,0x1a,0x7f,0x9b,0x8e,0xe7,0xeb,0x4a,0x7c,0x0f,0x9e,0x16,
    0x2b,0xce,0x33,0x57,0x6b,0x31,0x5e,0xce,0xcb,0xb6,0x40,0x68,0x37,0xbf,0x51,0xf5};

static void p256_from_be(P256Fe *r,const u8 b[32]){
    for(int i=0;i<8;i++){
        int o=(7-i)*4;
        r->v[i]=((u32)b[o]<<24)|((u32)b[o+1]<<16)|((u32)b[o+2]<<8)|(u32)b[o+3];
    }
}
static void p256_to_be(u8 b[32],const P256Fe *a){
    for(int i=0;i<8;i++){
        u32 w=a->v[7-i];
        b[i*4]=(u8)(w>>24);b[i*4+1]=(u8)(w>>16);b[i*4+2]=(u8)(w>>8);b[i*4+3]=(u8)w;
    }
}
static int p256_is_zero(const P256Fe *a){
    u32 x=0;for(int i=0;i<8;i++)x|=a->v[i];return x==0;
}
static int p256_eq(const P256Fe *a,const P256Fe *b){
    u32 x=0;for(int i=0;i<8;i++)x|=a->v[i]^b->v[i];return x==0;
}
static int p256_cmp(const u32 *a,const u32 *b,int n){
    for(int i=n-1;i>=0;i--){if(a[i]!=b[i])return a[i]>b[i]?1:-1;}
    return 0;
}
static void p256_sub_p(P256Fe *a){
    u64 borrow=0;
    for(int i=0;i<8;i++){
        u64 sub=(u64)p256_p.v[i]+borrow;
        if((u64)a->v[i]>=sub){a->v[i]=(u32)((u64)a->v[i]-sub);borrow=0;}
        else{a->v[i]=(u32)((u64)a->v[i]+0x100000000ull-sub);borrow=1;}
    }
}
static void p256_add(P256Fe *r,const P256Fe *a,const P256Fe *b){
    u64 carry=0;
    for(int i=0;i<8;i++){
        u64 cur=(u64)a->v[i]+b->v[i]+carry;
        r->v[i]=(u32)cur;carry=cur>>32;
    }
    if(carry || p256_cmp(r->v,p256_p.v,8)>=0)p256_sub_p(r);
}
static void p256_sub(P256Fe *r,const P256Fe *a,const P256Fe *b){
    u64 borrow=0;
    for(int i=0;i<8;i++){
        u64 sub=(u64)b->v[i]+borrow;
        if((u64)a->v[i]>=sub){r->v[i]=(u32)((u64)a->v[i]-sub);borrow=0;}
        else{r->v[i]=(u32)((u64)a->v[i]+0x100000000ull-sub);borrow=1;}
    }
    if(borrow){
        // r + p mod 2^256 (result is < p)
        u64 carry=0;
        for(int i=0;i<8;i++){
            u64 cur=(u64)r->v[i]+p256_p.v[i]+carry;
            r->v[i]=(u32)cur;carry=cur>>32;
        }
    }
}
static void p256_mul(P256Fe *r,const P256Fe *a,const P256Fe *b){
    u32 t[17];
    for(int i=0;i<17;i++)t[i]=0;
    for(int i=0;i<8;i++){
        u64 carry=0;
        for(int j=0;j<8;j++){
            u64 cur=(u64)a->v[i]*b->v[j]+t[i+j]+carry;
            t[i+j]=(u32)cur;carry=cur>>32;
        }
        int k=i+8;
        while(carry && k<17){
            u64 cur=(u64)t[k]+carry;
            t[k]=(u32)cur;carry=cur>>32;k++;
        }
    }
    u32 rem[9];
    for(int i=0;i<9;i++)rem[i]=0;
    for(int bit=511;bit>=0;bit--){
        u64 carry=((t[bit>>5]>>(bit&31))&1u);
        for(int i=0;i<9;i++){
            u64 cur=((u64)rem[i]<<1)|carry;
            rem[i]=(u32)cur;carry=cur>>32;
        }
        int ge=rem[8]!=0;
        if(!ge && p256_cmp(rem,p256_p.v,8)>=0)ge=1;
        if(ge){
            u64 borrow=0;
            for(int i=0;i<8;i++){
                u64 sub=(u64)p256_p.v[i]+borrow;
                if((u64)rem[i]>=sub){rem[i]=(u32)((u64)rem[i]-sub);borrow=0;}
                else{rem[i]=(u32)((u64)rem[i]+0x100000000ull-sub);borrow=1;}
            }
            if(rem[8]>=borrow)rem[8]=(u32)(rem[8]-borrow);
        }
    }
    for(int i=0;i<8;i++)r->v[i]=rem[i];
}
static void p256_sqr(P256Fe *r,const P256Fe *a){p256_mul(r,a,a);}
static void p256_inv(P256Fe *r,const P256Fe *a){
    // a^(p-2) mod p
    static const u32 e[8]={0xfffffffdu,0xffffffffu,0xffffffffu,0x00000000u,0x00000000u,0x00000000u,0x00000001u,0xffffffffu};
    P256Fe res,base;
    for(int i=0;i<8;i++)res.v[i]=0;res.v[0]=1;
    base=*a;
    for(int i=0;i<256;i++){
        if((e[i>>5]>>(i&31))&1u){P256Fe tmp;p256_mul(&tmp,&res,&base);res=tmp;}
        P256Fe sq;p256_sqr(&sq,&base);base=sq;
    }
    *r=res;
}
static P256Pt p256_inf(void){
    P256Pt r;for(int i=0;i<8;i++){r.x.v[i]=0;r.y.v[i]=0;r.z.v[i]=0;}return r;
}
static P256Pt p256_dbl(const P256Pt *p){
    if(p256_is_zero(&p->z)||p256_is_zero(&p->y))return p256_inf();
    P256Fe z2,y2,s,m,x3,y3,z3,tmp,tmp2;
    p256_sqr(&z2,&p->z);
    p256_sqr(&y2,&p->y);
    p256_mul(&s,&p->x,&y2);
    p256_add(&s,&s,&s);p256_add(&s,&s,&s);           // S = 4*X*Y^2
    p256_sub(&tmp,&p->x,&z2);p256_add(&tmp2,&p->x,&z2);
    p256_mul(&m,&tmp,&tmp2);
    p256_add(&tmp,&m,&m);p256_add(&m,&tmp,&m);       // M = 3*(X-Z^2)*(X+Z^2)
    p256_sqr(&x3,&m);p256_add(&tmp,&s,&s);p256_sub(&x3,&x3,&tmp); // X3=M^2-2S
    p256_sqr(&tmp,&y2);p256_add(&tmp,&tmp,&tmp);p256_add(&tmp,&tmp,&tmp);p256_add(&tmp,&tmp,&tmp); // 8Y^4
    p256_sub(&tmp2,&s,&x3);p256_mul(&y3,&m,&tmp2);p256_sub(&y3,&y3,&tmp); // Y3=M(S-X3)-8Y^4
    p256_mul(&z3,&p->y,&p->z);p256_add(&z3,&z3,&z3); // Z3=2YZ
    P256Pt r;r.x=x3;r.y=y3;r.z=z3;return r;
}
static P256Pt p256_add_pt(const P256Pt *p,const P256Pt *q){
    if(p256_is_zero(&p->z))return *q;
    if(p256_is_zero(&q->z))return *p;
    P256Fe z1z1,z2z2,u1,u2,s1,s2,h,r,h2,h3,u1h2,x3,y3,z3,tmp;
    p256_sqr(&z1z1,&p->z);p256_sqr(&z2z2,&q->z);
    p256_mul(&u1,&p->x,&z2z2);p256_mul(&u2,&q->x,&z1z1);
    p256_mul(&s1,&p->y,&q->z);p256_mul(&s1,&s1,&z2z2);
    p256_mul(&s2,&q->y,&p->z);p256_mul(&s2,&s2,&z1z1);
    if(p256_eq(&u1,&u2)){
        if(p256_eq(&s1,&s2))return p256_dbl(p);
        return p256_inf();
    }
    p256_sub(&h,&u2,&u1);p256_sub(&r,&s2,&s1);
    p256_sqr(&h2,&h);p256_mul(&h3,&h,&h2);
    p256_mul(&u1h2,&u1,&h2);
    p256_sqr(&x3,&r);p256_sub(&x3,&x3,&h3);p256_add(&tmp,&u1h2,&u1h2);p256_sub(&x3,&x3,&tmp);
    p256_sub(&tmp,&u1h2,&x3);
    p256_mul(&y3,&r,&tmp);p256_mul(&tmp,&s1,&h3);p256_sub(&y3,&y3,&tmp);
    p256_mul(&z3,&h,&p->z);p256_mul(&z3,&z3,&q->z);
    P256Pt out;out.x=x3;out.y=y3;out.z=z3;return out;
}
static P256Pt p256_mul_pt(const u8 k[32],const P256Pt *base){
    P256Pt r=p256_inf();
    for(int i=0;i<32;i++){
        for(int bit=7;bit>=0;bit--){
            r=p256_dbl(&r);
            if(k[i]&(1u<<bit))r=p256_add_pt(&r,base);
        }
    }
    return r;
}
static int p256_affine_x(u8 out[32],const P256Pt *p){
    if(p256_is_zero(&p->z))return 0;
    P256Fe zi,z2,x;
    p256_inv(&zi,&p->z);
    p256_sqr(&z2,&zi);
    p256_mul(&x,&p->x,&z2);
    p256_to_be(out,&x);
    return 1;
}
static void p256_base_pub(u8 pub65[65],const u8 priv[32]){
    P256Pt g=p256_inf();
    p256_from_be(&g.x,p256_gx);p256_from_be(&g.y,p256_gy);
    for(int i=0;i<8;i++)g.z.v[i]=0;g.z.v[0]=1;
    P256Pt r=p256_mul_pt(priv,&g);
    P256Fe zi,z2,x,y;
    p256_inv(&zi,&r.z);p256_sqr(&z2,&zi);
    p256_mul(&x,&r.x,&z2);
    p256_mul(&y,&r.y,&z2);p256_mul(&y,&y,&zi);
    pub65[0]=4;
    p256_to_be(pub65+1,&x);
    p256_to_be(pub65+33,&y);
}
static int p256_shared(u8 out[32],const u8 priv[32],const u8 srv65[65]){
    if(srv65[0]!=4)return 0;
    P256Pt s=p256_inf();
    p256_from_be(&s.x,srv65+1);p256_from_be(&s.y,srv65+33);
    for(int i=0;i<8;i++)s.z.v[i]=0;s.z.v[0]=1;
    P256Pt r=p256_mul_pt(priv,&s);
    return p256_affine_x(out,&r);
}