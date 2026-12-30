"""Loopback test repository using the real GNU Hello ELF. No internet required."""
import hashlib
import io
import lzma
import runpy
import tarfile
from pathlib import Path

bridge = runpy.run_path(str(Path(__file__).with_name("store-bridge.py")))
sha = lambda b: hashlib.sha256(b).hexdigest()
path = Path("build/glibc/hello.elf")
if not path.exists():
    path = Path("D:/Statky-build-archive/build-live/glibc/hello.elf")
elf = path.read_bytes()
assert sha(elf) == bridge["source"]["HELLO"]
payload = io.BytesIO()
with tarfile.open(fileobj=payload, mode="w:xz") as tar:
    entry = tarfile.TarInfo("./usr/bin/hello")
    entry.size = len(elf)
    tar.addfile(entry, io.BytesIO(elf))
data = payload.getvalue()
deb = b"!<arch>\n" + b"data.tar.xz".ljust(48) + str(len(data)).encode().ljust(10) + b"\x60\n" + data
filename = "pool/main/h/hello/hello_2.10-3_amd64.deb"
index = lzma.compress(f"""Package: hello
Version: 2.10-3
Architecture: amd64
Description: GNU Hello (offline transport test)
Filename: {filename}
Size: {len(deb)}
SHA256: {sha(deb)}

""".encode())
dist, member = bridge["DIST"], bridge["INDEX"]
repo = {dist+"InRelease": f"SHA256:\n {sha(index)} {len(index)} {member}\n".encode(),
        dist+member: index, filename: deb}
get = lambda path, limit: repo[path]
entries = bridge["catalog"](get)
assert not bridge["search"](entries, "missing")
assert bridge["download"](get, entries["hello"]) == elf
try:
    bridge["download"](lambda p,n: deb[:-1]+b"!", entries["hello"])
    raise AssertionError("accepted corrupt package")
except bridge["IntegrityError"]:
    pass
def dependency_fixture():
    # Install XPaint on the base glibc-only image. Every required X11
    # library lives in a separate package, including transitives.
    libs=Path("build/chrome-libs")
    if not (libs/"libxcb.so.1").exists():
        libs=Path("D:/Statky-build-archive/build-live/chrome-libs")
    packages=[
        ("xpaint","xpaint.elf","libxcb1"),
        ("libxcb1","libxcb.so.1","libxau6, libxdmcp6"),
        ("libxau6","libXau.so.6",""),
        ("libxdmcp6","libXdmcp.so.6","libbsd0"),
        ("libbsd0","libbsd.so.0","libmd0"),
        ("libmd0","libmd.so.0","")]
    rows=lzma.decompress(index)
    for name,file,requires in packages:
        is_app=name=="xpaint"
        content=((Path("build") if is_app else libs)/file).read_bytes()
        buf=io.BytesIO()
        with tarfile.open(fileobj=buf,mode="w:xz") as archive:
            item=tarfile.TarInfo("./usr/bin/xpaint" if is_app else "./usr/lib/x86_64-linux-gnu/"+file+".1")
            item.size=len(content)
            archive.addfile(item,io.BytesIO(content))
            if is_app:
                for filename,raw in [
                    ("usr/share/applications/xpaint.desktop",b"[Desktop Entry]\nType=Application\nName=Statky XPaint\nIcon=org.statky.Paint\nExec=xpaint\n"),
                    ("usr/share/icons/hicolor/256x256/apps/org.statky.Paint.png",Path("tools/logo-256.png").read_bytes())]:
                    item=tarfile.TarInfo("./"+filename)
                    item.size=len(raw)
                    archive.addfile(item,io.BytesIO(raw))
        part=buf.getvalue()
        body=b"!<arch>\n"+b"data.tar.xz".ljust(48)+str(len(part)).encode().ljust(10)+b"\x60\n"+part
        pool="pool/main/x/"+name+".deb"
        repo[pool]=body
        rows+=(f"Package: {name}\nArchitecture: amd64\nVersion: 1.0\nDescription: X11 graphics test\n"
               f"Section: {'graphics' if is_app else 'libs'}\nDepends: {requires}\nFilename: {pool}\n"
               f"Size: {len(body)}\nSHA256: {sha(body)}\n\n").encode()
    data=lzma.compress(rows)
    repo[dist+member]=data
    repo[dist+"InRelease"]=f"SHA256:\n {sha(data)} {len(data)} {member}\n".encode()
    entries=bridge["catalog"](get)
    def resolve():
        return bridge["deps"]["bundle"](repo["pool/main/x/xpaint.deb"],"xpaint",bridge["members"],
                                       lambda:entries, lambda e:bridge["package"](get,e))
    bundle=resolve()
    assert bundle.endswith(b"STL1\x05\0\0\0")
    saved=entries.pop("libmd0")
    try:
        resolve()
        raise AssertionError("Missing transitive library went undetected")
    except bridge["deps"]["Missing"] as error:
        assert str(error)=="libmd.so.0"
    entries["libmd0"]=saved
    art=bridge["art"]
    fmt=art["FORMAT"]
    raw=repo["pool/main/x/xpaint.deb"]
    payload=art["from_package"]("xpaint",bridge["members"](raw,True),"1.0")
    assert fmt.unpack(payload)[0].rstrip(b"\0")==b"Statky XPaint"
    assert payload[-8:]==b"\x01\0\0\0ART1"
    class Download:
        def makefile(self,mode):
            return io.BytesIO(b"D00000001xpaint\nM00000002xpaint\n")
        def sendall(self,msg):
            import struct,zlib
            seq,size,crc,status=struct.unpack_from("<IIII",msg)
            assert size==len(msg)-16 and zlib.crc32(msg[16:])==crc
            assert (status,msg[16:])==((10,payload+raw) if seq==1 else (0,payload))
            self.seq=seq
    client=Download()
    bridge["serve"](client,get)
    assert client.seq==2
    return bundle


