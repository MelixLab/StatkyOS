#!/usr/bin/env python3
"""Statky code-signing CA, timestamp authority and executable signature tool.

Trailer format (little endian, appended after the original executable bytes):

  header (40 bytes)
    0  magic[8]          "STKSIG01"
    8  version u32       1
   12  flags u32         bit0 manifest present
   16  count u32         number of signature records (0..4)
   20  req_priv u32      0 = user, 1 = administrator
   24  core_size u32     original executable size
   28  reserved[12]
  record * count (1232 bytes each)
    0  magic[4]          "SIGR"
    4  rec_size u32      1232
    8  algorithm u32     1 = RSA-2048 + SHA-256 (PKCS#1 v1.5)
   12  req_priv u32
   16  signed_time u32   Unix seconds
   20  flags u32         bit0 timestamp token present, bit1 embedded issuer cert
   24  serial[16]        signer certificate serial
   40  signer[64]        NUL padded UTF-8 (certificate subject)
  104  issuer[64]        NUL padded UTF-8 (certificate issuer)
  168  pub_n[256]        big-endian RSA modulus of the signer key
  424  signature[256]    PKCS#1 v1.5 SHA-256 over canonical message digest
  680  ts_serial[16]
  696  ts_time u32
  700  ts_flags u32      bit0 timestamp token present
  704  ts_sig[256]       TSA RSA signature over canonical timestamp digest
  960  cert_valid_from u32   certificate validity window (when flags bit1 set)
  964  cert_valid_to u32
  968  cert_sig[256]     root CA signature over the certificate digest
 1224  reserved[8]
  footer (16 bytes)
    0  trailer_size u32
    4  reserved u32
    8  end_magic[8]      "STKEND01"

The OS only embeds the public RSA moduli of the root CA and timestamp authority
in common/trust_anchor.h. Code-signing certificates issued by the CA are carried
in the signature record and verified against the embedded root CA at runtime, so
any certificate issued with the local CA key is trusted without rebuilding the OS.
Private keys live only in resources/ca on this machine.
"""
import argparse
import base64
import hashlib
import json
import os
import secrets
import struct
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CA_DIR = ROOT / "resources" / "ca"
CA_KEY = CA_DIR / "ca_key.json"
TSA_KEY = CA_DIR / "tsa_key.json"
UNTRUSTED_KEY = CA_DIR / "untrusted_key.json"
TRUST_HEADER = ROOT / "common" / "trust_anchor.h"

TRAILER_MAGIC = b"STKSIG01"
END_MAGIC = b"STKEND01"
REC_MAGIC = b"SIGR"
CERT_FORMAT = "stk-cert-1"
CERT_DOMAIN = b"STKCERT1"
HEADER_SIZE = 40
REC_SIZE = 1232
REC_LEGACY_SIZE = 960
CERT_VALID_FROM_OFF = 960
CERT_VALID_TO_OFF = 964
CERT_SIG_OFF = 968
CERT_SIG_SIZE = 256
FOOTER_SIZE = 16
MAX_RECORDS = 4
ALG_RSA2048_SHA256 = 1
SIG_DOMAIN = b"STKSIG1-META1"
TSA_DOMAIN = b"STKTSA1"
DIGEST_INFO_PREFIX = bytes.fromhex("3031300d060960864801650304020105000420")
REC_FLAG_TIMESTAMP = 1
REC_FLAG_CERT = 2

# Trust anchor validity window (Unix seconds).
VALID_FROM = 1767225600   # 2026-01-01 00:00:00 UTC
VALID_TO = 2082758400     # 2036-01-01 00:00:00 UTC


def b64e(b):
    return base64.b64encode(b).decode("ascii")


def b64d(s):
    return base64.b64decode(s.encode("ascii"))


def le32(v):
    return struct.pack("<I", v & 0xFFFFFFFF)


def pad64(s):
    b = s.encode("utf-8")
    if len(b) > 63:
        raise ValueError("certificate name too long")
    return b + b"\x00" * (64 - len(b))


