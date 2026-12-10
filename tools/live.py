"""Steer a game through PERSONA_LIVE, headless or in a window with --seconds 0 (see docs/running.md, "Scripted runs").

usage: python -I tools/live.py start [--save DIR] [--exe EXE] [--seconds N] [--replay FILE]
       python -I tools/live.py send ENTRY [ENTRY ...]     e.g. send "cross" "wait 1.5" "shot"
       python -I tools/live.py walk FACING MOVES          e.g. walk E NNWWS  (first-person dungeons)
       python -I tools/live.py state                      party HP/SP, money, dungeon cell and facing
       python -I tools/live.py map                        the dungeon floor, the party and explored cells
       python -I tools/live.py heal                       fill the party's HP and SP (field only)
       python -I tools/live.py noencounters               no random battles (city map and dungeons)
       python -I tools/live.py encounters                 random battles again
       python -I tools/live.py replay LOG OUT             turn a run's log into a file `start --replay` runs

start runs the game until it quits (run it in the background). Its saves live in build/live_saves,
copied from DIR (a folder of save folders, e.g. build/save_backup/police_out), so a run never touches
extracted/ms. The previous run's log is kept as build/live_prev.log.
send appends entries to build/live.txt, waits for each "shot" (printing the PNG path) and "peek"
(printing the bytes), and prints anything the game ignored.
"""
import os, pathlib, shutil, subprocess, sys, time

ROOT = pathlib.Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
LIVE, LOG, PREV = BUILD / "live.txt", BUILD / "live.log", BUILD / "live_prev.log"
ISO = "Shin Megami Tensei - Persona.iso"


def start(args):
    opt = dict(zip(args[::2], args[1::2]))
    exe = opt.get("--exe", "build/game/Release/persona.exe")
    try:                                            # first: a running game holds the log open
        if LOG.exists():
            LOG.replace(PREV)
    except PermissionError:
        sys.exit("a game is still running (build/live.log is open); quit it first")
    saves = BUILD / "live_saves" / "ms" / "PSP" / "SAVEDATA"
    shutil.rmtree(BUILD / "live_saves", ignore_errors=True)
    saves.mkdir(parents=True)
    if "--save" in opt:
        shutil.copytree(ROOT / opt["--save"], saves, dirs_exist_ok=True)
    for f in BUILD.glob("live_[0-9]*.p[pn][mg]"):
        f.unlink()
    LIVE.write_bytes(pathlib.Path(opt["--replay"]).read_bytes() if "--replay" in opt else b"")
    env = dict(os.environ, PERSONA_LIVE=str(LIVE), PERSONA_SAVE_ROOT=str(BUILD / "live_saves"))
    with open(LOG, "wb") as log:
        r = subprocess.run([str(ROOT / exe), "extracted/EBOOT.reloc.prx", "extracted",
                            opt.get("--seconds", "14400"), ISO], cwd=ROOT, env=env, stdout=log, stderr=log)
    print(LOG.read_text(errors="replace").splitlines()[-1] if LOG.stat().st_size else "", "exit", r.returncode)


def send(entries, quiet=False):
    deadline = time.time() + 30
    while not LOG.exists():                         # the game opens build/live.txt after start empties it
        if time.time() > deadline:
            sys.exit("no game running (build/live.log missing)")
        time.sleep(0.2)
    seen = LOG.stat().st_size
    with open(LIVE, "a", newline="\n") as f:
        f.write("".join(e + "\n" for e in entries))
    bare = [e.split(" ", 1)[1] if e.startswith("@") and " " in e else e for e in entries]   # without "@<at> "
    want_shots = bare.count("shot")
    want_peeks = sum(e.startswith("peek ") for e in bare)
    shots, peeks, other = [], [], []
    deadline = time.time() + 600
    while (len(shots) < want_shots or len(peeks) < want_peeks) and time.time() < deadline:
        time.sleep(0.3)
        with open(LOG, "rb") as f:
            f.seek(seen)
            new = f.read()
        cut = new.rfind(b"\n") + 1                  # whole lines only
        seen += cut
        for line in new[:cut].decode(errors="replace").splitlines():
            if line.startswith("persona: live shot "):
                shots.append(line.split()[3])
            elif line.startswith("persona: peek "):
                peeks.append(line[len("persona: peek "):])
            elif "ignored" in line or "not mapped" in line or "cannot write" in line:
                other.append(line)
                want_peeks -= '"peek ' in line      # an ignored peek never prints its bytes
    time.sleep(0.2)                                 # let the last capture finish writing
    for s in shots:
        subprocess.run([sys.executable, "-I", str(ROOT / "tools/ppm2png.py"), str(ROOT / s)], stdout=subprocess.DEVNULL)
        print(s[:-4] + ".png")
    for p in other if quiet else peeks + other:
        print(p)
    if len(shots) < want_shots or len(peeks) < want_peeks:
        print("timed out; last log lines:\n" + "\n".join(LOG.read_text(errors="replace").splitlines()[-5:]))
    return peeks


