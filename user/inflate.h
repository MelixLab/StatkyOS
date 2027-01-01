// Minimal gzip/DEFLATE (RFC 1951/1952) decompressor for NetSvc.
// Supports stored, fixed-Huffman and dynamic-Huffman blocks. Output is
// bounded; if the page is larger than cap we keep the prefix we could decode.
#pragma once

typedef struct {
    const u8 *in; unsigned inlen, inpos;
    u32 bitbuf; int bitcnt;
    u8 *out; unsigned outcap, outlen;
    int full;
} InfState;

static int inf_get(InfState *s, int n) {
    if (n == 0) return 0;
    while (s->bitcnt < n) {
        if (s->inpos >= s->inlen) return -1;
        s->bitbuf |= (u32)s->in[s->inpos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    int v = (int)(s->bitbuf & ((1u << n) - 1u));
    s->bitbuf >>= n;
    s->bitcnt -= n;
    return v;
}

typedef struct { short count[16]; short symbol[288]; } InfHuf;

static void inf_build(InfHuf *h, const u8 *len, int n) {
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    short offs[16];
    int sum = 0;
    for (int i = 1; i <= 15; i++) { offs[i] = (short)sum; sum += h->count[i]; }
    for (int i = 0; i < n; i++) if (len[i]) h->symbol[offs[len[i]]++] = (short)i;
}

static int inf_decode(InfState *s, const InfHuf *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        int b = inf_get(s, 1);
        if (b < 0) return -1;
        code |= b;
        int c = h->count[len];
        if (code - first < c) return h->symbol[index + (code - first)];
        index += c;
        first += c;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static const u16 inf_len_base[29] = {
    3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
};
static const u8 inf_len_extra[29] = {
    0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
};
static const u16 inf_dist_base[30] = {
    1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
};
static const u8 inf_dist_extra[30] = {
    0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
};

static void inf_block(InfState *s, const InfHuf *lit, const InfHuf *dist) {
    for (;;) {
        if (s->full) return;
        int sym = inf_decode(s, lit);
        if (sym < 0) return;
        if (sym < 256) {
            if (s->outlen >= s->outcap) { s->full = 1; return; }
            s->out[s->outlen++] = (u8)sym;
        } else if (sym == 256) {
            return;
        } else {
            sym -= 257;
            if (sym >= 29) return;
            int eb = inf_len_extra[sym];
            int ebv = inf_get(s, eb);
            if (ebv < 0) return;
            int length = (int)inf_len_base[sym] + ebv;
            int ds = inf_decode(s, dist);
            if (ds < 0 || ds >= 30) return;
            int deb = inf_dist_extra[ds];
            int dev = inf_get(s, deb);
            if (dev < 0) return;
            unsigned d = (unsigned)inf_dist_base[ds] + (unsigned)dev;
            if (d > s->outlen) return;
            for (int i = 0; i < length; i++) {
                if (s->outlen >= s->outcap) { s->full = 1; return; }
                s->out[s->outlen] = s->out[s->outlen - d];
                s->outlen++;
            }
        }
    }
}

static int inf_stored(InfState *s) {
    // stored blocks start on the next byte boundary
    int drop = s->bitcnt & 7;
    if (drop && inf_get(s, drop) < 0) return -1;
    int lo = inf_get(s, 16);
    if (lo < 0) return -1;
    int l = lo; // little-endian comes out naturally from LSB-first bits
    int nl = inf_get(s, 16);
    if (nl < 0) return -1;
    if ((l ^ 0xffff) != nl) return -1;
    for (int i = 0; i < l; i++) {
        int b;
        if (s->bitcnt >= 8) { b = (int)(s->bitbuf & 0xffu); s->bitbuf >>= 8; s->bitcnt -= 8; }
        else {
            if (s->inpos >= s->inlen) return -1;
            b = s->in[s->inpos++];
        }
        if (s->outlen >= s->outcap) { s->full = 1; return 0; }
        s->out[s->outlen++] = (u8)b;
    }
    return 0;
}

static int inf_fixed_ready;
static InfHuf inf_fix_lit, inf_fix_dist;

static int inf_dynamic2(InfState *s) {
    static const u8 order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    int hlit = inf_get(s, 5); if (hlit < 0) return -1; hlit += 257;
    int hdist = inf_get(s, 5); if (hdist < 0) return -1; hdist += 1;
    int hclen = inf_get(s, 4); if (hclen < 0) return -1; hclen += 4;
    u8 cl[19]; for (int i = 0; i < 19; i++) cl[i] = 0;
    for (int i = 0; i < hclen; i++) {
        int v = inf_get(s, 3); if (v < 0) return -1;
        cl[order[i]] = (u8)v;
    }
    InfHuf ch; inf_build(&ch, cl, 19);
    u8 lens[320];
    int n = 0, total = hlit + hdist;
    while (n < total) {
        int sym = inf_decode(s, &ch);
        if (sym < 0) return -1;
        if (sym < 16) {
            if (n >= 320) return -1;
            lens[n++] = (u8)sym;
        } else if (sym == 16) {
            if (n == 0) return -1;
            int rep = inf_get(s, 2); if (rep < 0) return -1; rep += 3;
            u8 prev = lens[n - 1];
            while (rep-- > 0 && n < total) lens[n++] = prev;
        } else if (sym == 17) {
            int rep = inf_get(s, 3); if (rep < 0) return -1; rep += 3;
            while (rep-- > 0 && n < total) lens[n++] = 0;
        } else if (sym == 18) {
            int rep = inf_get(s, 7); if (rep < 0) return -1; rep += 11;
            while (rep-- > 0 && n < total) lens[n++] = 0;
        } else return -1;
    }
    InfHuf lit, dist;
    inf_build(&lit, lens, hlit);
    inf_build(&dist, lens + hlit, hdist);
    inf_block(s, &lit, &dist);
    return 0;
}

static int inf_fixed(InfState *s) {
    if (!inf_fixed_ready) {
        u8 l[288];
        for (int i = 0; i <= 143; i++) l[i] = 8;
        for (int i = 144; i <= 255; i++) l[i] = 9;
        for (int i = 256; i <= 279; i++) l[i] = 7;
        for (int i = 280; i <= 287; i++) l[i] = 8;
        inf_build(&inf_fix_lit, l, 288);
        u8 d[32]; for (int i = 0; i < 32; i++) d[i] = 5;
        inf_build(&inf_fix_dist, d, 32);
        inf_fixed_ready = 1;
    }
    inf_block(s, &inf_fix_lit, &inf_fix_dist);
    return 0;
}

// Returns decompressed length, 0 if input is not a supported gzip stream.
static unsigned gzip_inflate(const u8 *in, unsigned inlen, u8 *out, unsigned cap) {
    if (inlen < 18 || in[0] != 0x1f || in[1] != 0x8b || in[2] != 8) return 0;
    u8 flg = in[3];
    unsigned p = 10;
    if (flg & 4) {
        if (p + 2 > inlen) return 0;
        unsigned xl = (unsigned)in[p] | ((unsigned)in[p + 1] << 8);
        p += 2 + xl;
    }
    if (flg & 8) { while (p < inlen && in[p]) p++; p++; }
    if (flg & 16) { while (p < inlen && in[p]) p++; p++; }
    if (flg & 2) p += 2;
    if (p >= inlen) return 0;
    InfState s; s.in = in + p; s.inlen = inlen - p; s.inpos = 0;
    s.bitbuf = 0; s.bitcnt = 0; s.out = out; s.outcap = cap; s.outlen = 0; s.full = 0;
    int last = 0;
    while (!last && !s.full) {
        int b = inf_get(&s, 1); if (b < 0) break; last = b;
        int type = inf_get(&s, 2); if (type < 0) break;
        if (type == 0) { if (inf_stored(&s) < 0) break; }
        else if (type == 1) { inf_fixed(&s); }
        else if (type == 2) { if (inf_dynamic2(&s) < 0) break; }
        else break;
    }
    return s.outlen;
}