#!/usr/bin/env python3
"""Grab the T-Deck's screen over USB serial as a PNG (needs pyserial; firmware serial command `screenshot`).

  python firmware/scripts/screenshot.py /dev/cu.usbmodem1101 out.png [--demo chat] [--scale 2] [--wait 12]

--demo <scene> first renders a canned scene: chat, think, listen, typing, settings, pair, splash, atlas.
"""
import argparse
import struct
import sys
import time
import zlib

import serial  # pip install pyserial


def png(path, w, h, rgb, scale=1):
    rows = []
    for y in range(h):
        row = rgb[y * w * 3:(y + 1) * w * 3]
        if scale > 1:
            row = b"".join(row[i:i + 3] * scale for i in range(0, len(row), 3))
        rows += [b"\x00" + row] * scale

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w * scale, h * scale, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("out")
    ap.add_argument("--demo")
    ap.add_argument("--scale", type=int, default=1)
    ap.add_argument("--wait", type=float, default=0.3,
                    help="seconds to wait after opening the port (macOS may reboot the deck on open)")
    a = ap.parse_args()
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = a.port, 115200, 0.5
    s.dtr = s.rts = False  # don't reset the ESP32-S3 when opening the port
    s.open()
    time.sleep(a.wait)
    s.reset_input_buffer()
    if a.demo:
        s.write(f"demo {a.demo}\n".encode())
        time.sleep(1.2)
        s.reset_input_buffer()
    s.write(b"screenshot\n")
    buf, end = b"", time.time() + 15
    while b"SCREENSHOT" not in buf and time.time() < end:
        buf += s.read(4096)
    if b"SCREENSHOT" not in buf:
        sys.exit("no screenshot header: is tdeck-agents firmware running on that port?")
    head, _, rest = buf.partition(b"SCREENSHOT")
    line, _, data = rest.partition(b"\n")
    w, h = (int(x) for x in line.split()[:2])
    need = w * h * 2
    while len(data) < need and time.time() < end:
        data += s.read(need - len(data))
    if len(data) < need:
        sys.exit(f"short read: {len(data)} of {need} bytes")
    rgb = bytearray()
    for i in range(0, need, 2):
        v = (data[i] << 8) | data[i + 1]  # sprite pixels are stored big-endian RGB565
        r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
        rgb += bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
    png(a.out, w, h, bytes(rgb), a.scale)
    print(f"wrote {a.out} ({w * a.scale}x{h * a.scale})")


if __name__ == "__main__":
    main()
