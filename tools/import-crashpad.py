"""Extract only the matching Linux crash reporter from the pinned local Chrome package."""
import hashlib
from pathlib import Path
import shutil
import sys
import tarfile

src = Path(sys.argv[1]) if len(sys.argv) > 1 else Path.home() / "Downloads/google-chrome-stable_current_amd64.deb"
out = Path(__file__).resolve().parents[1] / "build/ChromeStable/chrome_crashpad_handler"
digest = "41145cd1d7b45a1e6138cb5dd57af3ceadd500693c011638c9befc8be8cede84"
with src.open("rb") as f:
    sha = hashlib.sha256()
    for chunk in iter(lambda: f.read(1048576), b""):
        sha.update(chunk)
    if sha.hexdigest() != digest:
        raise SystemExit("Unexpected Chrome stable package digest")
    f.seek(8)
    while header := f.read(60):
        size = int(header[48:58])
        if header.startswith(b"data.tar."):
            with tarfile.open(fileobj=f, mode="r|*") as tar:
                for entry in tar:
                    if entry.isfile() and entry.name.removeprefix("./") == "opt/google/chrome/chrome_crashpad_handler":
                        out.parent.mkdir(exist_ok=True, parents=True)
                        with tar.extractfile(entry) as stream, out.open("wb") as dest:
                            shutil.copyfileobj(stream, dest)
                        print(out, entry.size)
                        sys.exit(0)
            break
        f.seek(size + size % 2, 1)
raise SystemExit("Crashpad handler missing")
