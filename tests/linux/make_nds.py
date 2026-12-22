#!/usr/bin/env python3
"""Packs an ARM9 and an ARM7 program into a .nds file.

The header's logo field stays empty: the core starts the programs directly and
does not check it.
"""
import argparse
import struct


def crc16(data, value=0xFFFF):
    for byte in data:
        value ^= byte
        for _ in range(8):
            value = (value >> 1) ^ 0xA001 if value & 1 else value >> 1
    return value


def align(data, size):
    return data + b"\xff" * (-len(data) % size)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arm9")
    parser.add_argument("arm7")
    parser.add_argument("output")
    parser.add_argument("--title", default="SEEDLESSTEST")
    parser.add_argument("--code", default="SLTE")
    parser.add_argument("--arm9-address", type=lambda v: int(v, 0), default=0x02000000)
    parser.add_argument("--arm7-address", type=lambda v: int(v, 0), default=0x02380000)
    args = parser.parse_args()

    with open(args.arm9, "rb") as file:
        arm9 = align(file.read(), 4)
    with open(args.arm7, "rb") as file:
        arm7 = align(file.read(), 4)

    arm9_offset = 0x200
    body = align(arm9, 0x200)
    arm7_offset = arm9_offset + len(body)
    body += align(arm7, 0x200)
    size = arm9_offset + len(body)
    capacity = 0
    while 0x20000 << capacity < size:
        capacity += 1

    header = bytearray(0x200)
    header[0x00:0x0C] = args.title.encode("ascii")[:12].ljust(12, b"\0")
    header[0x0C:0x10] = args.code.encode("ascii")
    header[0x10:0x12] = b"00"
    header[0x14] = capacity
    struct.pack_into("<4I", header, 0x20, arm9_offset, args.arm9_address, args.arm9_address, len(arm9))
    struct.pack_into("<4I", header, 0x30, arm7_offset, args.arm7_address, args.arm7_address, len(arm7))
    struct.pack_into("<2I", header, 0x60, 0x00586000, 0x001808F8)
    struct.pack_into("<2I", header, 0x80, size, len(header))
    struct.pack_into("<H", header, 0x15C, crc16(header[0xC0:0x15C]))
    struct.pack_into("<H", header, 0x15E, crc16(header[:0x15E]))

    with open(args.output, "wb") as file:
        file.write(align(bytes(header) + body, 0x20000 << capacity))


if __name__ == "__main__":
    main()
