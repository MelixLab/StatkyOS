#!/usr/bin/env python3
"""Bake the compact 4-bit panorama font used by the kernel blue screen.

The kernel cannot call into the user font engine from fatal(), and the boot
payload is size-limited, so the ASCII glyphs are rasterized once from
HarmonyOS Sans SC and stored as 4-bit coverage bitmaps with PackBits RLE.
Layout (little endian):
  u16 offBody, offHeading, offHero
Atlas:
  u8 count, u8 lineH, u8 ascent, u8 reserved
  u8 map[count]                       ASCII code for each glyph
  U8[5] meta[count]                   advance, xoff(i8), yoff(i8), w, h
  u16 offsets[count+1]                relative to packed stream start
  u8 stream[]
"""
import sys
from PIL import Image, ImageDraw, ImageFont


def packbits(data: bytes) -> bytes:
    out = bytearray()
    i, n = 0, len(data)
    while i < n:
        j = i + 1
        while j < n and data[j] == data[i] and j - i < 129:
            j += 1
        run = j - i
        if run >= 3:
            out += bytes([128 + run - 2, data[i]])
            i = j
            continue
        start = i
        i += 1
        while i < n and i - start < 128:
            if i + 2 < n and data[i] == data[i + 1] == data[i + 2]:
                break
            i += 1
        out += bytes([i - start - 1]) + data[start:i]
    return bytes(out)


def build_atlas(font_path: str, size: int, chars):
    font = ImageFont.truetype(font_path, size)
    ascent, descent = font.getmetrics()
    line_h = ascent + descent
    if line_h > 255 or ascent > 255:
        raise SystemExit("font line metrics no longer fit in u8")
    maps = bytearray()
    metas = bytearray()
    stream = bytearray()
    offsets = []
    max_raw = 0
    for cp in chars:
        offsets.append(len(stream))
        ch = chr(cp)
        adv = max(1, round(font.getlength(ch)))
        if cp == 32:
            w = h = xo = 0
            yo = ascent
        else:
            bbox = font.getbbox(ch, anchor="ls")
            x0, y0, x1, y1 = bbox
            w, h = x1 - x0, y1 - y0
            if w <= 0 or h <= 0:
                w = h = xo = 1
                yo = 0
            else:
                xo = x0
                yo = ascent + y0
            if not (-128 <= xo <= 127 and -128 <= yo <= 127):
                raise SystemExit(f"glyph {ch!r} offset out of i8 range: {xo},{yo}")
            if w > 255 or h > 255:
                raise SystemExit(f"glyph {ch!r} too large: {w}x{h}")
            img = Image.new("L", (w, h), 0)
            ImageDraw.Draw(img).text((-x0, -y0), ch, font=font, fill=255, anchor="ls")
            px = img.load()
            packed = bytearray()
            for y in range(h):
                for x in range(0, w, 2):
                    a = px[x, y]
                    b = px[x + 1, y] if x + 1 < w else 0
                    va = max(0, min(15, round(a / 255 * 15)))
                    vb = max(0, min(15, round(b / 255 * 15)))
                    packed.append((va << 4) | vb)
            max_raw = max(max_raw, len(packed))
            stream += packbits(bytes(packed))
        maps.append(cp)
        metas += bytes([adv, xo & 0xFF, yo & 0xFF, w, h])
    if len(stream) > 65535 or max_raw > 4096:
        raise SystemExit(f"atlas too large: stream={len(stream)} max_raw={max_raw}")
    head = bytearray([len(chars), line_h, ascent, 0]) + maps + metas
    for off in offsets + [len(stream)]:
        head += off.to_bytes(2, "little")
    return bytes(head + stream)


def main():
    if len(sys.argv) != 4:
        raise SystemExit("usage: font_panic.py OUT REGULAR.ttf MEDIUM.ttf")
    out_path, regular, medium = sys.argv[1:4]
    body = build_atlas(regular, 26, list(range(32, 127)))
    # Reasons are uppercased before drawing; keep the heading subset small.
    heading_chars = [ord(c) for c in " -./0123456789:ABCDEFGHIJKLMNOPQRSTUVWXYZ"]
    heading = build_atlas(medium, 36, heading_chars)
    hero = build_atlas(medium, 84, [ord(":"), ord("(")])
    off_body = 6
    off_heading = off_body + len(body)
    off_hero = off_heading + len(heading)
    total = off_hero + len(hero)
    if off_hero > 65535 or off_body > 65535:
        raise SystemExit("atlas layout overflow")
    with open(out_path, "wb") as f:
        f.write(off_body.to_bytes(2, "little") + off_heading.to_bytes(2, "little") +
                off_hero.to_bytes(2, "little") + body + heading + hero)
    print(f"panic font {total} bytes (body {len(body)}, heading {len(heading)}, hero {len(hero)})")


if __name__ == "__main__":
    main()
