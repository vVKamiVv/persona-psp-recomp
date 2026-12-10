"""Compare the port with PPSSPP scene by scene: one script runs on both, synced on the game.

    python -I tools/scene_compare.py SCENE.txt [...] [--out build/compare] [--side port|ppsspp|both|none]
        [--ppsspp build/ppsspp_gui/PPSSPPWindows64.exe] [--port 45678]

A scene file starts from saves and lists PERSONA_LIVE entries (docs/running.md, "Scripted runs"):

    save build/save_backup/sebec_1f/ULUS104320009   the run's only saves (ULUS10432SYSI beside it is added)
    start/0.1                                       a press, as in PERSONA_LIVE
    settle 30 20                                    until 30 frames in a row look the same (at most 20 s);
                                                    one-colour and nearly black frames (loads, fades) never count
    ignore 448 0 32 32                              leave a box out of later settles (the HUD's turning moon)
    until 0x08CC6200 0 4 20                         until memory holds a value (at most 20 s)
    shot NAME                                       a picture, plus the state words below
    port: ENTRY / ppsspp: ENTRY                     on one side only (the PSP's own save dialogs differ)

Loading takes a different time in each, so frame numbers drift apart; a script that settles
before each press and picture lands on the same scene in both. After every picture the state
words (party HP and SP, money, the dungeon cell and facing) are read on both sides too, so a
run that went somewhere else shows up as a state difference, not only as a bad score.

The port runs headless with PERSONA_LIVE. PPSSPP is the GUI build set up as in docs/running.md
("Comparing with PPSSPP"); a breakpoint on the game's sceDisplaySetFrameBuf stub stops it at
every flip, where the script is played and pictures are read from VRAM. Its memory stick's
SAVEDATA is replaced for each scene (the first run moves the folder there to SAVEDATA.orig).

Writes OUT/<scene>/{port,ppsspp}/NAME.ppm, OUT/<scene>/NAME_<score>.png (port, PPSSPP and
their difference x4) and OUT/report.txt. --side none only compares what earlier runs left.
Score: the share of pixels within 32/255; mad, the mean absolute difference per channel.
"""
import argparse
import base64
import os
import pathlib
import shutil
import subprocess
import sys
import time

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from compare_frames import load, save_png, score  # noqa: E402
from ppsspp_capture import find_stub, to_rgb  # noqa: E402
from ppsspp_ws import PPSSPP  # noqa: E402
from save_to_ppsspp import convert  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parent.parent
ISO = "Shin Megami Tensei - Persona.iso"
FPS = 59.94
PRESS_S = 0.15
PARTY, MONEY, DUNGEON = 0x08CC51F8, 0x08CC6200, 0x08CCBD5C     # docs/research.md
STATE = [f"peek {PARTY + i * 0x80:#x} 16" for i in range(5)] + [f"peek {MONEY:#x} 4", f"peek *{DUNGEON:#x}+0x24 16"]
BITS = {"select": 0x0001, "start": 0x0008, "up": 0x0010, "right": 0x0020, "down": 0x0040, "left": 0x0080,
        "l": 0x0100, "r": 0x0200, "triangle": 0x1000, "circle": 0x2000, "cross": 0x4000, "square": 0x8000}
WS_NAME = {"l": "ltrigger", "r": "rtrigger"}


def parse_scene(path):
    """-> (save folders, [(side, entry)], shot names). side None runs on both."""
    saves, lines, shots = [], [], []
    for raw in pathlib.Path(path).read_text().splitlines():
        s = raw.split("#", 1)[0].strip()
        if not s:
            continue
        side = None
        for k in ("port", "ppsspp"):
            if s.startswith(k + ":"):
                side, s = k, s[len(k) + 1:].strip()
        if s.startswith("save "):
            saves.append(ROOT / s[5:].strip())
        elif s == "shot" or s.startswith("shot "):
            if side:
                raise SystemExit(f"{path}: a shot runs on both sides")
            shots.append(s[5:].strip() or f"{len(shots):03d}")
            lines += [(None, "shot")] + [(None, e) for e in STATE]
        else:
            lines.append((side, s))
    if not saves:
        raise SystemExit(f"{path}: no save line")
    return saves, lines, shots


def copy_saves(saves, dst, ppsspp=False):
    shutil.rmtree(dst, ignore_errors=True)
    dst.mkdir(parents=True)
    sysi = saves[0].parent / "ULUS10432SYSI"
    for s in saves + ([sysi] if sysi.exists() and sysi not in saves else []):
        if ppsspp:
            convert(str(s), str(dst / s.name))
        else:
            shutil.copytree(s, dst / s.name)


