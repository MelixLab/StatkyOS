"""Build a local Chrome test runtime from verified Debian amd64 packages."""
import argparse
import hashlib
import json
import mmap
import os
import re
import struct
import tarfile
import urllib.request
from pathlib import Path

root = Path(__file__).resolve().parents[1]
manifest = json.loads((root / "tools/debian-libs.json").read_text())
build = root / "build"
out = build / "chrome-libs"
parser = argparse.ArgumentParser()
parser.add_argument("directory", nargs="?", type=Path, default=Path.home() / "Downloads")
parser.add_argument("--download", action="store_true", help="Fetch missing packages from Debian")
args = parser.parse_args()


def dynamic(data):
    """Read DT_SONAME and DT_NEEDED without executing the binary."""
    if data[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<H", data, 18)[0] != 62:
        raise ValueError("Expected Linux x86-64 ELF")
    phoff, = struct.unpack_from("<Q", data, 32)
    stride, count = struct.unpack_from("<HH", data, 54)
    loads, tags = [], []
    for i in range(count):
        kind, _, offset, va, _, size = struct.unpack_from("<IIQQQQ", data, phoff + i * stride)
        if kind == 1:
            loads.append((va, va + size, offset))
        if kind == 2:
            for pos in range(offset, offset + size, 16):
                tag, value = struct.unpack_from("<QQ", data, pos)
                if tag == 0:
                    break
                tags.append((tag, value))
    address = dict(tags)[5]
    base = next(off + address - va for va, end, off in loads if va <= address < end)
    def name(index):
        start = base + index
        end = data.find(b"\0", start)
        if end < 0:
            raise ValueError("Unterminated dynamic name")
        result = data[start:end].decode("ascii")
        if not re.fullmatch(r"[\w+.-]+\.so(?:\.[\w.-]+)?", result):
            raise ValueError(result)
        return result
    return next((name(v) for k, v in tags if k == 14), None), [name(v) for k, v in tags if k == 1]


def members(path, digest):
    local = args.directory / Path(path).name
    if not re.fullmatch(r"pool/main/[a-z0-9+./~-]+/[A-Za-z0-9+._~-]+_amd64.deb", path) or ".." in path:
        raise ValueError(path)
    if args.download and not local.exists():
        with urllib.request.urlopen("https://deb.debian.org/debian/" + path, timeout=60) as r:
            blob = r.read()
        if hashlib.sha256(blob).hexdigest() != digest:
            raise ValueError(path)
        local.write_bytes(blob)
    with local.open("rb") as f:
        if hashlib.file_digest(f, "sha256").hexdigest() != digest:
            raise ValueError("SHA256 mismatch: " + str(local))
        f.seek(8)
        while header := f.read(60):
            length = int(header[48:58])
            if header.startswith(b"data.tar."):
                with tarfile.open(fileobj=f, mode="r|*") as tar:
                    for m in tar:
                        path = m.name.removeprefix("./")
                        if m.isfile() and (path.endswith("/copyright") or
                                re.match(r"^(usr/)?lib/x86_64-linux-gnu/[^/]+\.so", path)):
                            yield path, tar.extractfile(m).read()
                return
            f.seek(length + length % 2, 1)
    raise ValueError(local)


libs, notices = {}, {}
for package, desc in manifest.items():
    for path, data in members(*desc):
        if path.endswith("/copyright"):
            notices.setdefault(package, []).append(data)
        elif data.startswith(b"\x7fELF"):
            soname, deps = dynamic(data)
            if soname:
                libs[soname] = (data, deps, package)

archive = Path("D:/Statky-build-archive")
default = archive if (archive / "chrome").is_file() else build / "ChromeStable"
chrome_dir = Path(os.environ.get("STATKY_CHROME_DIR") or default)
with (chrome_dir / "chrome").open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as chrome:
    _, queue = dynamic(chrome)
# Chrome loads these X11 libraries with dlopen(), so they are not in DT_NEEDED.
queue.extend(["libX11-xcb.so.1", "libXcursor.so.1"])
provided = {p.name for p in (build / "glibc").glob("*.so.*")}
selected, missing = {}, set()
for name in queue:
    if name in selected or name in provided:
        continue
    if name not in libs:
        missing.add(name)
        continue
    data, deps, package = libs[name]
    selected[name] = (data, package)
    queue.extend(deps)
if missing:
    raise SystemExit("Missing shared libraries: " + ", ".join(sorted(missing)))
out.mkdir(exist_ok=True)
for name, (data, _) in selected.items():
    (out / name).write_bytes(data)
with (out / "notices.txt").open("wb") as f:
    for pkg in sorted({pkg for _, pkg in selected.values()}):
        source = "gcc-12-base" if pkg == "libgcc-s1" else pkg
        f.write(("\n\n" + pkg + "\n").encode())
        for text in notices[source]:
            f.write(text)
(out / "libraries.txt").write_text("\n".join(sorted(selected)) + "\n", encoding="ascii")
print(len(selected), "extra shared libraries;", sum(len(d) for d, _ in selected.values()), "bytes")