def walk(facing, moves):
    """One cell per letter (N, E, S, W): turn as needed, step, wait; a shot at the end."""
    d = "NESW"
    face, out = d.index(facing), []
    for m in moves:
        turn = (d.index(m) - face) % 4
        out += {0: [], 1: ["right/0.09", "wait 1.5"], 2: ["right/0.09", "wait 1.5"] * 2, 3: ["left/0.09", "wait 1.5"]}[turn]
        face = d.index(m)
        out += ["up/0.3", "wait 1.3"]
    send(out + ["shot"])
    print("facing", d[face])


# Party records in the field, one 0x80 bytes each from PARTY: HP, max HP, SP, max SP as u32
# (found from public CWCheat codes, checked against the screen). MONEY is a u32.
PARTY, MONEY, BATTLE = 0x08CC51F8, 0x08CC6200, 0x08D03DC8  # BATTLE: the same four, 0x118 bytes per slot
u32 = lambda b, o: int.from_bytes(b[o:o + 4], "little")


def party():
    peeks = send([f"peek {PARTY:#x} 256", f"peek {PARTY + 256:#x} 256", f"peek {PARTY + 512:#x} 128",
                  f"peek {MONEY:#x} 4"], quiet=True)
    raw = b"".join(bytes.fromhex(p.split(":", 1)[1]) for p in peeks[:3])
    return [[u32(raw, i * 0x80 + o) for o in (0, 4, 8, 12)] for i in range(5)], u32(bytes.fromhex(peeks[3].split(":", 1)[1]), 0)


def state():
    members, money = party()
    for i, (hp, mhp, sp, msp) in enumerate(members):
        print(f"member {i}: HP {hp}/{mhp}  SP {sp}/{msp}")
    print("money", money)
    # Battle records: party slots 0-4, then enemies; zero until the first battle after a load.
    raw = b"".join(bytes.fromhex(p.split(":", 1)[1]) for p in
                   send([f"peek {BATTLE + i * 0x118:#x} 16" for i in range(10)] + [f"peek {DUNGEON:#x} 4"], quiet=True))
    rec = [[u32(raw, i * 16 + o) for o in (0, 4, 8, 12)] for i in range(10)]
    if any(r[1] for r in rec):
        print("battle (last loaded):", "  ".join(f"{'P' if i < 5 else 'E'}{i} {r[0]}/{r[1]}" for i, r in enumerate(rec) if r[1]))
    d = u32(raw, 160)
    if not d:
        print("no dungeon loaded (city map, a town or a menu)")
        return
    # The dungeon struct: +0x24 area (u16), +0x2A x and +0x2C y (cells), +0x30 facing.
    s = bytes.fromhex(send([f"peek {d:#x} 64"], quiet=True)[0].split(":", 1)[1])
    print(f"dungeon area {s[0x24] | s[0x25] << 8}: x {s[0x2a]} y {s[0x2c]} facing {'NESW'[s[0x30] & 3]}"
          f"  steps to next battle roll {s[0x38]}")


def mem(addr, n):
    """n bytes of guest memory, in 256-byte peeks."""
    peeks = send([f"peek {a:#x} {min(256, addr + n - a)}" for a in range(addr, addr + n, 256)], quiet=True)
    return b"".join(bytes.fromhex(p.split(":", 1)[1]) for p in peeks)


# The dungeon floor (read by the movement code at 0x08856724): GRID points to 24x24 u16 tile ids,
# row by row; TILES points to 12-byte tile records, whose u16 at +10 holds flags (0x8000 = wall,
# 0x4000 = switch, 0x800 = stairs, 0x400 = door). Explored cells (0x0884C3DC marks them) are bits
# in VISITED, 72 bytes per floor, 3 per row, high bit first; the floor's index is the byte at
# FLOOR_BASE + struct u16 +0x46, plus struct u16 +0x48.
GRID, TILES, VISITED, FLOOR_BASE = 0x08CD46CC, 0x08CD560C, 0x08CC689C, 0x08A92AD4


