"""Score the port's frames against reference frames (e.g. from tools/ppsspp_capture.py).

    python -I tools/compare_frames.py build/frames build/ref [--search 30] [--worst 10] [--pairs build/pairs]

For each port frame fNNNNNN.ppm, the reference frames within +-search of the same
number are tried, and the best match is kept (loading makes the two runs drift).
The score is the share of pixels whose channels are all within 32/255: 1.0 is
identical, menus and still scenes score above 0.99. Prints the worst pairs, and
with --pairs saves each as one PNG: port left, reference right.
"""
import argparse
import pathlib
import zlib
import struct

import numpy as np


def load(p):
    # "P6\n480 272\n255\n" then pixels; split on lines, not whitespace: a pixel can be 0x20.
    magic, dims, mx, px = p.read_bytes().split(b"\n", 3)
    w, h = map(int, dims.split())
    return np.frombuffer(px[:w * h * 3], np.uint8).reshape(h, w, 3)


def score(a, b):
    return float((np.abs(a.astype(np.int16) - b).max(axis=2) <= 32).mean())


def save_png(path, img):
    h, w, _ = img.shape
    raw = b"".join(b"\0" + img[y].tobytes() for y in range(h))
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("ref")
    ap.add_argument("--search", type=int, default=30)
    ap.add_argument("--worst", type=int, default=10)
    ap.add_argument("--pairs")
    a = ap.parse_args()

    ref = {int(p.stem[1:]): p for p in pathlib.Path(a.ref).glob("f*.ppm")}
    cache = {}
    rows = []
    for p in sorted(pathlib.Path(a.port).glob("f*.ppm")):
        n = int(p.stem[1:])
        img = load(p)
        best = None
        for m in range(n - a.search, n + a.search + 1):
            if m in ref:
                if m not in cache:
                    cache[m] = load(ref[m])
                s = score(img, cache[m])
                if best is None or s > best[0] or (s == best[0] and abs(m - n) < abs(best[1] - n)):
                    best = (s, m)
        if best:
            rows.append((best[0], n, best[1]))
    if not rows:
        raise SystemExit("no port frame has a reference frame in range")
    rows.sort()
    print(f"{len(rows)} pairs, mean {sum(r[0] for r in rows) / len(rows):.4f}, worst first:")
    for s, n, m in rows[:a.worst]:
        print(f"  f{n:06d} vs ref f{m:06d} ({m - n:+d}): {s:.4f}")
    if a.pairs:
        out = pathlib.Path(a.pairs)
        out.mkdir(parents=True, exist_ok=True)
        for s, n, m in rows[:a.worst]:
            port = load(pathlib.Path(a.port) / f"f{n:06d}.ppm")
            save_png(out / f"f{n:06d}_{s:.3f}.png", np.concatenate([port, cache[m]], axis=1))


if __name__ == "__main__":
    main()