def is_probable_prime(n, rounds=32):
    if n < 2:
        return False
    small = (2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53, 59, 61, 67, 71, 73, 79, 83, 89, 97)
    for p in small:
        if n == p:
            return True
        if n % p == 0:
            return False
    d = n - 1
    s = 0
    while d % 2 == 0:
        s += 1
        d //= 2
    for _ in range(rounds):
        a = secrets.randbelow(n - 3) + 2
        x = pow(a, d, n)
        if x == 1 or x == n - 1:
            continue
        for _ in range(s - 1):
            x = (x * x) % n
            if x == n - 1:
                break
        else:
            return False
    return True


def gen_prime(bits):
    while True:
        x = secrets.randbits(bits) | (1 << (bits - 1)) | 1
        if is_probable_prime(x):
            return x


def gen_rsa_key(bits, subject, issuer=None):
    e = 65537
    while True:
        p = gen_prime(bits // 2)
        q = gen_prime(bits // 2)
        if p == q:
            continue
        n = p * q
        if n.bit_length() != bits:
            continue
        phi = (p - 1) * (q - 1)
        if phi % e == 0:
            continue
        d = pow(e, -1, phi)
        break
    return {
        "format": "stk-rsa-key-1",
        "bits": bits,
        "n": format(n, "x"),
        "e": e,
        "d": format(d, "x"),
        "serial": secrets.token_hex(16),
        "subject": subject,
        "issuer": issuer or subject,
        "valid_from": VALID_FROM,
        "valid_to": VALID_TO,
        "created": int(time.time()),
    }


def load_key(path):
    with open(path, "r", encoding="utf-8") as f:
        k = json.load(f)
    k["n_int"] = int(k["n"], 16)
    k["d_int"] = int(k["d"], 16)
    k["serial_bytes"] = bytes.fromhex(k["serial"])
    return k


def save_key(path, k):
    path.parent.mkdir(parents=True, exist_ok=True)
    out = dict(k)
    for x in ("n_int", "d_int", "serial_bytes"):
        out.pop(x, None)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(out, f, indent=2)
        f.write("\n")


def rsa_sign_digest(key, digest32):
    n = key["n_int"]
    size = (n.bit_length() + 7) // 8
    di = DIGEST_INFO_PREFIX + digest32
    ps_len = size - 3 - len(di)
    if ps_len < 8:
        raise ValueError("RSA key too small")
    em = b"\x00\x01" + b"\xff" * ps_len + b"\x00" + di
    m = int.from_bytes(em, "big")
    s = pow(m, key["d_int"], n)
    return s.to_bytes(size, "big")


def rsa_verify_digest(n, e, sig, digest32):
    size = (n.bit_length() + 7) // 8
    if len(sig) != size:
        return False
    s = int.from_bytes(sig, "big")
    if s >= n:
        return False
    em = pow(s, e, n).to_bytes(size, "big")
    di = DIGEST_INFO_PREFIX + digest32
    ps_len = size - 3 - len(di)
    want = b"\x00\x01" + b"\xff" * ps_len + b"\x00" + di
    return secrets.compare_digest(em, want)


def pub_bytes(n):
    return n.to_bytes(256, "big")


def cert_message_digest(cert):
    """Digest of the certificate payload, signed by the root CA."""
    msg = (
        CERT_DOMAIN
        + pad64(cert["subject"])
        + pad64(cert["issuer"])
        + bytes.fromhex(cert["serial"])
        + int(cert["n"], 16).to_bytes(256, "big")
        + le32(cert["e"])
        + le32(cert["valid_from"])
        + le32(cert["valid_to"])
    )
    return hashlib.sha256(msg).digest()


def verify_leaf_cert(cert, ca_key):
    """Return True if cert is a code-signing cert properly signed by ca_key."""
    try:
        if cert.get("format") != CERT_FORMAT or cert.get("type") != "code-signing":
            return False
        if cert.get("issuer") != ca_key.get("subject"):
            return False
        if cert.get("subject") == cert.get("issuer") or not cert.get("subject"):
            return False
        n = int(cert["n"], 16)
        if n.bit_length() != 2048 or cert.get("e") != 65537:
            return False
        sig = bytes.fromhex(cert["signature"])
        return rsa_verify_digest(ca_key["n_int"], 65537, sig, cert_message_digest(cert))
    except Exception:
        return False


def load_cert(name):
    path = CA_DIR / (name + "_cert.json")
    if not path.exists():
        raise SystemExit(f"certificate not found: {path}")
    return json.loads(path.read_text(encoding="utf-8"))


def load_cert_key(name, ca_key):
    """Return (key, cert) for a CA-issued signing certificate, validating both."""
    cert = load_cert(name)
    if not verify_leaf_cert(cert, ca_key):
        raise SystemExit(f"certificate {name}_cert.json is not validly signed by the root CA")
    key_path = CA_DIR / (name + "_key.json")
    if not key_path.exists():
        raise SystemExit(f"private key for certificate {name} not found: {key_path}")
    key = load_key(key_path)
    if key["n"] != cert["n"] or key["serial"] != cert["serial"] or key["subject"] != cert["subject"]:
        raise SystemExit(f"private key {key_path.name} does not match certificate {name}_cert.json")
    return key, cert


def file_digest(core):
    return hashlib.sha256(core).digest()


def sig_message_digest(core_digest, core_size, alg, req_priv, signed_time, flags, serial, signer, issuer, pub_n):
    msg = (
        SIG_DOMAIN
        + core_digest
        + le32(core_size)
        + le32(alg)
        + le32(req_priv)
        + le32(signed_time)
        + le32(flags)
        + serial
        + pad64(signer)
        + pad64(issuer)
        + pub_n
    )
    return hashlib.sha256(msg).digest()


def tsa_message_digest(core_digest, signature, core_size, signed_time, ts_time):
    msg = (
        TSA_DOMAIN
        + core_digest
        + signature
        + le32(core_size)
        + le32(signed_time)
        + le32(ts_time)
    )
    return hashlib.sha256(msg).digest()


def make_record(key, tsa_key, core, req_priv, signer=None, issuer=None, signed_time=None, flags=1, tamper=False, cert=None, ca_key=None):
    core_digest = file_digest(core)
    core_size = len(core)
    if signed_time is None:
        signed_time = int(time.time())
    if cert is not None:
        if ca_key is None or not verify_leaf_cert(cert, ca_key):
            raise ValueError("certificate is not validly signed by the root CA")
        if key["n"] != cert["n"] or key["serial"] != cert["serial"]:
            raise ValueError("private key does not match certificate")
        signer = cert["subject"]
        issuer = cert["issuer"]
    else:
        signer = signer or key["subject"]
        issuer = issuer or key.get("issuer", signer)
    serial = key["serial_bytes"]
    n = key["n_int"]
    pub_n = pub_bytes(n)
    ts_time = signed_time
    ts_flags = 0
    ts_serial = b"\x00" * 16
    ts_sig = b"\x00" * 256
    record_flags = 0
    if cert is not None:
        record_flags |= REC_FLAG_CERT
    if tsa_key is not None and flags:
        ts_serial = tsa_key["serial_bytes"]
        ts_flags = 1
        record_flags |= REC_FLAG_TIMESTAMP
    digest = sig_message_digest(core_digest, core_size, ALG_RSA2048_SHA256, req_priv,
                                signed_time, record_flags, serial, signer, issuer, pub_n)
    signature = rsa_sign_digest(key, digest)
    if tamper:
        signature = bytes([signature[0] ^ 0x5A]) + signature[1:]
    if ts_flags:
        ts_digest = tsa_message_digest(core_digest, signature, core_size, signed_time, ts_time)
        ts_sig = rsa_sign_digest(tsa_key, ts_digest)
    rec = bytearray(REC_SIZE)
    rec[0:4] = REC_MAGIC
    struct.pack_into("<I", rec, 4, REC_SIZE)
    struct.pack_into("<I", rec, 8, ALG_RSA2048_SHA256)
    struct.pack_into("<I", rec, 12, req_priv)
    struct.pack_into("<I", rec, 16, signed_time & 0xFFFFFFFF)
    struct.pack_into("<I", rec, 20, record_flags)
    rec[24:40] = serial
    rec[40:104] = pad64(signer)
    rec[104:168] = pad64(issuer)
    rec[168:424] = pub_n
    rec[424:680] = signature
    rec[680:696] = ts_serial
    struct.pack_into("<I", rec, 696, ts_time & 0xFFFFFFFF)
    struct.pack_into("<I", rec, 700, ts_flags)
    rec[704:960] = ts_sig
    if cert is not None:
        struct.pack_into("<I", rec, CERT_VALID_FROM_OFF, cert["valid_from"] & 0xFFFFFFFF)
        struct.pack_into("<I", rec, CERT_VALID_TO_OFF, cert["valid_to"] & 0xFFFFFFFF)
        rec[CERT_SIG_OFF:CERT_SIG_OFF + CERT_SIG_SIZE] = bytes.fromhex(cert["signature"])
    return bytes(rec), signature


def build_trailer(core, req_priv, records):
    if len(records) > MAX_RECORDS:
        raise ValueError("too many signatures (max 4)")
    hdr = bytearray(HEADER_SIZE)
    hdr[0:8] = TRAILER_MAGIC
    struct.pack_into("<I", hdr, 8, 1)
    struct.pack_into("<I", hdr, 12, 1)
    struct.pack_into("<I", hdr, 16, len(records))
    struct.pack_into("<I", hdr, 20, req_priv)
    struct.pack_into("<I", hdr, 24, len(core))
    body = b"".join(records)
    trailer_size = HEADER_SIZE + len(body) + FOOTER_SIZE
    foot = bytearray(FOOTER_SIZE)
    struct.pack_into("<I", foot, 0, trailer_size)
    foot[8:16] = END_MAGIC
    return bytes(hdr) + body + bytes(foot)


def split_trailer(data):
    """Return (core_bytes, trailer_info or None)."""
    if len(data) < FOOTER_SIZE:
        return data, None
    foot = data[-FOOTER_SIZE:]
    if foot[8:16] != END_MAGIC:
        return data, None
    trailer_size = struct.unpack_from("<I", foot, 0)[0]
    if trailer_size < HEADER_SIZE + FOOTER_SIZE or trailer_size > len(data):
        return data, None
    start = len(data) - trailer_size
    hdr = data[start:start + HEADER_SIZE]
    if hdr[0:8] != TRAILER_MAGIC:
        return data, None
    version, flags, count, req_priv, core_size = struct.unpack_from("<IIIII", hdr, 8)
    if version != 1 or count > MAX_RECORDS:
        return data, None
    if HEADER_SIZE + count * REC_SIZE + FOOTER_SIZE != trailer_size:
        return data, None
    if core_size != start:
        return data, None
    records = []
    pos = start + HEADER_SIZE
    for _ in range(count):
        rec = data[pos:pos + REC_SIZE]
        if len(rec) != REC_SIZE or rec[0:4] != REC_MAGIC or struct.unpack_from("<I", rec, 4)[0] != REC_SIZE:
            return data, None
        records.append(rec)
        pos += REC_SIZE
    return data[:start], {"flags": flags, "count": count, "req_priv": req_priv, "core_size": core_size, "records": records}


def parse_record(rec):
    alg, req_priv, signed_time, flags = struct.unpack_from("<IIII", rec, 8)
    serial = rec[24:40]
    signer = rec[40:104].split(b"\x00", 1)[0].decode("utf-8", "replace")
    issuer = rec[104:168].split(b"\x00", 1)[0].decode("utf-8", "replace")
    pub_n = rec[168:424]
    signature = rec[424:680]
    ts_serial = rec[680:696]
    ts_time, ts_flags = struct.unpack_from("<II", rec, 696)
    ts_sig = rec[704:960]
    cert_valid_from, cert_valid_to = struct.unpack_from("<II", rec, CERT_VALID_FROM_OFF)
    cert_sig = rec[CERT_SIG_OFF:CERT_SIG_OFF + CERT_SIG_SIZE]
    return {
        "algorithm": alg, "req_priv": req_priv, "signed_time": signed_time, "flags": flags,
        "serial": serial, "signer": signer, "issuer": issuer, "pub_n": pub_n,
        "signature": signature, "ts_serial": ts_serial, "ts_time": ts_time,
        "ts_flags": ts_flags, "ts_sig": ts_sig,
        "cert_valid_from": cert_valid_from, "cert_valid_to": cert_valid_to, "cert_sig": cert_sig,
    }


def verify_record_cert(r, ca_key):
    """Validate an embedded CA-issued certificate carried in a signature record."""
    if not (r["flags"] & REC_FLAG_CERT):
        return False
    cert = {
        "format": CERT_FORMAT,
        "type": "code-signing",
        "subject": r["signer"],
        "issuer": r["issuer"],
        "serial": r["serial"].hex(),
        "e": 65537,
        "n": format(int.from_bytes(r["pub_n"], "big"), "x"),
        "valid_from": r["cert_valid_from"],
        "valid_to": r["cert_valid_to"],
        "signature": r["cert_sig"].hex(),
    }
    if not verify_leaf_cert(cert, ca_key):
        return False
    return r["cert_valid_from"] <= r["signed_time"] <= r["cert_valid_to"]


def inspect_bytes(data, ca_key, tsa_key):
    core, tr = split_trailer(data)
    out = {"core_size": len(core), "has_manifest": tr is not None, "required_priv": 0,
           "records": [], "overall": "none"}
    if tr is None:
        return out
    core_digest = file_digest(core)
    ca_n = ca_key["n_int"]
    tsa_n = tsa_key["n_int"]
    out["required_priv"] = tr["req_priv"]
    statuses = []
    for rec in tr["records"]:
        r = parse_record(rec)
        n = int.from_bytes(r["pub_n"], "big")
        msg_digest = sig_message_digest(core_digest, len(core), r["algorithm"], r["req_priv"],
                                        r["signed_time"], r["flags"], r["serial"], r["signer"],
                                        r["issuer"], r["pub_n"])
        valid = r["algorithm"] == ALG_RSA2048_SHA256 and rsa_verify_digest(n, 65537, r["signature"], msg_digest)
        cert_trusted = False
        if valid and r["pub_n"] == pub_bytes(ca_n):
            trusted = True
        elif valid and verify_record_cert(r, ca_key):
            trusted = True
            cert_trusted = True
        else:
            trusted = False
        if not valid:
            status = "invalid"
        elif trusted:
            status = "trusted"
        else:
            status = "selfsigned"
        ts_ok = False
        if r["ts_flags"] & 1:
            ts_digest = tsa_message_digest(core_digest, r["signature"], len(core), r["signed_time"], r["ts_time"])
            ts_ok = rsa_verify_digest(tsa_n, 65537, r["ts_sig"], ts_digest)
        statuses.append(status)
        r["status"] = status
        r["timestamp_ok"] = ts_ok
        r["valid"] = valid
        r["cert_trusted"] = cert_trusted
        out["records"].append(r)
    if not statuses:
        out["overall"] = "none"
    elif all(s == "trusted" for s in statuses):
        out["overall"] = "trusted"
    elif any(s == "invalid" for s in statuses):
        out["overall"] = "invalid"
    else:
        out["overall"] = "selfsigned"
    return out


def ensure_dir():
    CA_DIR.mkdir(parents=True, exist_ok=True)


def write_trust_header(ca_key, tsa_key):
    ca_n = pub_bytes(ca_key["n_int"])
    tsa_n = pub_bytes(tsa_key["n_int"])

    def arr(name, data):
        lines = []
        for i in range(0, len(data), 16):
            lines.append("    " + ",".join("0x%02x" % b for b in data[i:i + 16]) + ",")
        return "static const unsigned char %s[%d] = {\n%s\n};\n" % (name, len(data), "\n".join(lines))

    def cstr(s):
        return s.replace("\\", "\\\\").replace('"', '\\"')

    text = """#ifndef STATKY_TRUST_ANCHOR_H
#define STATKY_TRUST_ANCHOR_H
/* Generated by tools/stksign.py init. Only public trust anchors are in the OS. */
%s
%s
%s
%s
static const char sts_ca_name[] = "%s";
static const char sts_tsa_name[] = "%s";
static const unsigned sts_ca_valid_from = %du;
static const unsigned sts_ca_valid_to = %du;
static const unsigned sts_tsa_valid_from = %du;
static const unsigned sts_tsa_valid_to = %du;
#endif
""" % (
        arr("sts_ca_n", ca_n),
        arr("sts_tsa_n", tsa_n),
        arr("sts_ca_serial", ca_key["serial_bytes"]),
        arr("sts_tsa_serial", tsa_key["serial_bytes"]),
        cstr(ca_key["subject"]),
        cstr(tsa_key["subject"]),
        ca_key["valid_from"], ca_key["valid_to"],
        tsa_key["valid_from"], tsa_key["valid_to"],
    )
    TRUST_HEADER.parent.mkdir(parents=True, exist_ok=True)
    TRUST_HEADER.write_text(text, encoding="utf-8")


def cmd_init(force=False):
    ensure_dir()
    changed = False
    if force or not CA_KEY.exists():
        print("Generating RSA-2048 root CA key (kept only on this computer)...")
        save_key(CA_KEY, gen_rsa_key(2048, "Statky Development CA"))
        changed = True
    if force or not TSA_KEY.exists():
        print("Generating RSA-2048 timestamp authority key...")
        save_key(TSA_KEY, gen_rsa_key(2048, "Statky Timestamp Authority"))
        changed = True
    ca = load_key(CA_KEY)
    tsa = load_key(TSA_KEY)
    if changed or force or not TRUST_HEADER.exists():
        write_trust_header(ca, tsa)
        print("Wrote", TRUST_HEADER.relative_to(ROOT))
    print("CA key:   ", CA_KEY.relative_to(ROOT), "(private, never distribute)")
    print("TSA key:  ", TSA_KEY.relative_to(ROOT), "(private, never distribute)")
    print("CA serial:", ca["serial"])
    print("TSA serial:", tsa["serial"])


def cmd_issue(args):
    ensure_dir()
    ca = load_key(CA_KEY)
    subject = args.subject
    name = args.name
    if len(subject.encode("utf-8")) > 63:
        raise SystemExit("subject too long (max 63 UTF-8 bytes)")
    key_path = CA_DIR / (name + "_key.json")
    cert_path = CA_DIR / (name + "_cert.json")
    if (key_path.exists() or cert_path.exists()) and not args.force:
        raise SystemExit(f"{key_path.name} or {cert_path.name} already exists; use --force to reissue")
    print(f"Generating RSA-2048 code-signing key for {subject}...")
    key = gen_rsa_key(2048, subject, issuer=ca["subject"])
    cert = {
        "format": CERT_FORMAT,
        "type": "code-signing",
        "subject": key["subject"],
        "issuer": ca["subject"],
        "serial": key["serial"],
        "bits": 2048,
        "e": key["e"],
        "n": key["n"],
        "valid_from": key["valid_from"],
        "valid_to": key["valid_to"],
        "created": key["created"],
        "ca_serial": ca["serial"],
    }
    cert["signature"] = rsa_sign_digest(ca, cert_message_digest(cert)).hex()
    if not verify_leaf_cert(cert, ca):
        raise SystemExit("internal error: issued certificate failed self-check")
    save_key(key_path, key)
    cert_path.write_text(json.dumps(cert, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print("Issued certificate:", cert["subject"], "issued by", cert["issuer"])
    print("  serial:", cert["serial"])
    print("  private key:", key_path.relative_to(ROOT), "(private, never distribute)")
    print("  certificate:", cert_path.relative_to(ROOT))
    print("The OS trusts this certificate through the embedded root CA; no rebuild needed.")


def get_untrusted_key():
    ensure_dir()
    if not UNTRUSTED_KEY.exists():
        print("Generating untrusted self-signed test key...", file=sys.stderr)
        save_key(UNTRUSTED_KEY, gen_rsa_key(2048, "未知开发者（自签名）", "未知开发者（自签名）"))
    return load_key(UNTRUSTED_KEY)


def parse_priv(s):
    s = s.lower()
    if s in ("user", "0", "none"):
        return 0
    if s in ("admin", "administrator", "1"):
        return 1
    raise argparse.ArgumentTypeError("privilege must be user or admin (SYSTEM is reserved for core OS services)")


def cmd_sign(args):
    data = Path(args.file).read_bytes()
    core, old = split_trailer(data)
    if args.add and old is None and len(data) != len(core):
        raise SystemExit("existing trailer invalid")
    records = list(old["records"]) if (args.add and old) else []
    req_priv = args.priv if isinstance(args.priv, int) else parse_priv(args.priv)
    if old and args.add:
        req_priv = max(req_priv, old["req_priv"])
    tsa = load_key(TSA_KEY) if (TSA_KEY.exists() and not args.no_timestamp) else None
    ca = load_key(CA_KEY)
    mode = args.mode
    cert = None
    if mode == "unsigned":
        records = []
    elif mode == "selfsigned":
        key = get_untrusted_key()
        ts = tsa if not args.no_timestamp else None
        rec, _ = make_record(key, ts, core, req_priv, flags=1)
        records.append(rec)
    elif mode == "invalid":
        key = ca
        ts = tsa if not args.no_timestamp else None
        rec, _ = make_record(key, ts, core, req_priv, flags=1, tamper=True)
        records.append(rec)
    else:
        ts = tsa if not args.no_timestamp else None
        if args.cert:
            key, cert = load_cert_key(args.cert, ca)
        else:
            key = ca
        rec, _ = make_record(key, ts, core, req_priv, flags=1 if ts else 0, cert=cert, ca_key=ca)
        records.append(rec)
    if len(records) > MAX_RECORDS:
        raise SystemExit("too many signatures (max 4)")
    trailer = build_trailer(core, req_priv, records)
    out = core + trailer
    Path(args.file).write_bytes(out)
    names = {0: "none", 1: "trusted", 2: "selfsigned", 3: "invalid"}
    if mode == "selfsigned":
        shown = "未知开发者（自签名）"
    elif mode == "unsigned":
        shown = "-"
    else:
        shown = key["subject"]
    print(f"signed {Path(args.file).name}: core={len(core)} trailer={len(trailer)} req={'admin' if req_priv else 'user'} mode={mode} signatures={len(records)} signer={shown}" + (" (via issued certificate)" if cert else ""))
    return names


def cmd_info(args):
    data = Path(args.file).read_bytes()
    core, tr = split_trailer(data)
    if tr is None and len(data) == len(core) and TRAILER_MAGIC not in data[-64:]:
        print(f"{Path(args.file).name}: no signature trailer, size={len(data)}")
        return
    ca = load_key(CA_KEY)
    tsa = load_key(TSA_KEY)
    res = inspect_bytes(data, ca, tsa)
    print(f"file: {Path(args.file).name}")
    print(f"core size: {res['core_size']} (file size {len(data)})")
    print(f"manifest: {res['has_manifest']} required_priv={'admin' if res['required_priv'] else 'user'} overall={res['overall']}")
    for i, r in enumerate(res["records"], 1):
        print(f"  signature {i}: {r['status']}  signer={r['signer']}  issuer={r['issuer']}")
        print(f"    alg=RSA-2048/SHA-256 serial={r['serial'].hex()}")
        print(f"    signed_time={r['signed_time']} timestamp_ok={r['timestamp_ok']} ts_time={r['ts_time']} ts_serial={r['ts_serial'].hex()}")
        if r.get("flags", 0) & REC_FLAG_CERT:
            print(f"    embedded certificate: valid {r['cert_valid_from']}..{r['cert_valid_to']} cert_trusted={r['cert_trusted']}")
        elif r["pub_n"] == pub_bytes(ca["n_int"]):
            print("    signer: built-in root CA directly")


def main():
    ap = argparse.ArgumentParser(description="Statky RSA-2048 code signing tool")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("init", help="generate local CA/TSA keys and trust_anchor.h")
    p.add_argument("--force", action="store_true")
    p = sub.add_parser("ensure", help="generate keys/trust header if missing")
    p = sub.add_parser("issue", help="issue a CA-signed code-signing certificate and its private key")
    p.add_argument("--subject", required=True, help="certificate name, e.g. Yinbo Statky Development")
    p.add_argument("--name", default="yinbo", help="file stem for <name>_key.json / <name>_cert.json")
    p.add_argument("--force", action="store_true", help="reissue even if files exist")
    p = sub.add_parser("sign", help="append or replace a signature trailer on an executable")
    p.add_argument("file")
    p.add_argument("--priv", default="user", type=parse_priv, help="required privilege: user or admin")
    p.add_argument("--mode", default="trusted", choices=("trusted", "selfsigned", "unsigned", "invalid"))
    p.add_argument("--cert", default=None, help="sign with a CA-issued certificate (file stem in resources/ca); default signs with the root CA directly")
    p.add_argument("--add", action="store_true", help="append to existing signatures")
    p.add_argument("--no-timestamp", action="store_true", help="omit timestamp authority token")
    p = sub.add_parser("info", help="inspect and verify a signed file")
    p.add_argument("file")
    args = ap.parse_args()
    if args.cmd == "init":
        cmd_init(args.force)
    elif args.cmd == "ensure":
        if not (CA_KEY.exists() and TSA_KEY.exists() and TRUST_HEADER.exists()):
            cmd_init(False)
    elif args.cmd == "issue":
        cmd_issue(args)
    elif args.cmd == "sign":
        cmd_sign(args)
    elif args.cmd == "info":
        cmd_info(args)


if __name__ == "__main__":
    main()