def verify_store():
    import re
    import struct
    import zlib
    header=Path("user/store_catalog.h").read_text(encoding="utf8")
    rows=re.findall(r'\{(\d),"([^"]+)".*?,([0-3])\},',header)
    assert len(rows)==len(set(r[1] for r in rows))==84
    assert all(len(k)<=22 and re.fullmatch("[a-z0-9+-]+",k) for _,k,_ in rows)
    assert set(k for _,k,mode in rows if mode=="2")==set(bridge["DIRECT"])|{"linuxqq"}
    assert all(sum(g==str(i) for g,_,_ in rows)>=6 for i in range(1,9))

    class Client:
        def __init__(self,request):
            self.request=request
        def makefile(self,mode):
            return io.BytesIO(self.request)
        def sendall(self,buf):
            serial,size,crc,self.status=struct.unpack_from("<IIII",buf)
            self.payload=buf[16:]
            assert serial==1 and size==len(self.payload) and zlib.crc32(self.payload)==crc
    for cmd,status in [(b"D00000001hello@00000002",4),(b"D00000001hello@00001000",0),
                       (b"G00000001missing",6),(b"G00000001hello@00001000",0)]:
        c=Client(cmd+b"\n")
        bridge["serve"](c,get)
        assert c.status==status
        if not status:
            assert c.payload==(deb if cmd.startswith(b"D") else elf)


if __name__ == "__main__":
    verify_store()
    assert bridge["local_program"](deb, "hello") == elf
    import sys
    if "--deps" in sys.argv:
        dependency_fixture()
    if "--art" in sys.argv:
        # A miniature DEP-11 repository. Leave the GNU Hello package untouched.
        art=bridge["art"]
        icons=io.BytesIO()
        with tarfile.open(fileobj=icons, mode="w:gz") as archive:
            raw=Path("tools/logo-256.png").read_bytes()
            item=tarfile.TarInfo("64x64/hello_test.png")
            item.size=len(raw)
            archive.addfile(item,io.BytesIO(raw))
        document=b"""File: DEP-11
---
Type: desktop-application
Package: hello
Name:
  C: GNU Hello
Icon:
  cached:
    - name: hello_test.png
      width: 64
"""
        registry=art["Registry"]()
        registry.values.update(art["appstream"](document,icons.getvalue()))
        assert registry.values["hello"][-8]
        art["Registry"]=lambda loader: registry
    def offline(path, limit):
        raise AssertionError("Offline install requested network")
    bridge["start"]([], offline if "--offline" in sys.argv else get)
