#!/usr/bin/env python3
"""Host-side file server for StatkyOS VM file transfer.

Usage:
    python tools/transfer_server.py [folder] [port]

The VM connects to http://10.0.2.2:<port>/list and /get?id=N&off=X&len=Y
through QEMU/VMware user-mode NAT (10.0.2.2 is the host loopback).
Only files directly inside the given folder are exposed; subdirectories are ignored.
"""
import http.server
import os
import socket
import sys
import urllib.parse

PORT = 8765
MAX_CHUNK = 262144


class TransferHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"
    folder = os.getcwd()

    def log_message(self, fmt, *args):
        sys.stdout.write("[%s] %s\n" % (self.address_string(), fmt % args))
        sys.stdout.flush()

    def _send(self, code, data, ctype="application/octet-stream"):
        try:
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)
        except (BrokenPipeError, ConnectionAbortedError, ConnectionResetError):
            pass

    def _files(self):
        try:
            names = os.listdir(self.folder)
        except OSError:
            return []
        out = []
        for name in sorted(names, key=lambda s: s.lower()):
            path = os.path.join(self.folder, name)
            if os.path.isfile(path):
                out.append((name, path))
        return out

    def do_GET(self):
        url = urllib.parse.urlparse(self.path)
        if url.path == "/list":
            lines = []
            for i, (name, path) in enumerate(self._files()):
                try:
                    size = os.path.getsize(path)
                except OSError:
                    continue
                safe = name.replace("\r", " ").replace("\n", " ").replace("|", "_")
                lines.append("%d|%d|%s\n" % (i, size, safe))
            self._send(200, "".join(lines).encode("utf-8"), "text/plain; charset=utf-8")
            return
        if url.path == "/get":
            q = urllib.parse.parse_qs(url.query)
            try:
                idx = int(q.get("id", ["-1"])[0])
                off = max(0, int(q.get("off", ["0"])[0]))
                length = int(q.get("len", ["65536"])[0])
            except ValueError:
                self._send(400, b"bad request")
                return
            if length < 0:
                length = 0
            if length > MAX_CHUNK:
                length = MAX_CHUNK
            files = self._files()
            if idx < 0 or idx >= len(files):
                self._send(404, b"no such file")
                return
            name, path = files[idx]
            try:
                with open(path, "rb") as f:
                    f.seek(off)
                    data = f.read(length)
            except OSError:
                self._send(500, b"read error")
                return
            self._send(200, data)
            return
        if url.path == "/":
            body = ("StatkyOS transfer server\nFolder: %s\nFiles: %d\n" %
                    (self.folder, len(self._files()))).encode("utf-8")
            self._send(200, body, "text/plain; charset=utf-8")
            return
        self._send(404, b"not found")


class ThreadingHTTPServer(http.server.ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def local_ips():
    ips = set()
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ips.add(s.getsockname()[0])
        s.close()
    except OSError:
        pass
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            ips.add(info[4][0])
    except OSError:
        pass
    return sorted(ip for ip in ips if not ip.startswith("127."))


def main():
    global PORT
    folder = sys.argv[1] if len(sys.argv) > 1 and sys.argv[1] else os.getcwd()
    if len(sys.argv) > 2:
        try:
            PORT = int(sys.argv[2])
        except ValueError:
            pass
    folder = os.path.abspath(folder)
    if not os.path.isdir(folder):
        print("Folder does not exist:", folder)
        sys.exit(1)
    TransferHandler.folder = folder
    if hasattr(sys.stdout, "reconfigure"):
        try:
            sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        except Exception:
            pass
    print("StatkyOS file transfer server")
    print("  Share folder :", folder)
    print("  Listen       : 0.0.0.0:%d" % PORT)
    print("  VM address   : http://10.0.2.2:%d (NAT host loopback)" % PORT)
    for ip in local_ips():
        print("  LAN address  : http://%s:%d (if VM uses bridged networking)" % (ip, PORT))
    print("Keep this window open. In StatkyOS open Tools -> Transfer -> Refresh.")
    print("Press Ctrl+C to stop.")
    server = ThreadingHTTPServer(("0.0.0.0", PORT), TransferHandler)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopped.")


if __name__ == "__main__":
    main()
