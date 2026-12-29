#!/usr/bin/env python3
"""Talk to a Synthputer over USB.

Needs pyserial, which ships with PlatformIO:
    ~/.platformio/penv/bin/python tools/synthputer.py midi [loop.mid]
    ... status
    ... screenshot [screen.png]
    ... keys "2 " (press keys remotely; ^x is fn+x, +x is shift+x)
"""

import argparse
import struct
import sys
import time
import zlib

import serial

WIDTH, HEIGHT = 240, 135


def read_line(port, tag, timeout=8):
    deadline = time.time() + timeout
    while time.time() < deadline:
        line = port.readline().decode("ascii", "replace").strip()
        if line.startswith(tag + " "):
            return line[len(tag) + 1:]
    sys.exit(f"No reply from the device (waiting for {tag}). Is Synthputer running?")


def save_png(path, rgb565):
    rows = bytearray()
    for y in range(HEIGHT):
        rows.append(0)  # PNG filter: none
        for x in range(WIDTH):
            (pixel,) = struct.unpack_from(">H", rgb565, (y * WIDTH + x) * 2)
            rows += bytes(((pixel >> 11) * 255 // 31, ((pixel >> 5) & 63) * 255 // 63, (pixel & 31) * 255 // 31))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", WIDTH, HEIGHT, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(rows))))
        f.write(chunk(b"IEND", b""))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=["midi", "status", "screenshot", "keys"])
    parser.add_argument("argument", nargs="?")
    parser.add_argument("--port", default="/dev/ttyACM0")
    args = parser.parse_args()

    with serial.Serial(args.port, 115200, timeout=1) as port:
        port.reset_input_buffer()
        if args.command == "midi":
            path = args.argument or time.strftime("synthputer-%Y%m%d-%H%M%S.mid")
            port.write(b"e")
            with open(path, "wb") as f:
                f.write(bytes.fromhex(read_line(port, "MIDI")))
            print(f"Saved {path}")
        elif args.command == "status":
            port.write(b"s")
            print(read_line(port, "STATUS"))
        elif args.command == "screenshot":
            path = args.argument or "screen.png"
            port.write(b"f")
            save_png(path, bytes.fromhex(read_line(port, "SCREEN")))
            print(f"Saved {path}")
        else:
            prefix = b"k"
            for key in args.argument or "":
                if key in "^+":
                    prefix = b"K" if key == "^" else b"A"
                    continue
                port.write(prefix + key.encode("ascii"))
                prefix = b"k"
                time.sleep(0.05)


if __name__ == "__main__":
    main()
