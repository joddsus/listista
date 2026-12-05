#!/usr/bin/env python3
"""Build the Windows .ico and the macOS .icns from the shipped PNG icons.

The hicolor PNGs are the single source every platform edition uses; this
script repacks them into the two containers each desktop reads without any
image library installed, so the icons can be regenerated with:

    python3 tools/make-platform-icons.py
"""

import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ICONS = ROOT / "icons"
SIZES = (16, 24, 32, 48, 64, 128, 256)


def read_png(path):
    """Decode an 8-bit RGB/RGBA PNG into (width, height, RGBA bytes)."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path} is not a PNG")
    pos, chunks = 8, {}
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        chunks.setdefault(kind, bytearray()).extend(body)
        pos += 12 + length
    width, height, depth, color = struct.unpack(">IIBB", chunks[b"IHDR"][:10])
    if depth != 8 or color not in (2, 6):
        raise ValueError(f"{path}: unsupported PNG (depth {depth}, colour {color})")
    bpp = 4 if color == 6 else 3
    raw = zlib.decompress(bytes(chunks[b"IDAT"]))
    stride = width * bpp
    rows, prev = [], bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        filter_type = raw[start]
        row = bytearray(raw[start + 1:start + 1 + stride])
        for x in range(stride):
            left = row[x - bpp] if x >= bpp else 0
            up = prev[x]
            up_left = prev[x - bpp] if x >= bpp else 0
            if filter_type == 1:
                row[x] = (row[x] + left) & 0xFF
            elif filter_type == 2:
                row[x] = (row[x] + up) & 0xFF
            elif filter_type == 3:
                row[x] = (row[x] + ((left + up) >> 1)) & 0xFF
            elif filter_type == 4:
                p = left + up - up_left
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - up_left)
                predictor = left if pa <= pb and pa <= pc else (up if pb <= pc else up_left)
                row[x] = (row[x] + predictor) & 0xFF
            elif filter_type != 0:
                raise ValueError(f"{path}: unsupported PNG filter {filter_type}")
        if bpp == 3:
            rgba = bytearray()
            for x in range(width):
                rgba += row[x * 3:x * 3 + 3] + b"\xff"
            row = rgba
        rows.append(row)
        prev = row
    return width, height, rows


def ico_entry(width, height, rgba_rows):
    """A 32-bit bottom-up BITMAPINFOHEADER image plus an opaque AND mask."""
    header = struct.pack("<IiiHHIIiiII", 40, width, height * 2, 1, 32, 0,
                         width * height * 4, 0, 0, 0, 0)
    pixels = bytearray()
    for row in reversed(rgba_rows):
        for x in range(0, len(row), 4):
            r, g, b, a = row[x:x + 4]
            pixels += bytes((b, g, r, a))
    mask_stride = ((width + 31) // 32) * 4
    mask = bytes(height * mask_stride)
    return header + bytes(pixels) + mask


def png_entry(path):
    data = path.read_bytes()
    header = struct.pack("<IiiHHIIiiII", 40, 256, 512, 1, 32, 0, 0, 0, 0, 0, 0)
    return header + data


def make_ico():
    entries = []
    for size in SIZES:
        png = ICONS / f"listista-{size}.png"
        if not png.exists():
            raise SystemExit(f"missing {png}")
        if size >= 128:
            entries.append((size, png_entry(png)))
        else:
            width, height, rows = read_png(png)
            if (width, height) != (size, size):
                raise SystemExit(f"{png} is {width}x{height}, expected {size}x{size}")
            entries.append((size, ico_entry(width, height, rows)))
    blob = struct.pack("<HHH", 0, 1, len(entries))
    offset = 6 + 16 * len(entries)
    for size, data in entries:
        side = 0 if size == 256 else size
        blob += struct.pack("<BBBBHHII", side, side, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    for _, data in entries:
        blob += data
    target = ICONS / "listista.ico"
    target.write_bytes(blob)
    print(f"wrote {target} ({len(blob)} bytes, {len(entries)} sizes)")


def make_icns():
    # Apple's icon types: icp4/5/6 are 16/32/64 px, ic07..ic10 are
    # 128/256/512/1024 px, and ic11..ic14 are the 2x variants.
    types = {16: "icp4", 32: "icp5", 64: "icp6", 128: "ic07", 256: "ic08"}
    elements = []
    for size, kind in types.items():
        png = ICONS / f"listista-{size}.png"
        if not png.exists():
            raise SystemExit(f"missing {png}")
        elements.append((kind, png.read_bytes()))
    twice = {32: "ic11", 64: "ic12", 256: "ic13"}
    for size, kind in twice.items():
        elements.append((kind, (ICONS / f"listista-{size}.png").read_bytes()))
    body = b""
    for kind, data in elements:
        body += kind.encode("ascii") + struct.pack(">I", len(data) + 8) + data
    blob = b"icns" + struct.pack(">I", len(body) + 8) + body
    target = ICONS / "listista.icns"
    target.write_bytes(blob)
    print(f"wrote {target} ({len(blob)} bytes, {len(elements)} images)")


if __name__ == "__main__":
    make_ico()
    make_icns()
