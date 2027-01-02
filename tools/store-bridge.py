"""Debian Bookworm main -> Statky Store. Fixed HTTPS origin, no package scripts."""
import hashlib
import urllib.parse
import io
import lzma
import re
import runpy
import socket
import struct
import subprocess
import sys
import tarfile
import threading
import urllib.request
import zlib
from pathlib import Path

source = runpy.run_path(str(Path(__file__).with_name("store-source.py")))
art = runpy.run_path(str(Path(__file__).with_name("store_art.py")))
deps = runpy.run_path(str(Path(__file__).with_name("store_deps.py")))
OFFICIAL_BASE = "https://deb.debian.org/debian/"
MIRRORS = [
    ("清华 TUNA", "https://mirrors.tuna.tsinghua.edu.cn/debian/"),
    ("中科大 USTC", "https://mirrors.ustc.edu.cn/debian/"),
    ("阿里云", "https://mirrors.aliyun.com/debian/"),
    ("Debian 官方", OFFICIAL_BASE),
]
import os
_override = os.environ.get("STATKY_DEBIAN_MIRROR", "").strip()
if _override:
    if not _override.startswith("https://"):
        raise SystemExit("STATKY_DEBIAN_MIRROR must be an https:// mirror base URL")
    if not _override.endswith("/"):
        _override += "/"
    MIRRORS.insert(0, ("自定义镜像", _override))
BASE = OFFICIAL_BASE
_active_mirror = None
_mirror_lock = threading.Lock()
DIST = "dists/bookworm/"
INDEX = "main/binary-amd64/Packages.xz"
FEATURED = ["hello", "tree", "bc", "ed", "jq", "figlet", "units", "file", "nano", "less"]
MAX = 128 * 1024 * 1024
STREAM = 0x100
STREAM_MIN = 1 << 20


class IntegrityError(Exception):
    pass


def _opener(base):
    class MirrorRedirect(urllib.request.HTTPRedirectHandler):
        def redirect_request(self, req, fp, code, msg, headers, newurl):
            if not newurl.startswith(base):
                raise IntegrityError("Unexpected mirror redirect")
            return super().redirect_request(req, fp, code, msg, headers, newurl)
    return urllib.request.build_opener(MirrorRedirect)


def _mirror_open(base, path, timeout=25):
    return _opener(base).open(base + path, timeout=timeout)


def _select_mirror():
    global _active_mirror, BASE
    if _active_mirror is not None:
        return _active_mirror
    with _mirror_lock:
        if _active_mirror is not None:
            return _active_mirror
        last = None
        for name, base in MIRRORS:
            try:
                with _mirror_open(base, DIST + "InRelease", 6) as response:
                    head = response.read(4096)
                if b"Origin" not in head and b"Suite" not in head:
                    raise IntegrityError("Not a Debian mirror")
                _active_mirror = (name, base)
                BASE = base
                print(f"Store mirror: {name} ({base})", file=sys.stderr)
                return _active_mirror
            except Exception as error:
                last = error
                print(f"Store mirror unavailable: {name}: {error}", file=sys.stderr)
        raise OSError(f"No Debian mirror reachable: {last}")


def _mirror_order():
    current = _select_mirror()
    return [current] + [item for item in MIRRORS if item != current]


def fetch(path, limit):
    last = None
    for _name, base in _mirror_order():
        try:
            with _mirror_open(base, path, 45) as response:
                body = response.read(limit + 1)
            if len(body) > limit:
                raise IntegrityError("Response exceeds size limit")
            return body
        except IntegrityError:
            raise
        except OSError as error:
            last = error
            print(f"Store mirror fetch failed ({base}): {error}", file=sys.stderr)
    raise last or OSError("No Debian mirror reachable")


def _open_debian(path, expected_size=None):
    last = None
    for name, base in _mirror_order():
        try:
            response = _mirror_open(base, path, 45)
            length = int(response.headers.get("Content-Length", 0) or 0)
            if expected_size is not None and length and length != expected_size:
                response.close()
                raise IntegrityError(f"Size mismatch from {name}")
            return response
        except OSError as error:
            last = error
            print(f"Store mirror open failed ({base}): {error}", file=sys.stderr)
    raise last or OSError("No Debian mirror reachable")


