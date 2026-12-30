"""Normalize AppStream and desktop-entry metadata for the Statky UI."""
import configparser
import json
import urllib.request
import urllib.parse
import io
import os
from pathlib import Path
import re
import struct
import tarfile
import threading
import time

FORMAT = struct.Struct("<64s128s24s2048sI4s")
CACHE = Path(__file__).resolve().parents[1] / "build" / "store-art-v1"


def pixels(png):
    # The only format accepted from archives is a bounded raster PNG.
    if not png or len(png)>2**20 or not png.startswith(b"\x89PNG\r\n\x1a\n"):
        return b""
    try:
        from PIL import Image
        with Image.open(io.BytesIO(png), formats=["PNG"]) as im:
            if max(im.size)>1024:
                return b""
            im=im.convert("RGBA")
            im.thumbnail((32,32),Image.Resampling.LANCZOS)
            tile=Image.new("RGBA",(32,32))
            tile.paste(im,((32-im.width)//2,(32-im.height)//2))
            return b"".join(struct.pack("<H", (a>>4)<<12|(r>>4)<<8|(g>>4)<<4|(b>>4))
                            for r,g,b,a in getattr(tile,"get_flattened_data",tile.getdata)())
    except Exception:  # A malformed or unsupported image must not abort installation.
        return b""


def record(name="", summary="", version="", png=None, fallback=b""):
    def text(value,limit):
        clean=" ".join(str(value or "").split())
        return clean.encode("utf8")[:limit-1].decode("utf8","ignore").encode("utf8")
    raw=pixels(png)
    if not raw and not name and not summary and not (fallback and version):
        return fallback
    prev=FORMAT.unpack(fallback) if fallback else (b"",b"",b"",b"",0,b"")
    return FORMAT.pack(text(name,64) or prev[0],text(summary,128) or prev[1],
                       text(version,24) or prev[2],raw or prev[3],int(bool(raw or prev[4])),b"ART1")


def from_package(name, files, version="", fallback=b""):
    desktop=[]
    pngs=[]
    for path,data in files:
        if path.startswith("usr/share/applications/") and path.endswith(".desktop") and len(data)<65536:
            parser=configparser.ConfigParser(interpolation=None,strict=False)
            try:
                parser.read_string(data.decode("utf8","replace"))
                item=parser["Desktop Entry"]
                if item.get("Type")=="Application" and item.get("Hidden")!="true":
                    score=(name==Path(path).stem)*4+(name in item.get("Exec",""))*2+(item.get("NoDisplay")!="true")
                    desktop.append((score,dict(item)))
            except (KeyError,configparser.Error):
                continue
        if path.endswith(".png") and len(data)<=1048576:
            pngs.append((path,data))
    item=max(desktop,key=lambda row:row[0])[1] if desktop else {}
    icon=item.get("icon",name).lstrip("/")
    candidates=[]
    for path,data in pngs:
        if path!=icon and (Path(path).stem!=icon.removesuffix(".png") or not path.startswith(("usr/share/icons/","usr/share/pixmaps/"))):
            continue
        score=100 if path==icon else 90 if "/64x64/" in path else 80 if "/48x48/" in path else 60 if "/32x32/" in path else 0
        candidates.append((score,data))
    def localized(k):
        return item.get(k+"[zh_cn]") or item.get(k+"[zh]") or item.get(k,"")
    return record(localized("name"),localized("comment"),version,
                  max(candidates,key=lambda p:p[0])[1] if candidates else None,fallback)


def appstream(document,archive):
    import yaml
    icons={}
    with tarfile.open(fileobj=io.BytesIO(archive),mode="r|gz") as stream:
        for f in stream:
            if f.isfile() and f.size<=1048576 and f.name.endswith(".png"):
                icons[Path(f.name).name]=stream.extractfile(f).read()
    def localized(value):
        if isinstance(value,dict):
            return value.get("zh_CN") or value.get("zh") or value.get("C","")
        return value or ""
    for block in document.split(b"\n---\n"):
        if b"\nPackage: " not in block or len(block)>2**20:
            continue
        try:
            meta=yaml.load(block,Loader=getattr(yaml,"CSafeLoader",yaml.SafeLoader))
            if not isinstance(meta,dict) or meta.get("Type") not in ("desktop-application","desktop"):
                continue
            name=meta.get("Package")
            if not isinstance(name,str) or not re.fullmatch(r"[a-z0-9][a-z0-9+.-]{0,95}",name):
                continue
            cached=(meta.get("Icon") or {}).get("cached",[])
            if not isinstance(cached,list):
                cached=[cached]
            png=None
            for obj in cached:
                key=obj.get("name") if isinstance(obj,dict) else obj
                if key and Path(key).name in icons:
                    png=icons[Path(key).name]
                    if isinstance(obj,dict) and obj.get("width")==64:
                        break
            yield name,record(localized(meta.get("Name")),localized(meta.get("Summary")),png=png)
        except (yaml.YAMLError,TypeError,AttributeError,ValueError):
            continue


# Vendor package IDs are distinct from the upstream desktop application IDs.
VENDORS={"linuxqq":"com.qq.QQ","wechat":"com.tencent.WeChat",
         "vscode":"com.visualstudio.code","google-chrome":"com.google.Chrome"}


def vendor_record(appid):
    opener=urllib.request.build_opener(NoRedirect)
    def read(url):
        parsed=urllib.parse.urlsplit(url)
        if parsed.scheme!="https" or parsed.netloc not in ("flathub.org","dl.flathub.org"):
            raise ValueError("Unexpected icon origin")
        with opener.open(url,timeout=10) as response:
            data=response.read(1048577)
            if len(data)>1048576:
                raise ValueError("Oversized metadata")
            return data
    info=json.loads(read("https://flathub.org/api/v2/appstream/"+appid))
    if info.get("id")!=appid:
        raise ValueError("Application ID mismatch")
    return record(info.get("name"),info.get("summary"),png=read(info["icon"]))


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self,*args):
        return None


class Registry:
    def __init__(self,loader=None):
        self.loader=loader
        self.values={}
        self.pending=set()
        self.checked={}
        self.started=False
        self.done=loader is None

    def load(self):
        try:
            CACHE.mkdir(exist_ok=True)
            cache=CACHE/"appstream.dat"
            if cache.exists():
                self.values.update(self.unpack(cache.read_bytes()))
                if time.time()-cache.stat().st_mtime<7*86400:
                    return
            docs,icons=self.loader()
            current={}
            for name,data in appstream(docs,icons):
                if data and (name not in current or data[-8]):
                    current[name]=data
                    self.values.setdefault(name,data)
            if current:
                temp=cache.with_suffix(f".{os.getpid()}.tmp")
                temp.write_bytes(b"".join(struct.pack("<96s",k.encode())+v for k,v in current.items()))
                temp.replace(cache)
                self.values.update(current)
        except Exception as exc:
            print("Store metadata unavailable:",exc,flush=True)
        finally:
            self.done=True

    @staticmethod
    def unpack(data):
        stride=96+FORMAT.size
        for pos in range(0,len(data)-stride+1,stride):
            value=data[pos+96:pos+stride]
            if value[-4:]==b"ART1":
                yield data[pos:pos+96].split(b"\0")[0].decode("ascii","ignore"),value

    def vendor(self,name):
        try:
            CACHE.mkdir(exist_ok=True)
            path=CACHE/(VENDORS[name]+".dat")
            if path.exists():
                data=path.read_bytes()
                if len(data)==FORMAT.size and data.endswith(b"ART1"):
                    self.values.setdefault(name,data)
                    if time.time()-path.stat().st_mtime<7*86400:
                        return
            data=vendor_record(VENDORS[name])
            if data and data[-8]:
                self.values[name]=data
                path.write_bytes(data)
        except Exception as exc:
            print("Store icon unavailable:",name,exc,flush=True)
        finally:
            self.checked[name]=time.time()
            self.pending.discard(name)

    def lookup(self,name):
        if self.loader and name in VENDORS:
            if name not in self.pending and time.time()-self.checked.get(name,0)>600:
                self.pending.add(name)
                threading.Thread(target=self.vendor,args=(name,),daemon=True).start()
            value=self.values.get(name,b"")
            return (0 if value else 8 if name in self.pending else 9),value
        if not self.started and self.loader:
            self.started=True
            threading.Thread(target=self.load,daemon=True).start()
        value=self.values.get(name,b"")
        return (0 if value else 9 if self.done else 8),value