def run_port(saves, lines, shots, out, exe):
    root = out / "port_saves"
    copy_saves(saves, root / "ms" / "PSP" / "SAVEDATA")
    live = out / "port_live.txt"
    live.write_text("".join(e + "\n" for side, e in lines if side in (None, "port")) + "quit\n", newline="\n")
    shots_dir = out / "port_raw"
    shutil.rmtree(shots_dir, ignore_errors=True)
    shots_dir.mkdir()
    env = dict(os.environ, PERSONA_LIVE=str(live), PERSONA_SAVE_ROOT=str(root), PERSONA_LIVE_SHOTS=str(shots_dir))
    with open(out / "port.log", "wb") as log:
        subprocess.run([str(ROOT / exe), "extracted/EBOOT.reloc.prx", "extracted", "3600", ISO],
                       cwd=ROOT, env=env, stdout=log, stderr=log)
    shutil.rmtree(out / "port", ignore_errors=True)
    (out / "port").mkdir()
    for i, name in enumerate(shots):
        src = shots_dir / f"live_{i:03d}.ppm"
        if src.exists():
            src.replace(out / "port" / f"{name}.ppm")
            gpu = shots_dir / f"live_{i:03d}_gpu.ppm"
            if gpu.exists():
                gpu.replace(out / "port" / f"{name}_gpu.ppm")
    shutil.rmtree(shots_dir, ignore_errors=True)
    text =(out / "port.log").read_text(errors="replace")
    peeks = [bytes.fromhex(ln.split(":", 2)[2].replace(" ", "")) for ln in text.splitlines()
             if ln.startswith("persona: peek 0x")]
    return peeks, text.count("persona: live timeout")