def checked(get, path, size, sha):
    data = get(path, size)
    if len(data) != size or hashlib.sha256(data).hexdigest() != sha:
        raise IntegrityError(path)
    return data


def catalog(get):
    release = get(DIST + "InRelease", 1048576).decode()
    row = re.search(r"^ *([a-f0-9]{64}) +(\d+) +" + re.escape(INDEX) + "$", release, re.M)
    if not row or int(row[2]) > 24000000:
        raise IntegrityError("Missing Packages SHA256")
    body = checked(get, DIST + INDEX, int(row[2]), row[1])
    entries = {}
    fields = {}
    with lzma.open(io.BytesIO(body), "rt", encoding="utf8", errors="replace") as stream:
        for line in stream:
            if line != "\n":
                key, _, value = line.partition(": ")
                if key in ("Package", "Architecture", "Version", "Description", "Filename", "SHA256", "Size", "Section", "Depends", "Pre-Depends"):
                    fields[key] = value.strip()
                continue
            f, fields = fields, {}
            name = f.get("Package", "")
            if (f.get("Architecture") == "amd64" and re.fullmatch("[a-z0-9][a-z0-9+.-]{0,95}", name)
                    and re.fullmatch(r"pool/main/[a-z0-9+./_~-]+\.deb", f["Filename"])
                    and ".." not in f["Filename"] and int(f["Size"]) <= MAX):
                entries[name] = f
    if not entries:
        raise IntegrityError("Empty index")
    return entries


def search(entries, query):
    if query:
        names = [k for k in entries if len(k)<=22 and "." not in k and
                 entries[k].get("Section") not in ("libs","libdevel","debug","kernel") and
                 (query in k or query in entries[k]["Description"].lower())]
        names.sort(key=lambda k: (k != query, not k.startswith(query), query not in k, len(k), k))
    else:
        names = [k for k in FEATURED if k in entries]
    def field(s, limit):
        return s.encode("ascii", "replace")[:limit]
    qq = struct.pack("<24s24s48s", b"linuxqq", b"Tencent", b"Linux QQ") if query in ("qq","linuxqq","tencent","qqnt") else b""
    return qq + b"".join(struct.pack("<24s24s48s", k.encode(), field(entries[k]["Version"], 14),
                                field(entries[k]["Description"], 36)) for k in names[:39 if qq else 40])


def package(get, entry):
    return checked(get, entry["Filename"], int(entry["Size"]), entry["SHA256"])


def members(blob, metadata=False):
    # Guest-supplied archives are untrusted. Bound decompression and scan only
    # plain tar records in memory. No filesystem extraction, links or scripts.
    if blob[:8] != b"!<arch>\n":
        raise ValueError("Invalid package")
    limit = 32 * 1024 * 1024
    pos = 8
    while pos + 60 <= len(blob):
        head = blob[pos:pos+60]
        length = int(head[48:58])
        pos += 60
        if length < 0 or pos + length > len(blob) or head[58:] != b"\x60\n":
            raise ValueError("Invalid ar header")
        part = blob[pos:pos+length]
        pos += length + length % 2
        kind = head[:16].rstrip(b" /")
        if not kind.startswith(b"data.tar"):
            continue
        if kind == b"data.tar.xz":
            decoder = lzma.LZMADecompressor(memlimit=67108864)
            tar = decoder.decompress(part, limit+1)
        elif kind == b"data.tar.gz":
            decoder = zlib.decompressobj(31)
            tar = decoder.decompress(part, limit+1)
        else:
            raise ValueError("Requires xz or gzip")
        if not decoder.eof or len(tar)>limit:
            raise ValueError("Archive too large or incomplete")
        offset = 0
        while offset+512 <= len(tar):
            h = tar[offset:offset+512]
            if not h[0]:
                break
            if sum(h[:148])+256+sum(h[156:]) != int(h[148:156].strip(b"\0 "), 8):
                raise ValueError("Bad tar checksum")
            size = int(h[124:136].strip(b"\0 "), 8)
            offset += 512
            if size<0 or offset+size>len(tar):
                raise ValueError("Invalid tar size")
            path=h[:100].split(b"\0")[0].removeprefix(b"./")
            if h[156] in (0,48) and ((metadata and path.endswith((b".desktop",b".png")) and size<=1048576)
                     or (not metadata and size>=64 and tar[offset:offset+4]==b"\x7fELF")):
                yield path.decode("ascii","replace"),tar[offset:offset+size]
            offset += (size+511)//512*512
        return
    raise ValueError("Missing data archive")


