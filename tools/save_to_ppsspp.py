"""Copy the port's save folders into a PPSSPP memory stick, readable there.

    python -I tools/save_to_ppsspp.py extracted/ms/PSP/SAVEDATA build/ppsspp_gui/memstick/PSP/SAVEDATA [ULUS10432CNTI ...]

The port keeps plain files plus PARAM.BIN (the game's sfoParam: title[0x80],
savedataTitle[0x80], detail[0x400], parental level). PPSSPP wants a PARAM.SFO;
one without SAVEDATA_PARAMS reads as unencrypted (SavedataParam::GetSaveCryptMode
returns 0), so the data files are copied as they are. PERSONA_IMPORT_PPSSPP does the
other direction, PPSSPP's encrypted saves into the port (src/ppsspp_save.c).
"""
import os
import shutil
import struct
import sys


def cstr(b):
    return b.split(b"\0", 1)[0]


def build_sfo(entries):
    """entries: (key, value) with str/bytes value (UTF-8 string) or int (int32), any order."""
    entries = sorted(entries)
    keys = b""
    data = b""
    index = b""
    for key, value in entries:
        if isinstance(value, int):
            fmt, raw, max_len = 0x0404, struct.pack("<I", value), 4
        else:
            raw = (value if isinstance(value, bytes) else value.encode()) + b"\0"
            fmt, max_len = 0x0204, {"SAVEDATA_DETAIL": 1024, "SAVEDATA_DIRECTORY": 64,
                                     "SAVEDATA_TITLE": 128, "TITLE": 128}.get(key, 4)
            raw = raw[:max_len]
        index += struct.pack("<HHIII", len(keys), fmt, len(raw), max_len, len(data))
        keys += key.encode() + b"\0"
        data += raw.ljust(max_len, b"\0")
    keys = keys.ljust((len(keys) + 3) & ~3, b"\0")
    key_start = 20 + len(index)
    data_start = key_start + len(keys)
    return struct.pack("<4sIIII", b"\0PSF", 0x0101, key_start, data_start, len(entries)) + index + keys + data


def convert(src, dst):
    param = open(os.path.join(src, "PARAM.BIN"), "rb").read()
    os.makedirs(dst, exist_ok=True)
    for name in os.listdir(src):
        if name != "PARAM.BIN":
            shutil.copy2(os.path.join(src, name), os.path.join(dst, name))
    sfo = build_sfo([
        ("CATEGORY", "MS"),
        ("PARENTAL_LEVEL", param[0x500] if len(param) > 0x500 else 1),
        ("SAVEDATA_DETAIL", cstr(param[0x100:0x500])),
        ("SAVEDATA_DIRECTORY", os.path.basename(os.path.normpath(dst))),
        ("SAVEDATA_TITLE", cstr(param[0x80:0x100])),
        ("TITLE", cstr(param[0:0x80])),
    ])
    with open(os.path.join(dst, "PARAM.SFO"), "wb") as f:
        f.write(sfo)


def main():
    src_root, dst_root, *names = sys.argv[1:]
    names = names or sorted(n for n in os.listdir(src_root)
                            if os.path.isfile(os.path.join(src_root, n, "PARAM.BIN")))
    for n in names:
        convert(os.path.join(src_root, n), os.path.join(dst_root, n))
        print(n)


if __name__ == "__main__":
    main()
