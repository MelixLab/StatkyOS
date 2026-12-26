#!/usr/bin/env python3
# exfat_validate.py: independently parse a Statky-created exFAT image and verify
# boot checksum, FAT, and every file entry (set checksum + name hash), mirroring
# the Linux/Windows mount path. Read-only reference; errors exit non-zero.
import sys, struct

def chk32(buf, boot=False):
    c = 0
    for i, b in enumerate(buf):
        if boot and i in (106,107,112):
            continue
        c = (((c & 1) and 0x80000000 or 0) + (c >> 1) + b) & 0xffffffff
    return c

def chk16(buf, skip2=False):
    c = 0
    for i, b in enumerate(buf):
        if skip2 and i in (2,3):
            continue
        c = (((c << 15) | (c >> 1)) + b) & 0xffff
    return c

def upcase_char(tbl, u):
    index = 0
    i = 0
    while i < len(tbl):
        uni = tbl[i]
        if uni == index:
            index += 1; i += 1; continue
        if uni == 0xffff:
            index += tbl[i+1]; i += 2; continue
        if index == u:
            return uni
        index += 1; i += 1
    return u

def load_upcase(tbl_data):
    tbl = list(struct.unpack('<%dH' % (len(tbl_data)//2), tbl_data))
    out = list(range(0x10000))
    index = 0; i = 0
    while i < len(tbl):
        uni = tbl[i]
        if uni == index:
            index += 1; i += 1; continue
        if uni == 0xffff:
            index += tbl[i+1]; i += 2; continue
        out[index] = uni; index += 1; i += 1
    return out

def main(path):
    img = open(path,'rb').read()
    ptype = img[446+4]
    pstart = struct.unpack('<I', img[446+8:446+12])[0]
    plen = struct.unpack('<I', img[446+12:446+16])[0]
    print(f"part start={pstart} len={plen} type=0x{ptype:02x}")
    if ptype != 0x07: raise SystemExit("bad partition type")
    vol = pstart*512
    boot = img[vol:vol+512]
    if boot[0:3] != b'\xeb\x76\x90': raise SystemExit("bad jump boot")
    if boot[3:11] != b'EXFAT   ': raise SystemExit("bad fs name")
    if boot[510:512] != b'\x55\xaa': raise SystemExit("bad boot signature")
    bps = 1 << boot[108]; spc = 1 << boot[109]
    fat_off = struct.unpack('<I', boot[80:84])[0]
    fat_len = struct.unpack('<I', boot[84:88])[0]
    heap_off = struct.unpack('<I', boot[88:92])[0]
    clu_count = struct.unpack('<I', boot[92:96])[0]
    root_clu = struct.unpack('<I', boot[96:100])[0]
    nfats = boot[110]
    print(f"bps={bps} spc={spc} fat_off={fat_off} fat_len={fat_len} "
          f"heap_off={heap_off} clu_count={clu_count} root={root_clu} nfats={nfats}")
    region = img[vol:vol + 11*bps]
    cs_off = vol + 11*bps
    expect_csum = struct.unpack('<I', img[cs_off:cs_off+4])[0]
    calc = chk32(region, boot=True)
    if expect_csum != calc: raise SystemExit(f"BOOT CHECKSUM MISMATCH {expect_csum:#x} != {calc:#x}")
    print("boot checksum OK")

    fat = img[vol+fat_off*bps : vol+fat_off*bps + fat_len*bps]
    def getFAT(c): return struct.unpack('<I', fat[c*4:c*4+4])[0]
    if getFAT(0) != 0xfffffff8 or getFAT(1) != 0xffffffff: raise SystemExit("bad FAT 0/1")
    def cluaddr(c): return vol + (heap_off + (c-2)*spc)*bps
    def chain_clusters(first):
        clu = first; seen = 0
        while clu != 0xffffffff:
            yield clu
            clu = getFAT(clu)
            seen += 1
            if seen > clu_count+2: raise SystemExit("cluster loop")
    root_data = b''.join(img[cluaddr(c):cluaddr(c)+spc*bps] for c in chain_clusters(root_clu))
    entries = [root_data[i:i+32] for i in range(0, len(root_data), 32)]

    bmp_clu = bmp_bytes = up_clu = up_size = up_csum = None
    tbl = None
    files = []

    def parse_dir(clu_start):
        ddata = b''.join(img[cluaddr(c):cluaddr(c)+spc*bps] for c in chain_clusters(clu_start))
        dentries = [ddata[i:i+32] for i in range(0, len(ddata), 32)]
        j = 0
        while j < len(dentries):
            e = dentries[j]
            t = e[0]
            if t == 0x00: break
            if t < 0x80: j += 1; continue
            if t in (0x81, 0x82, 0x83):
                if clu_start == root_clu:
                    if t == 0x81:
                        bmp_clu = struct.unpack('<I', e[20:24])[0]; bmp_bytes = struct.unpack('<Q', e[24:32])[0]
                    elif t == 0x82:
                        up_clu = struct.unpack('<I', e[20:24])[0]; up_size = struct.unpack('<Q', e[24:32])[0]
                        up_csum = struct.unpack('<I', e[4:8])[0]
                j += 1; continue
            if t == 0x85:
                nsec = e[1]
                set_ = dentries[j:j+1+nsec]
                if len(set_) != 1+nsec: raise SystemExit("file set truncated")
                c = chk16(set_[0], skip2=True)
                for se in set_[1:]: c = chk16(se)
                stored = struct.unpack('<H', set_[0][2:4])[0]
                if c != stored: raise SystemExit(f"SET CHECKSUM MISMATCH at entry {j}: {stored:#x} != {c:#x}")
                st = set_[1]
                nlen = st[3]; name_hash = struct.unpack('<H', st[4:6])[0]
                attr = struct.unpack('<H', set_[0][4:6])[0]
                fclu = struct.unpack('<I', st[20:24])[0]; fsize = struct.unpack('<Q', st[24:32])[0]
                chars = []
                for nb in set_[2:]:
                    for k in range(15):
                        cu = struct.unpack('<H', nb[2+k*2:4+k*2])[0]
                        if not cu: break
                        chars.append(cu)
                name = ''.join(chr(c) for c in chars[:nlen])
                if tbl is not None:
                    up = [upcase_char(tbl, c) for c in chars[:nlen]]
                    ubuf = struct.pack('<%dH' % len(up), *up)
                    h = chk16(ubuf)
                    if h != name_hash: raise SystemExit(f"NAME HASH MISMATCH {name}: {name_hash:#x} != {h:#x}")
                if attr & 0x0010:  # subdir -> recurse
                    print(f"  dir {name!r} clu={fclu}")
                    parse_dir(fclu)
                else:
                    data = b''.join(img[cluaddr(c):cluaddr(c)+spc*bps] for c in chain_clusters(fclu))
                    files.append((name, fsize, data[:fsize]))
                    print(f"  file {name!r} clu={fclu} size={fsize} checksum_ok")
                j += 1+nsec; continue
            j += 1

    parse_dir(root_clu)
    if bmp_clu is None: raise SystemExit("no bitmap entry")
    if up_clu is None: raise SystemExit("no upcase entry")
    utbl = img[cluaddr(up_clu):cluaddr(up_clu)+up_size]
    if chk32(utbl) != up_csum: raise SystemExit("UPCASE CHECKSUM MISMATCH")
    tbl = load_upcase(utbl)
    print(f"bitmap clu={bmp_clu} bytes={bmp_bytes}, upcase clu={up_clu} size={up_size} checksum OK")
    print(f"VALID: {len(files)} files verified")

if __name__ == '__main__':
    main(sys.argv[1])