def local_program(blob,name):
    return deps["programs"](members(blob),name)


DIRECT = {
    "wechat": ("https://dldir1v6.qq.com/weixin/Universal/Linux/WeChatLinux_x86_64.deb",
               {"dldir1v6.qq.com","dldir1.qq.com"}),
    "google-chrome": ("https://dl.google.com/linux/direct/google-chrome-stable_current_amd64.deb",
                      {"dl.google.com"}),
    "vscode": ("https://update.code.visualstudio.com/latest/linux-deb-x64/stable",
               {"update.code.visualstudio.com","vscode.download.prss.microsoft.com",
                "vscode.download.microsoft.com","az764295.vo.msecnd.net"}),
}


def _vendor_opener(hosts):
    class VendorRedirect(urllib.request.HTTPRedirectHandler):
        def redirect_request(self, req, fp, code, msg, headers, newurl):
            parsed = urllib.parse.urlsplit(newurl)
            if parsed.scheme != "https" or parsed.hostname not in hosts or parsed.port not in (None, 443):
                raise IntegrityError("Unapproved download redirect")
            return super().redirect_request(req, fp, code, msg, headers, newurl)
    return urllib.request.build_opener(VendorRedirect)


def _open_vendor(name, timeout=45):
    url, hosts = DIRECT[name]
    return _vendor_opener(hosts).open(url, timeout=timeout)


def vendor_package(name, limit):
    with _open_vendor(name) as response:
        if int(response.headers.get("Content-Length", 0)) > limit:
            raise OverflowError
        body = response.read(limit + 1)
    if len(body) > limit:
        raise OverflowError
    if not body.startswith(b"!<arch>\n"):
        raise IntegrityError("Not a Debian archive")
    return body


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        raise IntegrityError("Unexpected QQ redirect")


def _qq_link():
    # Read only Tencent's own published HTTPS links. Never execute JS.
    def read(url, limit):
        parsed = urllib.parse.urlsplit(url)
        host = parsed.hostname or ""
        if parsed.scheme != "https" or not (host == "cdn-go.cn" or host.endswith((".qq.com", ".gtimg.com", ".gtimg.cn", ".cdn-go.cn"))):
            raise IntegrityError("Unexpected QQ origin")
        with urllib.request.build_opener(_NoRedirect).open(url, timeout=45) as response:
            if int(response.headers.get("Content-Length", 0)) > limit:
                raise OverflowError
            data = response.read(limit + 1)
        if len(data) > limit:
            raise OverflowError
        return data
    site = "https://im.qq.com/linuxqq/index.shtml"
    page = read(site, 1 << 20).decode("utf8", "replace")
    # Current page loads download URLs from a seajs config module; older pages
    # embedded a versioned linuxQQDownload.js script.
    config = "https://cdn-go.cn/qq-web/im.qq.com_new/latest/rainbow/linuxConfig.js"
    try:
        cfg = read(config, 1 << 20).decode("utf8", "replace")
        x64 = re.search(r'"x64DownloadUrl"\s*:\s*\{(.*?)\}', cfg, re.S)
        if x64:
            deb = re.search(r'"deb"\s*:\s*"(https://[^"]+\.deb)"', x64.group(1))
            if deb:
                return deb.group(1)
    except (OSError, IntegrityError):
        pass
    script = re.search(r"""["']([^"']*linuxQQDownload\.js[^"']*)["']""", page)
    if script:
        page += "\n" + read(urllib.parse.urljoin(site, script[1]), 2 << 20).decode("utf8", "replace")
    link = re.search(r"""https://[\w.-]+/(?:[\w.+/-]+/)?[\w.+-]*amd64\.deb""", page.replace("\\/", "/"))
    if not link:
        raise OSError("QQ download link unavailable")
    return link[0]


def _open_qq(timeout=45):
    link = _qq_link()
    parsed = urllib.parse.urlsplit(link)
    if parsed.scheme != "https" or not (parsed.hostname or "").endswith((".qq.com", ".gtimg.com", ".gtimg.cn")):
        raise IntegrityError("Unexpected QQ origin")
    request = urllib.request.Request(link, headers={
        "User-Agent": "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Statky/1.0",
        "Referer": "https://im.qq.com/linuxqq/index.shtml",
    })
    return urllib.request.build_opener(_NoRedirect).open(request, timeout=timeout)


