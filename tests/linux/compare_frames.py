#!/usr/bin/env python3
"""Compares the last frames of two nds_control_capture() files.

  compare_frames.py A B FRAMES

Both files have to end at the same frame. Exits with 1 when a pixel differs.
"""
import sys

WIDTH, HEIGHT = 256, 192
RECORD = 12 + WIDTH * HEIGHT * 3


def screens(path, frames):
    with open(path, "rb") as file:
        data = file.read()
    count = len(data) // (RECORD * 2)
    if count < frames:
        sys.exit(f"{path} has only {count} frames")
    return [data[start + 12:start + RECORD]
            for start in range((count - frames) * RECORD * 2, count * RECORD * 2, RECORD)]


def main():
    frames = int(sys.argv[3])
    differing = []
    for index, (a, b) in enumerate(zip(screens(sys.argv[1], frames), screens(sys.argv[2], frames))):
        if a != b:
            differing.append((index // 2, index % 2, a, b))
    print(f"{len(differing)} of {frames * 2} screens differ")
    for frame, screen, a, b in differing[:5]:
        pixels = [i for i in range(WIDTH * HEIGHT) if a[i * 3:i * 3 + 3] != b[i * 3:i * 3 + 3]]
        sample = ", ".join(f"({i % WIDTH},{i // WIDTH}) {tuple(a[i * 3:i * 3 + 3])} {tuple(b[i * 3:i * 3 + 3])}"
                           for i in pixels[:6])
        print(f"  frame {frame} screen {screen}: {len(pixels)} pixels, first {sample}")
    sys.exit(bool(differing))


if __name__ == "__main__":
    main()