def dungeon_map():
    ptr = mem(DUNGEON, 4)
    if not u32(ptr, 0):
        sys.exit("no dungeon loaded (city map, a town or a menu)")
    s = mem(u32(ptr, 0), 0x4A)
    grid, tiles = u32(mem(GRID, 4), 0), u32(mem(TILES, 4), 0)
    raw = mem(grid, 24 * 24 * 2)
    ids = [raw[i] | raw[i + 1] << 8 for i in range(0, len(raw), 2)]
    rec = mem(tiles, (max(ids) + 1) * 12)
    floor = mem(FLOOR_BASE + (s[0x46] | s[0x47] << 8), 1)[0] + (s[0x48] | s[0x49] << 8)
    seen = mem(VISITED + floor * 72, 72)
    px, py, face = s[0x2A], s[0x2C], s[0x30] & 3
    rows = [r for r in range(24) if any(ids[r * 24:(r + 1) * 24])]
    cols = [c for c in range(24) if any(ids[r * 24 + c] for r in range(24))]
    print("    " + "".join(str(c % 10) for c in range(max(cols) + 1)))
    for y in range(max(rows) + 1):
        line = ""
        for x in range(max(cols) + 1):
            v = ids[y * 24 + x]
            f = rec[v * 12 + 10] | rec[v * 12 + 11] << 8
            if (x, y) == (px, py): ch = "^>v<"[face]
            elif not v: ch = " "
            elif f & 0x8000: ch = "#"
            elif f & 0x4000: ch = "s"
            elif f & 0x800: ch = "S"
            elif f & 0x400: ch = "+"
            else: ch = "." if seen[y * 3 + x // 8] & 0x80 >> (x & 7) else ","
            line += ch
        print(f"{y:3} {line}")
    print(f"floor {floor}, party at x {px} y {py}; # wall, . explored, , not yet, s switch, S stairs, + door")


def heal():
    """Set every party member's HP and SP to their maximum (a test shortcut, not a game feature)."""
    members, _ = party()
    send([f"poke {PARTY + i * 0x80 + o:#x} {m[k + 1]}" for i, m in enumerate(members) if m[1] for k, o in ((0, 0), (2, 8))], quiet=True)
    state()


# Random battles. On the city map, distance walked adds up in a float, and every STEP_LEN
# (a constant 30.0 that only that code reads) rolls for a battle; held at 1e30 it never does.
# In first-person dungeons, the byte at +0x38 of the struct DUNGEON points to counts steps
# down to a roll at 0; held at 9 it never gets there. DUNGEON is null elsewhere.
STEP_LEN, DUNGEON = 0x08A5DBF8, 0x08CCBD5C
NO_ENCOUNTERS = [f"hold {STEP_LEN:#x} 0x7149f2ca", f"hold *{DUNGEON:#x}+0x38 9 1"]


def replay(log, out):
    """'persona: live <at>:<entry>' lines -> '@<at> <entry>', in time order."""
    rows = []
    for line in pathlib.Path(log).read_text(errors="replace").splitlines():
        if line.startswith("persona: live ") and line[14:15].isdigit():
            at, entry = line[14:].split(":", 1)
            rows.append((float(at), entry))
    rows.sort(key=lambda r: r[0])                   # stable: same-time entries keep their order
    pathlib.Path(out).write_text("".join(f"@{a!r} {e}\n" for a, e in rows) + "shot\n", newline="\n")
    print(len(rows), "entries ->", out)


if __name__ == "__main__":
    cmd, rest = sys.argv[1] if len(sys.argv) > 1 else "", sys.argv[2:]
    if cmd == "start": start(rest)
    elif cmd == "send": send(rest)
    elif cmd == "walk": walk(*rest)
    elif cmd == "state": state()
    elif cmd == "map": dungeon_map()
    elif cmd == "heal": heal()
    elif cmd == "noencounters": send(NO_ENCOUNTERS)
    elif cmd == "encounters": send([f"unhold {STEP_LEN:#x}", f"unhold *{DUNGEON:#x}+0x38"])
    elif cmd == "replay": replay(*rest)
    else: sys.exit(__doc__)
