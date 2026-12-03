"""Convert screen captures (binary PPM, as psp_display_capture writes them) to PNG.

usage: python -I tools/ppm2png.py build/shot_00.ppm [more.ppm ...]   -> writes .png next to each
"""
import pathlib, struct, sys, zlib

def ppm_to_png(path):
    data = pathlib.Path(path).read_bytes()
    magic, dims, maxval, pixels = data.split(b'\n', 3)
    assert magic == b'P6' and maxval == b'255', f'{path}: not an 8-bit binary PPM'
    w, h = map(int, dims.split())
    raw = b''.join(b'\x00' + pixels[y * w * 3:(y + 1) * w * 3] for y in range(h))
    chunk = lambda t, b: struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b))
    png = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
           + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))
    out = pathlib.Path(path).with_suffix('.png')
    out.write_bytes(png)
    return out

for p in sys.argv[1:]:
    print(ppm_to_png(p))
