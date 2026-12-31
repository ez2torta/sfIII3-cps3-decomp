#!/usr/bin/env python3
"""perfread.py <video> [from [seconds]] : the bar code of a PERF=1 disc, read from every frame of a recording (needs ffmpeg)

Finds where the code is by its first row (40 cells, one yes one no), then prints a line for each picture that the console showed.
"""
import subprocess, sys
video, start, length = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else "0", sys.argv[3] if len(sys.argv) > 3 else "100000"
info = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v", "-show_entries", "stream=width,height", "-of", "csv=p=0", video], capture_output=True, text=True).stdout
W, H = map(int, info.strip().split(",")[:2])
p = subprocess.Popen(["ffmpeg", "-v", "error", "-ss", start, "-t", length, "-i", video, "-f", "rawvideo", "-pix_fmt", "gray", "-"], stdout=subprocess.PIPE)


def find(f):
    for y in range(H - 1, H // 2, -2):
        row = f[y * W:(y + 1) * W]
        edges = [x for x in range(1, W) if (row[x] > 128) != (row[x - 1] > 128)]
        for i in range(len(edges) - 38):
            d = (edges[i + 38] - edges[i]) / 38
            if d > 4 and all(abs(edges[i + k] - edges[i] - k * d) < d / 3 + 1 for k in range(39)) and row[edges[i] - 1] > 128:
                top = y
                while top > y + 1 - H // 60 and f[(top - 1) * W + int(edges[i] - d / 2)] > 128 and f[(top - 1) * W + int(edges[i] + d / 2)] < 128:
                    top -= 1
                return edges[i] - d, top, d
    return None


place, n, was = None, 0, None
print("t frame late time page | page# prep draw game gpu tiles wait start blank/pads phase")          # up to disc 58 that column was the quads / 16
while True:
    f = p.stdout.read(W * H)
    if len(f) < W * H:
        break
    n += 1
    if place is None:
        if n % 10:
            continue
        place = find(f)
        if place is None:
            continue
        x0, y0, d = place
        rows = H / 60           # cells are 8 of the 480 lines; the width may be stretched by the recorder
        print(f"# code at {x0:.0f},{y0} cell {d:.1f}")
    bit = lambda r, c: f[int(y0 + (r + 0.5) * rows) * W + int(x0 + (c + 0.5) * d)] > 128
    v = [sum(bit(1 + k // 5, k % 5 * 8 + b) << 7 - b for b in range(8)) for k in range(15)]
    x = 0x5A
    for a in v[:14]:
        x ^= a
    if x != v[14]:
        continue
    if v[:2] == was:
        continue
    was = v[:2]
    print(f"{float(start) + n / 60:.2f} {v[0] << 8 | v[1]} {v[2] >> 4} {v[2] & 15} {v[3] >> 4} | {(v[3] & 15) << 8 | v[4]} {v[5] / 10} {v[6] / 10} {v[7] / 50:.2f} {v[8] / 10} {v[9] * 2} {v[10] / 10} {v[11] / 10} {(v[12] >> 4) / 5}/{(v[12] & 15) / 5} G{v[13] >> 4}.{v[13] & 15}")
