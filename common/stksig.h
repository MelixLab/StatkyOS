#ifndef STATKY_STKSIG_H
#define STATKY_STKSIG_H
/*
 * Runtime verifier for Statky code-signature trailers.
 * Freestanding C: no libc, safe for both 32-bit and 64-bit kernel builds.
 *
 * Trailer layout matches tools/stksign.py. The OS embeds only the public
 * RSA moduli of the owner's CA and timestamp authority in trust_anchor.h.
 */
#include "trust_anchor.h"

#define STS_NONE     0u
#define STS_TRUSTED  1u
#define STS_UNKNOWN  2u   /* valid signature by a different / self-signed key */
#define STS_INVALID  3u

#define STS_HEADER_SIZE 40u
#define STS_REC_SIZE    1232u
#define STS_FOOTER_SIZE 16u
#define STS_MAX_RECS    4u
#define STS_ALG_RSA2048_SHA256 1u
#define STS_WORDS 64u
#define STS_REC_FLAG_CERT 2u
#define STS_CERT_VALID_FROM 960u
#define STS_CERT_VALID_TO   964u
#define STS_CERT_SIG        968u

typedef struct {
    unsigned algorithm;
    unsigned status;
    unsigned signedTime;
    unsigned flags;
    unsigned char serial[16];
    unsigned char thumb[16];
    char signer[64];
    char issuer[64];
    unsigned timestampTime;
    unsigned timestampOk;
} StsSigEntry;

typedef struct {
    unsigned status;          /* overall: STS_* */
    unsigned count;
    unsigned requiredPriv;    /* 0 user, 1 admin */
    unsigned hasManifest;
    unsigned coreSize;
    unsigned unsignedManifest; /* trailer exists but no signature records */
    unsigned manifestIcon;     /* optional declared icon id, 0xffffffff = none */
    StsSigEntry sig[STS_MAX_RECS];
} StsResult;

typedef int (*sts_read_fn)(void *ctx, unsigned off, void *buf, unsigned n);

/* ---------------- SHA-256 ---------------- */
typedef struct {
    unsigned h[8];
    unsigned long long bits;
    unsigned char buf[64];
    unsigned n;
} StsSha;

static const unsigned sts_k256[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};

static unsigned sts_ror(unsigned x, unsigned n) { return (x >> n) | (x << (32 - n)); }

static void sts_sha_init(StsSha *s) {
    s->h[0]=0x6a09e667u; s->h[1]=0xbb67ae85u; s->h[2]=0x3c6ef372u; s->h[3]=0xa54ff53au;
    s->h[4]=0x510e527fu; s->h[5]=0x9b05688cu; s->h[6]=0x1f83d9abu; s->h[7]=0x5be0cd19u;
    s->bits = 0; s->n = 0;
}

