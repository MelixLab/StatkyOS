"""Build an offline catalog. Never run package scripts or write a user disk."""
import argparse
import hashlib
import io
import re
import subprocess
import tarfile
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
LIMIT = 512 * 1024
HELLO = "1aab5d66fba9313733ca534dc9693f262532ab696eb9d29cc70978c5e1c7078c"


def deb_binary(path, member, digest):
    if not re.fullmatch(r"usr/bin/[a-zA-Z0-9_.+-]+", member):
        raise ValueError("Expected usr/bin/NAME")
    if path.stat().st_size > 64 * 1024 * 1024:
        raise ValueError("Debian package exceeds 64 MiB")
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != digest.lower():
        raise ValueError("Package SHA256 mismatch")
    return extract_binary(data, member)


def extract_binary(data, member):
    src = io.BytesIO(data)
    if src.read(8) != b"!<arch>\n":
        raise ValueError("Not a Debian archive")
    while header := src.read(60):
        size = int(header[48:58])
        if len(header) != 60 or size < 0 or size > len(data) - src.tell():
            raise ValueError("Invalid ar member")
        if header.startswith(b"data.tar."):
            with tarfile.open(fileobj=io.BytesIO(src.read(size)), mode="r|*") as tar:
                for entry in tar:
                    if entry.name.removeprefix("./") == member and entry.isfile():
                        if not 64 <= entry.size <= LIMIT:
                            raise ValueError("Executable exceeds store size limit")
                        return tar.extractfile(entry).read()
        src.seek(size + size % 2, 1)
    raise ValueError("No matching regular file in package")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--deb", nargs=4, action="append", default=[],
                        metavar=("ID", "FILE", "usr/bin/NAME", "SHA256"))
    parser.add_argument("--elf", nargs=2, action="append", default=[], metavar=("ID", "FILE"))
    args = parser.parse_args()
    glibc = BUILD / "glibc"
    if not (glibc / "hello.elf").is_file():
        glibc = Path("D:/Statky-build-archive/build-live/glibc")
    hello = (glibc / "hello.elf").read_bytes()
    if hashlib.sha256(hello).hexdigest() != HELLO:
        raise ValueError("Unexpected GNU Hello build")
    packages = {"hello": hello, "xpaint": (BUILD / "xpaint.elf").read_bytes()}

    def add(name, data):
        if not re.fullmatch("[a-z0-9_-]{1,22}", name) or name in packages:
            raise ValueError("Invalid or duplicate app ID: " + name)
        packages[name] = data

    for name, path, member, digest in args.deb:
        add(name, deb_binary(Path(path), member, digest))
    for name, path in args.elf:
        with open(path, "rb") as src:
            add(name, src.read(LIMIT + 1))
    if len(packages) > 64:
        raise ValueError("At most 64 catalog entries")
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        image = Path(tmp) / "catalog.img"
        files = []
        for name, data in packages.items():
            if not (64 <= len(data) <= LIMIT and data[:6] == b"\x7fELF\x02\x01"
                    and data[16:18] in (b"\x02\0", b"\x03\0") and data[18:20] == b">\0"):
                raise ValueError("Expected x86-64 Linux ELF up to 512 KiB: " + name)
            elf = Path(tmp) / (name + ".elf")
            elf.write_bytes(data)
            files.append(f"{elf}=/Catalog/{elf.name}")
        files.append(f"{glibc / 'hello-copyright'}=/Notices/hello.txt")
        mib = 4 + sum(map(len, packages.values())) // 1048576
        subprocess.run(["node", "tools/mkfs.js", str(image), str(mib), "--mbr=2048", *files],
                       cwd=ROOT, check=True)
        image.replace(BUILD / "StoreSource.img")


if __name__ == "__main__":
    main()
