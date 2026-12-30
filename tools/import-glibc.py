"""Extract pinned Debian amd64 binaries for the optional local runtime test."""
from hashlib import sha256
from pathlib import Path
import sys
import tarfile

src = Path(sys.argv[1]) if len(sys.argv) > 1 else Path.home() / "Downloads"
out = Path(__file__).resolve().parents[1] / "build" / "glibc"
out.mkdir(parents=True, exist_ok=True)


def unpack(package, digest, wanted):
    with (src / package).open("rb") as f:
        if sha256(f.read()).hexdigest() != digest:
            raise ValueError("Unexpected SHA256: " + package)
        f.seek(8)
        while header := f.read(60):
            length = int(header[48:58])
            if header.startswith(b"data.tar."):
                with tarfile.open(fileobj=f, mode="r|*") as tar:
                    for item in tar:
                        name = item.name.removeprefix("./")
                        if item.isfile() and name in wanted:
                            dest = out / wanted.pop(name)
                            dest.write_bytes(tar.extractfile(item).read())
                            print(dest.name, item.size)
                break
            f.seek(length + length % 2, 1)
    if wanted:
        raise ValueError(wanted)


prefix = "lib/x86_64-linux-gnu/"
libs = ["ld-linux-x86-64.so.2", "libc.so.6", "libpthread.so.0", "libdl.so.2",
        "libm.so.6", "librt.so.1", "libresolv.so.2"]
unpack("libc6_2.36-9+deb12u15_amd64.deb",
       "292f3899f35d62b04d97a519d099ed474bcf8208b4c2a367a80ed577810c2064",
       {**{prefix + name: name for name in libs},
        "usr/share/doc/libc6/copyright": "libc6-copyright"})
unpack("hello_2.10-3_amd64.deb",
       "2e6e2f1a0007dc43bc91c273fd36e91e40a4f1c2765a03eca68b70a42103878a",
       {"usr/bin/hello": "hello.elf", "usr/share/doc/hello/copyright": "hello-copyright"})
