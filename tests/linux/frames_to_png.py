#!/usr/bin/env python3
"""Writes frames of an nds_control_capture() file as one PNG, screens stacked.

  frames_to_png.py capture.bin output.png FRAME [FRAME ...]
"""
import struct
import sys
import zlib

WIDTH, HEIGHT = 256, 192
ROW = WIDTH * 3
RECORD = 12 + ROW * HEIGHT


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def main():
    with open(sys.argv[1], "rb") as file:
        capture = file.read()
    screens = {}
    for offset in range(0, len(capture) - RECORD + 1, RECORD):
        frame, screen, _ = struct.unpack_from("<3I", capture, offset)
        screens[frame, screen] = capture[offset + 12:offset + RECORD]
    frames = [int(value) for value in sys.argv[3:]]
    rows = bytearray()
    for screen in (0, 1):
        for y in range(HEIGHT):
            rows.append(0)
            for frame in frames:
                rows += screens[frame, screen][y * ROW:(y + 1) * ROW]
    header = struct.pack(">2I5B", WIDTH * len(frames), HEIGHT * 2, 8, 2, 0, 0, 0)
    with open(sys.argv[2], "wb") as file:
        file.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
                   + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


if __name__ == "__main__":
    main()