class PpssppScript:
    """PERSONA_LIVE's timing, one flip at a time: an entry starts once the ones before it
    are done, presses are released for 0.1 s between, settle and until hold the rest back."""

    def __init__(self, dbg, entries, out):
        self.dbg, self.entries, self.out = dbg, list(entries), out
        self.next_at, self.presses, self.acts, self.holds = 0.0, [], [], {}
        self.wait, self.quit_at, self.shots, self.peeks, self.timeouts, self.down = None, None, 0, [], 0, 0
        self.ignore = (0, 0, 0, 0)

    def mem(self, a, n):
        return base64.b64decode(self.dbg.call("memory.read", address=a, size=n)["base64"])

    def where(self, spec):
        """'0x...' or '*PTR+OFF' -> an address, or None while the pointer is null."""
        if spec.startswith("*"):
            p, o = spec[1:].split("+")
            base = int.from_bytes(self.mem(int(p, 0), 4), "little")
            return base + int(o, 0) if base else None
        return int(spec, 0)

    def frame(self, fb):
        top, stride, fmt = fb
        return self.mem(top & 0x0FFFFFFF, stride * 272 * (4 if fmt == 3 else 2))

    def write(self, a, value, size):
        self.dbg.call("memory.write", address=a, base64=base64.b64encode(value.to_bytes(size, "little")).decode())

    def flip(self, t, fb):
        """One presented frame at game time t; True once the script has quit."""
        while not (self.wait and self.waiting(t, fb)) and self.entries:   # waiting() runs once a frame
            self.schedule(self.entries.pop(0), t)
        while self.acts and t >= self.acts[0][0]:
            self.act(self.acts.pop(0)[1], fb)
        for (spec, size), v in self.holds.items():
            a = self.where(spec)
            if a:
                self.write(a, v, size)
        live = [p for p in self.presses if p[0] <= t < p[0] + p[1]]
        want = live[-1][2] if live else 0
        if want != self.down:
            self.dbg.call("input.buttons.send", buttons={WS_NAME.get(n, n): bool(want & b)
                                                         for n, b in BITS.items() if (want | self.down) & b})
            self.down = want
        return self.quit_at is not None and t >= self.quit_at

    def schedule(self, e, t):
        at = self.next_at if self.next_at > t else t + 1 / FPS     # as live_poll: not max()
        w = e.split()
        if w[0] == "ignore":
            if len(w) in (1, 5):                                     # live_poll skips other counts
                self.ignore = tuple(int(v) for v in w[1:5]) or (0, 0, 0, 0)
        elif w[0] == "settle":
            n, most = int(w[1]) if len(w) > 1 else 30, float(w[2]) if len(w) > 2 else 30
            self.wait = dict(need=n if n > 0 else 30, run=0, hash=None, frm=at,
                             give_up=at + (most if most > 0 else 30))
        elif w[0] == "until":
            size, most = int(w[3]) if len(w) > 3 else 4, float(w[4]) if len(w) > 4 else 30
            if size in (1, 2, 4):                                    # live_poll skips other sizes
                self.wait = dict(need=0, addr=int(w[1], 0), val=int(w[2], 0) & (1 << 8 * size) - 1, size=size,
                                 frm=at, give_up=at + (most if most > 0 else 30))
        elif w[0] == "wait":
            self.next_at = at + float(w[1])
        elif w[0] == "quit":
            self.quit_at = at
        elif w[0] in ("shot", "peek", "poke", "hold", "unhold"):
            self.acts.append((at, e))
        else:
            name, _, hold = e.partition("/")
            if not all(n in BITS for n in name.split("+")):
                print(f"  ppsspp: ignored {e!r}", flush=True)           # as live_poll logs it and goes on
                return
            v = float(hold) if hold else PRESS_S
            bits = 0
            for n in name.split("+"):
                bits |= BITS[n]
            self.presses.append((at, v, bits))
            self.next_at = max(self.next_at, at + v + 0.1)

    def waiting(self, t, fb):
        """Whether the settle or until in self.wait still holds the script back."""
        w = self.wait
        if t < w["frm"] or self.acts:
            return True
        if w["need"]:
            img = np.frombuffer(to_rgb(self.frame(fb), fb[1], fb[2]), np.uint8).reshape(272, 480, 3)  # no alpha
            x, y, iw, ih = self.ignore
            keep = np.ones((272, 480), bool)
            keep[max(y, 0):max(y + ih, 0), max(x, 0):max(x + iw, 0)] = False   # negative must not wrap
            rgb = img[keep]
            h = hash(rgb.tobytes())
            plain = rgb.max() <= 16 or bool((rgb == rgb[0]).all())   # nearly black or one colour: a load or a fade
            w["run"] = 0 if plain else w["run"] + 1 if h == w["hash"] else 1
            w["hash"] = h
            met = w["run"] >= w["need"]
        else:
            met = int.from_bytes(self.mem(w["addr"], w["size"]), "little") == w["val"]
        if not met and t < w["give_up"]:
            return True
        self.wait = None
        self.timeouts += not met
        self.next_at = t
        return False

    def act(self, e, fb):
        w = e.split()
        if w[0] == "shot":
            with open(self.out / f"{self.shots:03d}.ppm", "wb") as f:
                f.write(b"P6\n480 272\n255\n" + to_rgb(self.frame(fb), fb[1], fb[2]))
            self.shots += 1
        elif w[0] == "peek":
            a = self.where(w[1])
            self.peeks.append(self.mem(a, int(w[2], 0) if len(w) > 2 else 16) if a else b"")
        elif w[0] == "hold":
            self.holds[(w[1], int(w[3]) if len(w) > 3 else 4)] = int(w[2], 0)
        elif w[0] == "poke":
            a = self.where(w[1])
            if a:
                self.write(a, int(w[2], 0), int(w[3]) if len(w) > 3 else 4)
        elif w[0] == "unhold":
            for k in [k for k in self.holds if k[0] == w[1]]:
                del self.holds[k]


