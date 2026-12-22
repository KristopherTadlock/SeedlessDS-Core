#!/usr/bin/env python3
"""Damaged game files have to be refused, not end the program.

    damaged_games.py LOAD_GAME SMOKE_NDS ROOT FOLDER
"""
import os
import struct
import subprocess
import sys
import zipfile

AUTO_TRIM = 1 << 36
PAGE = 4096
LOCAL, CENTRAL, END = b"PK\3\4", b"PK\1\2", b"PK\5\6"


def header(rom, **values):
    """The ROM with other values in its header."""
    places = {"arm9_offset": 0x20, "arm9_address": 0x28, "arm9_size": 0x2C,
              "arm7_offset": 0x30, "arm7_address": 0x38, "arm7_size": 0x3C, "used": 0x80}
    rom = bytearray(rom)
    for name, value in values.items():
        struct.pack_into("<I", rom, places[name], value)
    return bytes(rom)


def pack(path, rom, method=zipfile.ZIP_DEFLATED):
    with zipfile.ZipFile(path, "w", method) as archive:
        archive.writestr("game.nds", rom)


def zip_without_room():
    """The entry's local header is the last four bytes of the file, which is as
    long as the pages it is mapped in."""
    name = b"game.nds"
    size = PAGE
    start = LOCAL + bytes(26)
    entry = struct.pack("<4s6H3I5H2I", CENTRAL, 20, 20, 0, 0, 0, 0, 0, 1000, 1000, len(name), 0, 0, 0, 0, 0, size - 4)
    directory = entry + name
    comment = size - len(start) - len(directory) - 22
    end = struct.pack("<4s4H2IH", END, 0, 0, 1, 1, len(directory), len(start), comment)
    data = start + directory + end + bytes(comment - 4) + LOCAL
    assert len(data) == size
    return data


def main():
    program, rom_path, root, folder = sys.argv[1:5]
    with open(rom_path, "rb") as file:
        rom = file.read()
    os.makedirs(folder, exist_ok=True)
    arm7_end = struct.unpack_from("<I", rom, 0x30)[0] + struct.unpack_from("<I", rom, 0x3C)[0]

    files = {
        # what has to go on working
        "whole.nds": (rom, 0, "loaded"),
        "trimmed.nds": (rom, AUTO_TRIM, "loaded"),
        "whole.zip": (rom, 0, "loaded"),
        "trimmed.zip": (rom, AUTO_TRIM, "loaded"),
        # programs with no place in memory
        "behind-memory.nds": (header(rom, arm7_address=0x0FFF0000, arm7_offset=0, arm7_size=0x20000), 0, "refused"),
        "behind-memory-9.nds": (header(rom, arm9_address=0x0FFFF000, arm9_offset=0, arm9_size=0x2000), 0, "refused"),
        "registers.nds": (header(rom, arm9_address=0x04000000, arm9_size=6), 0, "refused"),
        "into-registers.nds": (header(rom, arm7_address=0x03FFF000, arm7_offset=0, arm7_size=0x2000), 0, "refused"),
        # programs that are not in the file
        "cut.nds": (rom[:0x1000], 0, "refused"),
        "header-only.nds": (rom[:0x200], 0, "refused"),
        "cut-by-trimming.nds": (header(rom, used=0x1000, arm7_offset=0x4000), AUTO_TRIM, "refused"),
        "cut-by-trimming.zip": (header(rom, used=0x1000, arm7_offset=0x4000), AUTO_TRIM, "refused"),
        "trimmed-to-nothing.zip": (header(rom, used=0x10), AUTO_TRIM, "refused"),
        # in memory a file ends with its last byte
        "cut-a-little.zip": (rom[:arm7_end - 100], 0, "refused"),
        "tiny.zip": (rom[:0x40], 0, "refused"),
        "tiny-trimmed.zip": (rom[:0x40], AUTO_TRIM, "refused"),
        # no zip at all
        "no-room.zip": (None, 0, "refused"),
    }
    assert len(rom) >= 0x20000, len(rom)
    failed = 0
    for name, (data, bits, want) in files.items():
        path = os.path.join(folder, name)
        if data is None:
            data = zip_without_room()
        elif name.endswith(".zip"):
            pack(path, data)
            data = None
        if data is not None:
            with open(path, "wb") as file:
                file.write(data)
        done = subprocess.run([program, path, root, str(bits)], capture_output=True, text=True, timeout=120, check=False)
        got = done.stdout.strip() if done.returncode == 0 else f"exit status {done.returncode}"
        good = got == want
        print(f"{'ok      ' if good else 'FAILED  '}{name}: {got}", flush=True)
        if not good:
            failed += 1
            print(done.stdout + done.stderr)
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