def qq_package(capacity=512 << 20):
    with _open_qq() as response:
        if int(response.headers.get("Content-Length", 0)) > capacity:
            raise OverflowError
        body = response.read(capacity + 1)
    if len(body) > capacity:
        raise OverflowError
    if not body.startswith(b"!<arch>\n"):
        raise IntegrityError("Invalid QQ package")
    return body


def stream_reply(conn, ident, response, total, expected_sha=None):
    """Stream a large .deb with a real Content-Length so the guest can show
    bytes / percent / live transfer speed. CRC is sent as a 4-byte trailer;
    on any truncation, timeout or checksum mismatch the trailer is corrupted
    so the guest deletes the staged file."""
    conn.sendall(struct.pack("<IIII", ident, total, 0, STREAM))
    crc = 0
    digest = hashlib.sha256()
    sent = 0
    ok = True
    try:
        while sent < total:
            try:
                chunk = response.read(min(65536, total - sent))
            except Exception as error:
                print("Store stream read:", error, file=sys.stderr)
                chunk = b""
            if not chunk:
                ok = False
                pad = total - sent
                while pad > 0:
                    piece = b"\0" * min(65536, pad)
                    conn.sendall(piece)
                    crc = zlib.crc32(piece, crc)
                    digest.update(piece)
                    sent += len(piece)
                    pad -= len(piece)
                break
            if len(chunk) > total - sent:
                chunk = chunk[:total - sent]
            conn.sendall(chunk)
            crc = zlib.crc32(chunk, crc)
            digest.update(chunk)
            sent += len(chunk)
        if ok:
            try:
                extra = response.read(1)
            except Exception:
                extra = b""
                ok = False
            if extra:
                ok = False
        if expected_sha and digest.hexdigest() != expected_sha:
            print("Store stream SHA256 mismatch", file=sys.stderr)
            ok = False
        conn.sendall(struct.pack("<I", crc if ok else (crc ^ 1)))
    finally:
        response.close()


def download(get, entry):
    if int(entry["Size"]) > 8388608 or not re.fullmatch("[a-z0-9-]+", entry["Package"]):
        raise ValueError("Download the full .deb instead")
    data = package(get, entry)
    body = source["extract_binary"](data, "usr/bin/" + entry["Package"])
    if body[:6] != b"\x7fELF\2\1" or body[18:20] != b">\0":
        raise ValueError("Not an amd64 executable")
    return body


def load_art():
    import gzip
    release=fetch(DIST+"InRelease",1048576).decode()
    def asset(paths):
        for filename in paths:
            path="main/dep11/"+filename
            row=re.search(r"^ *([a-f0-9]{64}) +(\d+) +"+re.escape(path)+"$",release,re.M)
            if row and int(row[2])<=32000000:
                raw=checked(fetch,DIST+path,int(row[2]),row[1])
                if path.endswith(".xz"):
                    return lzma.decompress(raw)
                if path.endswith(".yml.gz"):
                    return gzip.decompress(raw)
                return raw
        raise IntegrityError("Missing AppStream index")
    return asset(["Components-amd64.yml.xz","Components-amd64.yml.gz"]),asset(["icons-64x64.tar.gz"])


