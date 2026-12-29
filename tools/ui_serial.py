#!/usr/bin/env python3
"""Send keys and capture Geoputer’s display over USB CDC."""

import argparse
import base64
import json
from pathlib import Path
import struct
import time


def read_reply(port, prefix, deadline):
    line = bytearray()
    while time.monotonic() < deadline:
        line.extend(port.readline())
        if len(line) > 8192:
            raise ValueError("CDC reply line is too long")
        if not line.endswith(b"\n"):
            continue
        if line.startswith(b"{"):
            message = json.loads(line)
            if message.get("event") == "debug":
                line.clear()
                continue
            if "error" in message:
                raise ValueError(message["error"]["message"])
            return message
        if line.startswith(prefix):
            return bytes(line).rstrip(b"\r\n")
        line.clear()
    raise TimeoutError("No complete CDC reply")


def read_exact(port, size, deadline):
    data = bytearray()
    while len(data) < size and time.monotonic() < deadline:
        data.extend(port.read(size - len(data)))
    if len(data) != size:
        raise TimeoutError("Incomplete binary frame")
    return data


def read_binary_frame(port, header, deadline):
    params = header["params"]
    if params["binary"] != {"mode": "single", "format": "chunk_u16le;frame"}:
        raise ValueError("Unsupported frame transfer format")
    frame = params["frame"]
    width, height, size = frame["width"], frame["height"], frame["bytes"]
    depth = {"INDEX4": 4, "RGB565BE": 16}.get(frame["format"])
    if depth is None or (width, height) != (240, 135) or size != width * height * depth // 8:
        raise ValueError("Unsupported frame dimensions or format")
    palette = frame.get("palette", [])
    if depth == 4 and (not 1 <= len(palette) <= 16 or any(not 0 <= n <= 0xFFFF for n in palette)):
        raise ValueError("Invalid frame palette")
    pixels = bytearray()
    while True:
        length = int.from_bytes(read_exact(port, 2, deadline), "little")
        if length == 0:
            break
        if length > size - len(pixels):
            raise ValueError("Binary frame exceeds the announced size")
        pixels.extend(read_exact(port, length, deadline))
    complete = read_reply(port, b"@SS ", deadline)
    if len(pixels) != size or not isinstance(complete, dict) or complete.get("result") != {"ok": True}:
        raise ValueError("Binary frame did not complete")
    return width, height, depth, palette, pixels


def read_frame(port):
    deadline = time.monotonic() + 35
    reply = read_reply(port, b"@SS ", deadline)
    if isinstance(reply, dict):
        return read_binary_frame(port, reply, deadline)
    header = reply.split()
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


def apply_dataset(port, dataset, wordbook, timeout):
    request = {
        "jsonrpc": "2.0", "id": 1, "method": "dataset.apply",
        "params": {"dataset": {"id": dataset, "wordbook": wordbook}},
    }
    line = json.dumps(request, separators=(",", ":")).encode("ascii")
    if len(line) > 160:
        raise ValueError("Dataset request exceeds the CDC line limit")
    port.write(line + b"\n")
    reply = read_reply(port, b"@KEY ", time.monotonic() + timeout)
    if not isinstance(reply, dict) or reply.get("id") != 1 or reply.get("result") != {"ok": True}:
        raise ValueError("Invalid dataset apply response")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="USB serial port, e.g. COM3 or /dev/ttyACM0")
    parser.add_argument("--info", action="store_true", help="Read CDC command capabilities and the active mode.")
    parser.add_argument("--key", action="append", default=[], help="Send one key. Repeat for a sequence.")
    parser.add_argument("--frame", type=Path, metavar="OUT.bmp", help="Save the frame after sending keys.")
    parser.add_argument("--apply", nargs=2, metavar=("DATASET", "WORDBOOK"), help="Apply a dataset already on SD.")
    parser.add_argument("--apply-timeout", type=int, default=300, help="Seconds to wait for dataset application (default: 300).")
    args = parser.parse_args()
    if not args.info and not args.key and args.frame is None and not args.apply:
        parser.error("Specify --info, --key, --frame, or --apply.")
    if args.apply_timeout <= 0:
        parser.error("--apply-timeout must be positive.")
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
            if args.info:
                port.write(b"/sys.info\n")
                reply = read_reply(port, b"@KEY ", time.monotonic() + 3)
                if not isinstance(reply, dict) or "result" not in reply:
                    raise ValueError("This firmware or mode does not offer /sys.info")
                print(json.dumps(reply["result"], ensure_ascii=False))
            for key in args.key:
                port.write(f"/key {key}\n".encode("ascii"))
                reply = read_reply(port, b"@KEY ", time.monotonic() + 3)
                if isinstance(reply, dict):
                    if reply.get("result") != {"ok": True}:
                        raise ValueError("Invalid key response")
                elif reply != b"@KEY OK":
                    raise ValueError(reply.decode("ascii"))
            if args.apply:
                apply_dataset(port, *args.apply, args.apply_timeout)
                print("Dataset applied")
            if args.frame is not None:
                port.write(b"/ss\n")
                write_bmp(args.frame, *read_frame(port))
    except (OSError, TimeoutError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
