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
    if boot[104:106]!=bytes([0,1]) or bps!=512 or spc!=1 or nfats!=1:
        raise SystemExit("unsupported exFAT geometry or version")
    if heap_off+clu_count>plen or vol+plen*bps>len(img):
        raise SystemExit("truncated exFAT volume")
    if img[cs_off:cs_off+bps]!=struct.pack('<I',calc)*(bps//4):
        raise SystemExit("bad checksum sector")
    if img[vol:vol+12*bps]!=img[vol+12*bps:vol+24*bps]:
        raise SystemExit("backup boot region mismatch")
    print("boot checksum OK")

    fat = img[vol+fat_off*bps : vol+fat_off*bps + fat_len*bps]
    def getFAT(c): return struct.unpack('<I', fat[c*4:c*4+4])[0]
    if getFAT(0) != 0xfffffff8 or getFAT(1) != 0xffffffff: raise SystemExit("bad FAT 0/1")
    def cluaddr(c): return vol + (heap_off + (c-2)*spc)*bps
    used=set()
    def claim(first,size):
        count=(size+bps-1)//bps
        if not count:
            if first: raise SystemExit("empty extent has a cluster")
            return
        if first<2 or first+count>clu_count+2: raise SystemExit("extent outside heap")
        for cluster in range(first,first+count):
            if cluster in used: raise SystemExit(f"overlap at cluster {cluster}")
            used.add(cluster)
    def chain_clusters(first):
        clu = first; seen = 0
        while clu != 0xffffffff:
            yield clu
            clu = getFAT(clu)
            seen += 1
            if seen > clu_count+2: raise SystemExit("cluster loop")
    root_data = b''.join(img[cluaddr(c):cluaddr(c)+spc*bps] for c in chain_clusters(root_clu))

    for cluster in chain_clusters(root_clu): claim(cluster,bps)
    meta = {}  # holds bmp_clu, up_clu, etc captured during the recursive walk
    tbl = None
    for k in range(0,len(root_data),32):
        if root_data[k]==0x82:
            c,size=struct.unpack_from('<IQ',root_data,k+20)
            tbl=load_upcase(img[cluaddr(c):cluaddr(c)+size])
            break
    if not tbl: raise SystemExit("missing upcase")
    files = []

    def parse_dir(clu_start, length=None):
        nonlocal tbl
        ddata = b''.join(img[cluaddr(c):cluaddr(c)+spc*bps] for c in (chain_clusters(clu_start) if length is None else range(clu_start,clu_start+length//(spc*bps))))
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
                        meta['bmp_clu'] = struct.unpack('<I', e[20:24])[0]; meta['bmp_bytes'] = struct.unpack('<Q', e[24:32])[0]
                    elif t == 0x82:
                        meta['up_clu'] = struct.unpack('<I', e[20:24])[0]; meta['up_size'] = struct.unpack('<Q', e[24:32])[0]
                        meta['up_csum'] = struct.unpack('<I', e[4:8])[0]
                j += 1; continue
            if t == 0x85:
                nsec = e[1]
                set_ = dentries[j:j+1+nsec]
                if len(set_) != 1+nsec: raise SystemExit("file set truncated")
                c = chk16(bytes().join(set_), skip2=True)
                stored = struct.unpack('<H', set_[0][2:4])[0]
                if c != stored: raise SystemExit(f"SET CHECKSUM MISMATCH at entry {j}: {stored:#x} != {c:#x}")
                st = set_[1]
                nlen = st[3]; name_hash = struct.unpack('<H', st[4:6])[0]
                attr = struct.unpack('<H', set_[0][4:6])[0]
                fclu = struct.unpack('<I', st[20:24])[0]; fsize = struct.unpack('<Q', st[24:32])[0]
                if st[0]!=0xc0 or (fsize and not st[1]&2):
                    raise SystemExit("expected contiguous stream")
                if attr&16 and (not fsize or fsize%bps): raise SystemExit("invalid directory length")
                claim(fclu,fsize)
                chars = []
                for nb in set_[2:]:
                    for k in range(15):
                        cu = struct.unpack('<H', nb[2+k*2:4+k*2])[0]
                        if not cu: break
                        chars.append(cu)
                name = ''.join(chr(c) for c in chars[:nlen])
                if tbl is not None:
                    up = [tbl[c] for c in chars[:nlen]]
                    ubuf = struct.pack('<%dH' % len(up), *up)
                    h = chk16(ubuf)
                    if h != name_hash: raise SystemExit(f"NAME HASH MISMATCH {name}: {name_hash:#x} != {h:#x}")
                if attr & 0x0010:  # subdir -> recurse
                    print(f"  dir {name!r} clu={fclu}")
                    parse_dir(fclu,fsize)
                else:
                    data = b''.join(img[cluaddr(c):cluaddr(c)+spc*bps] for c in range(fclu,fclu+(fsize+spc*bps-1)//(spc*bps)))
                    files.append((name, fsize, data[:fsize]))
                    print(f"  file {name!r} clu={fclu} size={fsize} checksum_ok")
                j += 1+nsec; continue
            j += 1

    parse_dir(root_clu)
    if 'bmp_clu' not in meta: raise SystemExit("no bitmap entry")
    if 'up_clu' not in meta: raise SystemExit("no upcase entry")
    claim(meta['bmp_clu'],meta['bmp_bytes'])
    claim(meta['up_clu'],meta['up_size'])
    bitmap=img[cluaddr(meta['bmp_clu']):cluaddr(meta['bmp_clu'])+meta['bmp_bytes']]
    if len(bitmap)!=(clu_count+7)//8: raise SystemExit("invalid bitmap length")
    for i in range(clu_count):
        if bool(bitmap[i//8]&(1<<(i%8))) != (i+2 in used):
            raise SystemExit(f"allocation bitmap mismatch at cluster {i+2}")
    utbl = img[cluaddr(meta['up_clu']):cluaddr(meta['up_clu'])+meta['up_size']]
    if chk32(utbl) != meta['up_csum']: raise SystemExit("UPCASE CHECKSUM MISMATCH")
    tbl = load_upcase(utbl)
    print(f"bitmap clu={meta['bmp_clu']} bytes={meta['bmp_bytes']}, upcase clu={meta['up_clu']} size={meta['up_size']} checksum OK")
    print(f"VALID: {len(files)} files verified")

if __name__ == '__main__':
    main(sys.argv[1])