def serve(conn, get=fetch):
    entries = None
    registry=art["Registry"](load_art if get is fetch else None)
    def metadata(blob,name,cached=b""):
        fallback=cached or registry.values.get(name,b"")
        try:
            version=(entries or {}).get(name,{}).get("Version","")
            result=art["from_package"](name,members(blob,True),version,fallback)
            if result and not cached:
                registry.values[name]=result
            return result
        except (ValueError,lzma.LZMAError,zlib.error,EOFError):
            return fallback
    def repository():
        nonlocal entries
        if entries is None:
            entries=catalog(get)
        return entries
    def install(blob,name,cached=b""):
        return deps["bundle"](blob,name,members,repository,lambda entry:package(get,entry))+metadata(blob,name,cached)
    with conn.makefile("rb") as stream:
        while line := stream.readline(65):
            match = re.fullmatch(rb"([MSGDIA])([0-9a-f]{8})([a-z0-9+.-]{0,22})(?:@([0-9a-f]{8}))?\n", line)
            if not match:
                continue
            op, ident, term, free = match.groups()
            capacity=min(512<<20,max(0,int(free,16)-4)*1024) if free else 512<<20
            query = term.decode()
            status, data = 0, b""
            try:
                if op==b"M":
                    status,data=registry.lookup(query)
                    if data and entries and query in entries:
                        data=art["record"](version=entries[query]["Version"],fallback=data)
                elif op in (b"I",b"A"):
                    length, = struct.unpack("<I", stream.read(4))
                    if length > 8388608:
                        return
                    cached=b""
                    if op==b"A":
                        cached=stream.read(art["FORMAT"].size)
                        if len(cached)!=art["FORMAT"].size or not cached.endswith(b"ART1"):
                            return
                    blob = stream.read(length)
                    if len(blob)!=length:
                        return
                    data = install(blob, query,cached)
                elif op==b"S" and query in ("qq","linuxqq","tencent","qqnt"):
                    data=search({},query)
                elif op==b"D" and (query=="linuxqq" or query in DIRECT):
                    response=_open_qq() if query=="linuxqq" else _open_vendor(query)
                    total=int(response.headers.get("Content-Length",0) or 0)
                    if total>capacity:
                        response.close()
                        raise OverflowError
                    if total>0:
                        stream_reply(conn,ident,response,total)
                        continue
                    try:
                        body=response.read(capacity+1)
                    finally:
                        response.close()
                    if len(body)>capacity:
                        raise OverflowError
                    if not body.startswith(b"!<arch>\n"):
                        raise IntegrityError("Not a Debian archive")
                    data=body
                elif op==b"S":
                    data=search(repository(),query)
                elif op==b"D":
                    entry=repository()[query]
                    size=int(entry["Size"])
                    if size>capacity:
                        raise OverflowError
                    if size>=STREAM_MIN and get is fetch:
                        response=_open_debian(entry["Filename"],size)
                        stream_reply(conn,ident,response,size,entry["SHA256"])
                        continue
                    blob=package(get,entry)
                    data=blob
                else:
                    entry=repository()[query]
                    blob=package(get,entry)
                    data=install(blob,query)
                if op==b"D" and len(data)<=capacity:
                    info=metadata(data,query)
                    if info:
                        status=10
                        data=info+data
                if op not in (b"M",b"S") and status!=10 and len(data)>capacity:
                    data=b""
                    raise OverflowError
            except KeyError:
                status=6
            except deps["Missing"] as error:
                status,data=5,str(error).encode("ascii")[:63]
            except OverflowError:
                status=4
            except (IntegrityError, lzma.LZMAError) as error:
                status = 3
                print("Repository integrity:", error, file=sys.stderr)
            except (ValueError, tarfile.TarError, EOFError, zlib.error, struct.error) as error:
                text=str(error)
                desktop = query in DIRECT or query=="linuxqq" or "Archive too large" in text or "No unambiguous main" in text
                status = 9 if desktop else 2
                print("Unsupported package:", error, file=sys.stderr)
            except OSError as error:
                status = 7 if query in DIRECT or query=="linuxqq" else 1
                print("Store network:", error, file=sys.stderr)
            conn.sendall(struct.pack("<IIII", int(ident, 16), len(data), zlib.crc32(data), status) + data)


def start(args, get=fetch):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(30)
        port = listener.getsockname()[1]
        child = None
        if args:
            child = subprocess.Popen([*args, "-serial", f"tcp:127.0.0.1:{port}"])
        else:
            print(port, flush=True)
        try:
            conn, _ = listener.accept()
            listener.close()
            with conn:
                serve(conn, get)
        except ConnectionError:
            pass
        except TimeoutError:
            if child and child.poll() is None:
                child.terminate()
            raise
        if child:
            return child.wait()


if __name__ == "__main__":
    if sys.argv[1:] == ["--serve"]:
        start([])
    elif sys.argv[1:] == ["--check"]:
        try:
            print("GNU Hello ELF bytes:", len(download(fetch, catalog(fetch)["hello"])))
        except (OSError, IntegrityError) as error:
            sys.exit(f"Debian repository check failed: {error}")
    elif sys.argv[1:2] == ["--run"] and len(sys.argv) > 2:
        sys.exit(start(sys.argv[2:]))
    else:
        sys.exit("Use --check or --run QEMU [options]")
