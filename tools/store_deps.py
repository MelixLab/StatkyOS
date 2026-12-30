"""Resolve a Debian amd64 executable's DT_NEEDED closure without running it."""
import re
import struct

BASE_LIBS = {"ld-linux-x86-64.so.2", "libc.so.6", "libm.so.6", "libpthread.so.0",
             "libdl.so.2", "librt.so.1", "libresolv.so.2"}


class Missing(Exception):
    pass


def dynamic(data):
    if (len(data)<64 or data[:6]!=b"\x7fELF\2\1" or data[18:20]!=b">\0"
            or data[16:18] not in (b"\2\0", b"\3\0")):
        raise ValueError("Not a Linux amd64 ELF")
    off, = struct.unpack_from("<Q", data, 32)
    stride, count = struct.unpack_from("<HH", data, 54)
    if stride != 56 or count>256 or off+stride*count>len(data):
        raise ValueError("Bad program headers")
    loads, tags = [], []
    for i in range(count):
        kind, _, pos, va, _, size = struct.unpack_from("<IIQQQQ", data, off+i*stride)
        if pos+size>len(data):
            raise ValueError("Segment outside image")
        if kind==1:
            loads.append((va, va+size, pos))
        if kind==2:
            if size>65536 or size%16:
                raise ValueError("Invalid dynamic section")
            for j in range(pos,pos+size,16):
                key, value = struct.unpack_from("<QQ",data,j)
                if not key:
                    break
                tags.append((key,value))
    if not tags:
        return None, []
    strings = dict(tags).get(5,-1)
    for start,end,pos in loads:
        if start<=strings<end:
            base=pos+strings-start
            break
    else:
        raise ValueError("Missing ELF string table")
    def text(index):
        p=base+index
        end=data.find(b"\0",p,p+64)
        if end<0 or not re.fullmatch(rb"[\w+.-]+\.so(?:\.[\w.-]+)?",data[p:end]):
            raise ValueError("Invalid library name")
        return data[p:end].decode("ascii")
    return next((text(v) for k,v in tags if k==14),None),[text(v) for k,v in tags if k==1]


def dependencies(entry):
    for field in ("Pre-Depends","Depends"):
        for part in re.split(r"[,|]",entry.get(field,"")):
            m=re.match(r"\s*([a-z0-9+.-]+)",part)
            if m:
                yield m[1]


def programs(files,name):
    candidates={path:body for path,body in files if re.fullmatch(r"(usr/)?(s?bin|games)/[^/]+",path)}
    for prefix in ("usr/bin/","bin/","usr/sbin/","sbin/","usr/games/"):
        if prefix+name in candidates:
            return candidates[prefix+name]
    if len(candidates)==1:
        return next(iter(candidates.values()))
    raise ValueError("No unambiguous main executable")


def bundle(blob,name,unpack,repository,fetch):
    files=list(unpack(blob))
    exe=programs(files,name)
    pending=[(lib,name) for lib in dynamic(exe)[1]]
    available, used, scanned = {},{},set()
    budget=64<<20

    def collect(items,owner):
        nonlocal budget
        for path,body in items:
            if not re.search(r"(^|/)lib(64)?/.+\.so(\.|$)",path):
                continue
            key=dynamic(body)[0] or path.rsplit("/",1)[-1]
            if key not in available and key not in BASE_LIBS:
                budget-=len(body)
                if budget<0:
                    raise ValueError("Library budget exceeded")
                available[key]=(body,owner)

    collect(files,name)
    while pending:
        lib,owner=pending.pop()
        if lib in BASE_LIBS or lib in used:
            continue
        if lib not in available:
            entries=repository()
            stem,_,version=lib.lower().partition(".so.")
            major=version.split(".")[0]
            candidates=list(dependencies(entries.get(owner,{})))
            guesses=[stem+major,stem+"-"+major,stem,stem.replace("_","-")+major]
            guesses+= {"libz.so.1":["zlib1g"],"libgcc_s.so.1":["libgcc-s1"],
                       "libbz2.so.1.0":["libbz2-1.0"],"libssl.so.3":["libssl3"],
                       "libcrypto.so.3":["libssl3"],"libpng16.so.16":["libpng16-16"]}.get(lib,[])
            def rank(p):
                return 0 if p in guesses else 1 if p.startswith(stem) else 2
            for dep in dict.fromkeys(sorted(candidates,key=rank)+guesses):
                if dep in scanned or dep not in entries or dep=="libc6":
                    continue
                entry=entries[dep]
                if int(entry["Size"])>16777216 or len(scanned)>=96:
                    continue
                scanned.add(dep)
                collect(unpack(fetch(entry)),dep)
                if lib in available:
                    break
        if lib not in available:
            raise Missing(lib)
        body,owner=available[lib]
        used[lib]=body
        if len(used)>96:
            raise Missing(lib)
        pending.extend((child,owner) for child in dynamic(body)[1])
    if not used:
        return exe
    out=bytearray(exe)
    records=bytearray()
    for key,body in sorted(used.items()):
        records+=struct.pack("<64sII",key.encode(),len(out),len(body))
        out+=body
    out+=records+struct.pack("<4sI",b"STL1",len(used))
    return out
