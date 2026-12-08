#!/usr/bin/env python3
"""Send Geoputer UI test keys and save a display hardcopy over USB CDC."""

import argparse
import base64
from pathlib import Path
import struct
import time


def read_reply(port, prefix, deadline):
    while time.monotonic() < deadline:
        line = port.readline()
        if line.startswith(prefix):
            return line.rstrip(b"\r\n")
    raise TimeoutError(f"No complete {prefix.decode()} reply")


def read_frame(port):
    deadline = time.monotonic() + 35
    header = read_reply(port, b"@SS ", deadline).split()
    if len(header) != 6 or header[1] != b"BEGIN":
        raise ValueError(b" ".join(header).decode("ascii"))
    width, height = map(int, header[2:4])
    encoding = header[4]
    depth = {b"INDEX4": 4, b"RGB565BE": 16}.get(encoding)
    size = int(header[5])
    if depth is None or (width, height) != (240, 135) or size != width * height * depth // 8:
        raise ValueError("Unsupported frame dimensions or format")

    palette = []
    if depth == 4:
        parts = read_reply(port, b"@SS ", deadline).split()
        if parts[1:2] != [b"PAL"] or not 1 <= len(parts[2:]) <= 16:
            raise ValueError("Missing or invalid frame palette")
        palette = [int(value, 16) for value in parts[2:]]
        if any(not 0 <= color <= 0xFFFF for color in palette):
            raise ValueError("Palette entry is outside RGB565")

    pixels = bytearray()
    while len(pixels) < size:
        _, offset, payload = read_reply(port, b"@SS+", deadline).split()
        if int(offset) != len(pixels):
            raise ValueError("Missing or out-of-order frame bytes")
        chunk = base64.b64decode(payload, validate=True)
        if not chunk or len(pixels) + len(chunk) > size:
            raise ValueError("Invalid frame chunk size")
        pixels.extend(chunk)
    if read_reply(port, b"@SS ", deadline) != b"@SS END":
        raise ValueError("Missing frame end")
    return width, height, depth, palette, pixels


def write_bmp(path, width, height, depth, palette, pixels):
    extra = bytearray()
    if depth == 4:
        for color in palette + [0] * (16 - len(palette)):
            r = ((color >> 11) & 31) * 255 // 31
            g = ((color >> 5) & 63) * 255 // 63
            b = (color & 31) * 255 // 31
            extra.extend((b, g, r, 0))
    else:
        extra.extend(struct.pack("<III", 0xF800, 0x07E0, 0x001F))
        pixels[0::2], pixels[1::2] = pixels[1::2], pixels[0::2]

    row_bytes = width * depth // 8
    padding = bytes((-row_bytes) % 4)
    image_size = (row_bytes + len(padding)) * height
    offset = 54 + len(extra)
    with path.open("wb") as output:
        output.write(struct.pack("<2sIHHI", b"BM", offset + image_size, 0, 0, offset))
        output.write(struct.pack("<IiiHHIIiiII", 40, width, -height, 1, depth,
                                 0 if depth == 4 else 3, image_size, 0, 0,
                                 16 if depth == 4 else 0, 0))
        output.write(extra)
        for start in range(0, len(pixels), row_bytes):
            output.write(pixels[start:start + row_bytes])
            output.write(padding)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="USB serial port, e.g. COM3 or /dev/ttyACM0")
    parser.add_argument("--key", action="append", default=[], help="Send one key. Repeat for a sequence.")
    parser.add_argument("--frame", type=Path, metavar="OUT.bmp", help="Save the frame after sending keys.")
    args = parser.parse_args()
    if not args.key and args.frame is None:
        parser.error("Specify --key, --frame, or both.")
    if any(not key or len(key) > 18 or not key.isascii() or "\r" in key or "\n" in key for key in args.key):
        parser.error("Each --key must be one ASCII key name.")
    try:
        import serial
    except ImportError:
        parser.exit(1, "Install pyserial (python -m pip install pyserial).\n")

    try:
        port = serial.Serial(baudrate=115200, timeout=0.15, write_timeout=2)
        port.port = args.port
        port.dtr = port.rts = True
        port.open()
        with port:
            for key in args.key:
                port.write(f"/key {key}\n".encode("ascii"))
                reply = read_reply(port, b"@KEY ", time.monotonic() + 3)
                if reply != b"@KEY OK":
                    raise ValueError(reply.decode("ascii"))
            if args.frame is not None:
                port.write(b"/ss\n")
                write_bmp(args.frame, *read_frame(port))
    except (OSError, TimeoutError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