def run_ppsspp(saves, lines, shots, out, exe, port):
    exe = ROOT / exe                                   # like --exe and --out: from the repo root
    sd = exe.parent / "memstick" / "PSP" / "SAVEDATA"
    if sd.exists() and not sd.with_name("SAVEDATA.orig").exists():
        sd.rename(sd.with_name("SAVEDATA.orig"))
    copy_saves(saves, sd, ppsspp=True)
    raw = out / "ppsspp_raw"
    shutil.rmtree(raw, ignore_errors=True)
    raw.mkdir()
    si = subprocess.STARTUPINFO()
    si.dwFlags = subprocess.STARTF_USESHOWWINDOW
    si.wShowWindow = 7                                 # SW_SHOWMINNOACTIVE
    proc = subprocess.Popen([str(exe), str(ROOT / ISO)], startupinfo=si,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for _ in range(300):
            try:
                dbg = PPSSPP(port)
                break
            except OSError:
                time.sleep(0.1)
        else:
            raise SystemExit("PPSSPP's debugger did not come up")
        for _ in range(600):
            if dbg.call("game.status").get("game"):
                break
            time.sleep(0.1)
        else:
            raise SystemExit("PPSSPP did not start the game")
        dbg.send("cpu.stepping")
        dbg.wait("cpu.stepping")
        _, stub = find_stub(dbg)
        dbg.call("cpu.breakpoint.add", address=stub, enabled=True)
        script = PpssppScript(dbg, [e for side, e in lines if side in (None, "ppsspp")] + ["quit"], raw)
        flips, t0 = 0, time.time()
        while flips < 3600 * FPS:
            dbg.send("cpu.resume")
            if dbg.wait("cpu.stepping").get("pc") != stub:
                continue
            top = dbg.call("cpu.getReg", name="a0")["uintValue"]
            if not top:
                continue
            flips += 1
            fb = (top, dbg.call("cpu.getReg", name="a1")["uintValue"] or 512,
                  dbg.call("cpu.getReg", name="a2")["uintValue"])
            if script.flip(flips / FPS, fb):
                break
            if flips % 3600 == 0:
                print(f"  ppsspp frame {flips} ({time.time() - t0:.0f} s wall)", flush=True)
    finally:
        proc.kill()
    shutil.rmtree(out / "ppsspp", ignore_errors=True)
    (out / "ppsspp").mkdir()
    for i, name in enumerate(shots):
        src = raw / f"{i:03d}.ppm"
        if src.exists():
            src.replace(out / "ppsspp" / f"{name}.ppm")
    shutil.rmtree(raw, ignore_errors=True)
    return script.peeks, script.timeouts


def state_text(peeks):
    """The state words read after one picture, as text."""
    if len(peeks) < len(STATE):
        return "missing"
    u32 = lambda b, o: int.from_bytes(b[o:o + 4], "little")
    party = " ".join(f"{u32(p, 0)}/{u32(p, 4)}:{u32(p, 8)}/{u32(p, 12)}" for p in peeks[:5])
    d = peeks[6]       # from +0x24: area u16, x at +0x2A, y at +0x2C, facing at +0x30
    where = f"area {d[0] | d[1] << 8} x {d[6]} y {d[8]} facing {'NESW'[d[12] & 3]}" if len(d) >= 13 else "no dungeon"
    return f"HP/max:SP/max {party}; money {u32(peeks[5], 0)}; {where}"


def compare(name, shots, peeks, out):
    rows = []
    for i, shot in enumerate(shots):
        a, b = out / "port" / f"{shot}.ppm", out / "ppsspp" / f"{shot}.ppm"
        sa, sb = (state_text(peeks[k][i * len(STATE):(i + 1) * len(STATE)]) for k in ("port", "ppsspp"))
        if not (a.exists() and b.exists()):
            rows.append(f"{name} {shot}: no picture from {'the port' if not a.exists() else 'PPSSPP'}")
            continue
        pa, pb = load(a), load(b)
        s = score(pa, pb)
        ad = np.abs(pa.astype(np.int16) - pb)
        diff = np.minimum(ad * 4, 255).astype(np.uint8)
        save_png(out / f"{shot}_{s:.3f}.png", np.concatenate([pa, pb, diff], axis=1))
        mad = float(ad.mean())
        rows.append(f"{name} {shot}: {s:.4f} mad {mad:.2f}" + ("" if sa == sb else
                                                 f"\n    state differs:\n      port   {sa}\n      ppsspp {sb}"))
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("scenes", nargs="+")
    ap.add_argument("--out", default="build/compare")
    ap.add_argument("--side", default="both", choices=("both", "port", "ppsspp", "none"))
    ap.add_argument("--exe", default="build/game/Release/persona.exe")
    ap.add_argument("--ppsspp", default="build/ppsspp_gui/PPSSPPWindows64.exe")
    ap.add_argument("--port", type=int, default=45678)
    a = ap.parse_args()
    report = []
    for scene in a.scenes:
        name = pathlib.Path(scene).stem
        out = ROOT / a.out / name
        out.mkdir(parents=True, exist_ok=True)
        for f in out.glob("*.png"):                   # pairs scored by an earlier run
            f.unlink()
        saves, lines, shots = parse_scene(scene)
        peeks = {}
        for side in ("port", "ppsspp"):
            cache = out / f"{side}_peeks.txt"
            if a.side in (side, "both"):
                print(f"{name}: {side}", flush=True)
                p, timeouts = (run_port(saves, lines, shots, out, a.exe) if side == "port" else
                               run_ppsspp(saves, lines, shots, out, a.ppsspp, a.port))
                cache.write_text("".join(x.hex() + "\n" for x in p) + f"timeouts {timeouts}\n")
            text = cache.read_text().splitlines() if cache.exists() else ["timeouts 0"]
            peeks[side] = [bytes.fromhex(x) for x in text[:-1]]
            if text[-1] != "timeouts 0":
                report.append(f"{name}: {side} {text[-1]} (a settle or until gave up)")
        report += compare(name, shots, peeks, out)
    (ROOT / a.out / "report.txt").write_text("\n".join(report) + "\n")
    print("\n".join(report))


if __name__ == "__main__":
    main()