static void sts_sha_block(StsSha *s, const unsigned char *p) {
    unsigned w[64];
    for (unsigned i = 0; i < 16; i++)
        w[i] = ((unsigned)p[i*4] << 24) | ((unsigned)p[i*4+1] << 16) |
               ((unsigned)p[i*4+2] << 8) | (unsigned)p[i*4+3];
    for (unsigned i = 16; i < 64; i++) {
        unsigned s0 = sts_ror(w[i-15],7) ^ sts_ror(w[i-15],18) ^ (w[i-15] >> 3);
        unsigned s1 = sts_ror(w[i-2],17) ^ sts_ror(w[i-2],19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    unsigned a=s->h[0], b=s->h[1], c=s->h[2], d=s->h[3];
    unsigned e=s->h[4], f=s->h[5], g=s->h[6], h=s->h[7];
    for (unsigned i = 0; i < 64; i++) {
        unsigned S1 = sts_ror(e,6) ^ sts_ror(e,11) ^ sts_ror(e,25);
        unsigned ch = (e & f) ^ ((~e) & g);
        unsigned t1 = h + S1 + ch + sts_k256[i] + w[i];
        unsigned S0 = sts_ror(a,2) ^ sts_ror(a,13) ^ sts_ror(a,22);
        unsigned maj = (a & b) ^ (a & c) ^ (b & c);
        unsigned t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0]+=a; s->h[1]+=b; s->h[2]+=c; s->h[3]+=d;
    s->h[4]+=e; s->h[5]+=f; s->h[6]+=g; s->h[7]+=h;
}

static void sts_sha_update(StsSha *s, const void *data, unsigned len) {
    const unsigned char *p = (const unsigned char *)data;
    s->bits += (unsigned long long)len * 8u;
    while (len) {
        unsigned take = 64u - s->n;
        if (take > len) take = len;
        for (unsigned i = 0; i < take; i++) s->buf[s->n + i] = p[i];
        s->n += take; p += take; len -= take;
        if (s->n == 64u) { sts_sha_block(s, s->buf); s->n = 0; }
    }
}

static void sts_sha_final(StsSha *s, unsigned char out[32]) {
    unsigned long long bits = s->bits;
    unsigned char pad = 0x80;
    sts_sha_update(s, &pad, 1);
    unsigned char zero = 0;
    while (s->n != 56u) sts_sha_update(s, &zero, 1);
    unsigned char lenb[8];
    for (unsigned i = 0; i < 8; i++) lenb[i] = (unsigned char)(bits >> (56 - i*8));
    /* Append length without updating s->bits again. */
    for (unsigned i = 0; i < 8; i++) s->buf[s->n + i] = lenb[i];
    sts_sha_block(s, s->buf);
    for (unsigned i = 0; i < 8; i++) {
        out[i*4]   = (unsigned char)(s->h[i] >> 24);
        out[i*4+1] = (unsigned char)(s->h[i] >> 16);
        out[i*4+2] = (unsigned char)(s->h[i] >> 8);
        out[i*4+3] = (unsigned char)(s->h[i]);
    }
}

static void sts_sha256(const void *data, unsigned len, unsigned char out[32]) {
    StsSha s;
    sts_sha_init(&s);
    sts_sha_update(&s, data, len);
    sts_sha_final(&s, out);
}

/* ---------------- RSA-2048 PKCS#1 v1.5 SHA-256 verify (e = 65537) ---------------- */
typedef struct { unsigned w[STS_WORDS]; } StsBn;

static void sts_bn_load(StsBn *r, const unsigned char *be) {
    for (unsigned i = 0; i < STS_WORDS; i++) {
        unsigned o = (STS_WORDS - 1u - i) * 4u;
        r->w[i] = ((unsigned)be[o] << 24) | ((unsigned)be[o+1] << 16) |
                  ((unsigned)be[o+2] << 8) | (unsigned)be[o+3];
    }
}

static int sts_bn_lt(const StsBn *a, const StsBn *b) {
    for (int i = (int)STS_WORDS - 1; i >= 0; i--) {
        if (a->w[i] < b->w[i]) return 1;
        if (a->w[i] > b->w[i]) return 0;
    }
    return 0;
}

static int sts_memeq(const void *a, const void *b, unsigned n) {
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    unsigned d = 0;
    for (unsigned i = 0; i < n; i++) d |= (unsigned)(x[i] ^ y[i]);
    return d == 0;
}

static void sts_mont_mul(StsBn *r, const StsBn *a, const StsBn *b,
                         const StsBn *m, unsigned m0inv) {
    unsigned t[STS_WORDS + 2];
    for (unsigned i = 0; i < STS_WORDS + 2; i++) t[i] = 0;
    for (unsigned i = 0; i < STS_WORDS; i++) {
        unsigned long long carry = 0;
        unsigned bi = b->w[i];
        for (unsigned j = 0; j < STS_WORDS; j++) {
            unsigned long long cur = (unsigned long long)a->w[j] * bi + t[j] + carry;
            t[j] = (unsigned)cur; carry = cur >> 32;
        }
        unsigned long long cur = (unsigned long long)t[STS_WORDS] + carry;
        t[STS_WORDS] = (unsigned)cur;
        t[STS_WORDS + 1] = (unsigned)(cur >> 32);
        unsigned u = t[0] * m0inv;
        carry = ((unsigned long long)u * m->w[0] + t[0]) >> 32;
        for (unsigned j = 1; j < STS_WORDS; j++) {
            cur = (unsigned long long)u * m->w[j] + t[j] + carry;
            t[j - 1] = (unsigned)cur; carry = cur >> 32;
        }
        cur = (unsigned long long)t[STS_WORDS] + carry;
        t[STS_WORDS - 1] = (unsigned)cur;
        t[STS_WORDS] = (unsigned)((unsigned long long)t[STS_WORDS + 1] + (cur >> 32));
        t[STS_WORDS + 1] = 0;
    }
    int ge = t[STS_WORDS] != 0;
    if (!ge) {
        ge = 1;
        for (int i = (int)STS_WORDS - 1; i >= 0; i--) {
            if (t[i] > m->w[i]) { ge = 1; break; }
            if (t[i] < m->w[i]) { ge = 0; break; }
        }
    }
    if (ge) {
        unsigned long long borrow = 0;
        for (unsigned j = 0; j < STS_WORDS; j++) {
            unsigned long long sub = (unsigned long long)m->w[j] + borrow;
            unsigned long long tj = t[j];
            if (tj >= sub) { t[j] = (unsigned)(tj - sub); borrow = 0; }
            else { t[j] = (unsigned)(tj + (1ULL << 32) - sub); borrow = 1; }
        }
    }
    for (unsigned i = 0; i < STS_WORDS; i++) r->w[i] = t[i];
}

static void sts_double_mod(StsBn *r, const StsBn *m) {
    unsigned carry = 0;
    for (unsigned i = 0; i < STS_WORDS; i++) {
        unsigned nw = (r->w[i] << 1) | carry;
        carry = r->w[i] >> 31;
        r->w[i] = nw;
    }
    int ge = carry != 0;
    if (!ge) {
        ge = 1;
        for (int i = (int)STS_WORDS - 1; i >= 0; i--) {
            if (r->w[i] > m->w[i]) { ge = 1; break; }
            if (r->w[i] < m->w[i]) { ge = 0; break; }
        }
    }
    if (ge) {
        unsigned long long borrow = 0;
        for (unsigned j = 0; j < STS_WORDS; j++) {
            unsigned long long sub = (unsigned long long)m->w[j] + borrow;
            unsigned long long tj = r->w[j];
            if (tj >= sub) { r->w[j] = (unsigned)(tj - sub); borrow = 0; }
            else { r->w[j] = (unsigned)(tj + (1ULL << 32) - sub); borrow = 1; }
        }
    }
}

static int sts_rsa_verify_digest(const unsigned char n_be[256],
                                 const unsigned char sig_be[256],
                                 const unsigned char digest[32]) {
    StsBn n, s;
    sts_bn_load(&n, n_be);
    if ((n.w[0] & 1u) == 0) return 0;
    if (n.w[STS_WORDS - 1] == 0) return 0;
    sts_bn_load(&s, sig_be);
    if (sts_bn_lt(&n, &s)) return 0;

    unsigned inv = n.w[0];
    for (unsigned k = 0; k < 5; k++) inv *= 2u - n.w[0] * inv;
    unsigned m0inv = 0u - inv;

    StsBn one, r2, x, res;
    for (unsigned i = 0; i < STS_WORDS; i++) { one.w[i] = 0; r2.w[i] = 0; }
    one.w[0] = 1;
    r2.w[0] = 1;
    for (unsigned i = 0; i < 4096; i++) sts_double_mod(&r2, &n);

    sts_mont_mul(&x, &s, &r2, &n, m0inv);
    for (unsigned i = 0; i < STS_WORDS; i++) res.w[i] = x.w[i];
    for (unsigned i = 0; i < 16; i++) sts_mont_mul(&res, &res, &res, &n, m0inv);
    sts_mont_mul(&res, &res, &x, &n, m0inv);
    sts_mont_mul(&res, &res, &one, &n, m0inv);

    unsigned char got[256];
    for (unsigned i = 0; i < STS_WORDS; i++) {
        unsigned o = (STS_WORDS - 1u - i) * 4u;
        got[o]   = (unsigned char)(res.w[i] >> 24);
        got[o+1] = (unsigned char)(res.w[i] >> 16);
        got[o+2] = (unsigned char)(res.w[i] >> 8);
        got[o+3] = (unsigned char)(res.w[i]);
    }
    static const unsigned char prefix[19] = {
        0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x01,0x05,0x00,0x04,0x20
    };
    unsigned char want[256];
    want[0] = 0; want[1] = 1;
    unsigned ps = 256u - 3u - 19u - 32u;
    for (unsigned i = 0; i < ps; i++) want[2 + i] = 0xff;
    want[2 + ps] = 0;
    for (unsigned i = 0; i < 19; i++) want[3 + ps + i] = prefix[i];
    for (unsigned i = 0; i < 32; i++) want[3 + ps + 19 + i] = digest[i];
    return sts_memeq(got, want, 256);
}

/* ---------------- Trailer inspection ---------------- */
static unsigned sts_get32(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static void sts_put32(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

static void sts_cstr_copy(char dst[64], const unsigned char *src) {
    unsigned i = 0;
    for (; i < 63 && src[i]; i++) dst[i] = (char)src[i];
    dst[i] = 0;
}

static void sts_hash_begin(StsSha *s, const char *domain, unsigned dlen,
                           const unsigned char fileDigest[32]) {
    sts_sha_init(s);
    sts_sha_update(s, domain, dlen);
    sts_sha_update(s, fileDigest, 32);
}

static unsigned sts_record_digest(const unsigned char *rec, const unsigned char fileDigest[32],
                                  unsigned coreSize, unsigned char out[32]) {
    unsigned char b[4];
    StsSha s;
    sts_hash_begin(&s, "STKSIG1-META1", 13, fileDigest);
    sts_put32(b, coreSize); sts_sha_update(&s, b, 4);
    sts_sha_update(&s, rec + 8, 4);        /* algorithm */
    sts_sha_update(&s, rec + 12, 4);       /* req_priv */
    sts_sha_update(&s, rec + 16, 4);       /* signed_time */
    sts_sha_update(&s, rec + 20, 4);       /* flags */
    sts_sha_update(&s, rec + 24, 16);      /* serial */
    sts_sha_update(&s, rec + 40, 64);      /* signer */
    sts_sha_update(&s, rec + 104, 64);     /* issuer */
    sts_sha_update(&s, rec + 168, 256);    /* pub_n */
    sts_sha_final(&s, out);
    return 1;
}

static unsigned sts_tsa_digest(const unsigned char *rec, const unsigned char fileDigest[32],
                               unsigned coreSize, unsigned char out[32]) {
    unsigned char b[4];
    StsSha s;
    sts_hash_begin(&s, "STKTSA1", 7, fileDigest);
    sts_sha_update(&s, rec + 424, 256);    /* signature */
    sts_put32(b, coreSize); sts_sha_update(&s, b, 4);
    sts_sha_update(&s, rec + 16, 4);       /* signed_time */
    sts_sha_update(&s, rec + 696, 4);      /* ts_time */
    sts_sha_final(&s, out);
    return 1;
}

static unsigned sts_cert_digest(const unsigned char *rec, unsigned char out[32]) {
    /* STKCERT1 || subject(64) || issuer(64) || serial(16) || pub_n(256)
     *          || le32(e=65537) || le32(valid_from) || le32(valid_to) */
    unsigned char b[4];
    StsSha s;
    sts_sha_init(&s);
    sts_sha_update(&s, "STKCERT1", 8);
    sts_sha_update(&s, rec + 40, 64);      /* signer == certificate subject */
    sts_sha_update(&s, rec + 104, 64);     /* issuer */
    sts_sha_update(&s, rec + 24, 16);      /* serial */
    sts_sha_update(&s, rec + 168, 256);    /* public modulus */
    sts_put32(b, 65537u); sts_sha_update(&s, b, 4);
    sts_sha_update(&s, rec + STS_CERT_VALID_FROM, 4);
    sts_sha_update(&s, rec + STS_CERT_VALID_TO, 4);
    sts_sha_final(&s, out);
    return 1;
}

/* Trust the signer if it is the embedded root CA itself, or if the record
 * carries a CA-issued code-signing certificate whose signature verifies under
 * the embedded root CA and whose validity covers the signing time. */
static int sts_record_trusted(const unsigned char *rec, unsigned signedTime) {
    if (sts_memeq(rec + 168, sts_ca_n, 256)) return 1;
    if ((sts_get32(rec + 20) & STS_REC_FLAG_CERT) == 0) return 0;
    unsigned vf = sts_get32(rec + STS_CERT_VALID_FROM);
    unsigned vt = sts_get32(rec + STS_CERT_VALID_TO);
    if (signedTime < vf || signedTime > vt) return 0;
    unsigned char cd[32];
    sts_cert_digest(rec, cd);
    return sts_rsa_verify_digest(sts_ca_n, rec + STS_CERT_SIG, cd);
}

static void sts_inspect(sts_read_fn rd, void *ctx, unsigned total, StsResult *out) {
    static unsigned char rec[STS_REC_SIZE];
    static unsigned char chunk[512];
    static unsigned char hdr[STS_HEADER_SIZE];
    static unsigned char foot[STS_FOOTER_SIZE];
    out->status = STS_NONE;
    out->count = 0;
    out->requiredPriv = 0;
    out->hasManifest = 0;
    out->coreSize = total;
    out->unsignedManifest = 0;
    out->manifestIcon = 0xffffffffu;
    for (unsigned i = 0; i < STS_MAX_RECS; i++) {
        out->sig[i].status = STS_NONE;
        out->sig[i].timestampOk = 0;
    }
    if (total < STS_FOOTER_SIZE) return;
    if (rd(ctx, total - STS_FOOTER_SIZE, foot, STS_FOOTER_SIZE) < 0) return;
    if (!sts_memeq(foot + 8, "STKEND01", 8)) return;
    unsigned tsize = sts_get32(foot);
    if (tsize < STS_HEADER_SIZE + STS_FOOTER_SIZE || tsize > total) return;
    unsigned start = total - tsize;
    if (rd(ctx, start, hdr, STS_HEADER_SIZE) < 0) return;
    if (!sts_memeq(hdr, "STKSIG01", 8)) return;
    unsigned version = sts_get32(hdr + 8);
    unsigned count = sts_get32(hdr + 16);
    unsigned reqPriv = sts_get32(hdr + 20);
    unsigned coreSize = sts_get32(hdr + 24);
    if (version != 1u || count > STS_MAX_RECS || coreSize != start) return;
    if (STS_HEADER_SIZE + count * STS_REC_SIZE + STS_FOOTER_SIZE != tsize) return;

    out->hasManifest = 1;
    out->unsignedManifest = (count == 0) ? 1u : 0u;
    out->requiredPriv = reqPriv > 1u ? 1u : reqPriv;
    out->coreSize = coreSize;
    /* Optional manifest icon hint (reserved header word, 1-based; 0 = absent). */
    {
        unsigned mi = sts_get32(hdr + 28);
        if (mi >= 1u && mi <= 24u) out->manifestIcon = mi - 1u;
    }

    /* Hash the original executable bytes, not the appended signature trailer. */
    StsSha hs;
    sts_sha_init(&hs);
    unsigned off = 0;
    while (off < coreSize) {
        unsigned n = coreSize - off;
        if (n > sizeof chunk) n = sizeof chunk;
        if (rd(ctx, off, chunk, n) < 0) return;
        sts_sha_update(&hs, chunk, n);
        off += n;
    }
    unsigned char fileDigest[32];
    sts_sha_final(&hs, fileDigest);

    unsigned parsed = 0;
    unsigned allTrusted = 1;
    unsigned anyInvalid = 0;
    for (unsigned i = 0; i < count && i < STS_MAX_RECS; i++) {
        unsigned roff = start + STS_HEADER_SIZE + i * STS_REC_SIZE;
        if (rd(ctx, roff, rec, STS_REC_SIZE) < 0) break;
        if (!sts_memeq(rec, "SIGR", 4) || sts_get32(rec + 4) != STS_REC_SIZE) continue;
        StsSigEntry *e = &out->sig[parsed];
        e->algorithm = sts_get32(rec + 8);
        e->signedTime = sts_get32(rec + 16);
        e->flags = sts_get32(rec + 20);
        for (unsigned k = 0; k < 16; k++) e->serial[k] = rec[24 + k];
        sts_cstr_copy(e->signer, rec + 40);
        sts_cstr_copy(e->issuer, rec + 104);
        unsigned char pubthumb[32];
        sts_sha256(rec + 168, 256, pubthumb);
        for (unsigned k = 0; k < 16; k++) e->thumb[k] = pubthumb[k];

        unsigned char digest[32];
        sts_record_digest(rec, fileDigest, coreSize, digest);
        int valid = 0;
        if (e->algorithm == STS_ALG_RSA2048_SHA256)
            valid = sts_rsa_verify_digest(rec + 168, rec + 424, digest);
        int isCA = sts_record_trusted(rec, e->signedTime);
        if (!valid) { e->status = STS_INVALID; anyInvalid = 1; allTrusted = 0; }
        else if (isCA) { e->status = STS_TRUSTED; }
        else { e->status = STS_UNKNOWN; allTrusted = 0; }

        unsigned tsFlags = sts_get32(rec + 700);
        e->timestampTime = sts_get32(rec + 696);
        if (tsFlags & 1u) {
            unsigned char tsDigest[32];
            sts_tsa_digest(rec, fileDigest, coreSize, tsDigest);
            if (sts_rsa_verify_digest(sts_tsa_n, rec + 704, tsDigest))
                e->timestampOk = 1;
        }
        parsed++;
    }
    out->count = parsed;
    if (count == 0 || parsed == 0) {
        out->status = (count == 0) ? STS_NONE : STS_INVALID;
    } else if (parsed == count && allTrusted) {
        out->status = STS_TRUSTED;
    } else if (anyInvalid || parsed != count) {
        out->status = STS_INVALID;
    } else {
        out->status = STS_UNKNOWN;
    }
}

#endif
