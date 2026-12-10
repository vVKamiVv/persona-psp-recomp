"""Run the original game in PPSSPP and capture frames the way persona.exe does.

PPSSPP is the Windows GUI build, set up as in docs/running.md ("Comparing with PPSSPP"):
its ppsspp.ini starts the WebSocket debugger on --port. It runs minimised.

    python -I tools/ppsspp_capture.py build/ppsspp_gui/PPSSPPWindows64.exe "Shin Megami Tensei - Persona.iso"
        --input "35:start,44:cross,50:left/2" --frames 3560-3700 --out build/ref [--every 120]
        [--until 4000] [--port 45678]

Frames are numbered like PERSONA_FRAMES: by calls to sceDisplaySetFrameBuf with a
non-zero address, counted from 1. Inputs use PERSONA_INPUT's syntax, in seconds of
presented frames (frame / 59.94), held 0.15 s unless `/hold` is given, and change
once per frame, at a flip. A breakpoint on the game's SetFrameBuf import stub stops
the CPU at every flip; the frame is then read straight from VRAM.

Frame numbers match the port's only while both have done the same work: loading
takes a different number of frames in each, so compare pictures by content (or
from a shared event), not by number alone.
"""
import argparse
import base64
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ppsspp_ws import PPSSPP  # noqa: E402

FPS = 59.94
BUTTONS = {"select", "start", "up", "right", "down", "left", "triangle", "circle", "cross", "square"}
ALIAS = {"l": "ltrigger", "r": "rtrigger"}


def parse_script(text):
    out = []
    for item in filter(None, (s.strip() for s in (text or "").split(","))):
        at, what = item.split(":", 1)
        name, _, hold = what.partition("/")
        name = ALIAS.get(name, name)
        if name not in BUTTONS and name not in ALIAS.values():
            raise SystemExit(f"unknown button {name!r}")
        out.append((float(at), float(hold) if hold else 0.15, name))
    return sorted(out)


def rng(text):
    if not text:
        return 0, -1
    a, _, b = text.partition("-")
    return int(a), int(b or a)


def to_rgb(raw, stride, fmt):
    """VRAM rows (stride pixels, PSP format) -> 480x272 RGB bytes."""
    rgb = bytearray(480 * 272 * 3)
    o = 0
    for y in range(272):
        if fmt == 3:
            row = raw[y * stride * 4:(y * stride + 480) * 4]
            px = bytearray(row)
            del px[3::4]
            rgb[o:o + 1440] = px
            o += 1440
            continue
        for x in range(480):
            i = (y * stride + x) * 2
            v = raw[i] | raw[i + 1] << 8
            if fmt == 0:     # 565
                r, g, b = v & 31, (v >> 5) & 63, v >> 11
                rgb[o:o + 3] = bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))
            elif fmt == 1:   # 5551
                r, g, b = v & 31, (v >> 5) & 31, (v >> 10) & 31
                rgb[o:o + 3] = bytes((r << 3 | r >> 2, g << 3 | g >> 2, b << 3 | b >> 2))
            else:            # 4444
                rgb[o:o + 3] = bytes(((v & 15) * 17, ((v >> 4) & 15) * 17, ((v >> 8) & 15) * 17))
            o += 3
    return bytes(rgb)


def find_stub(dbg, nid_name="sceDisplaySetFrameBuf"):
    mods = dbg.call("hle.module.list")["modules"]
    game = max((m for m in mods if m.get("isActive")), key=lambda m: m["size"])
    # Import stubs are `jr ra; syscall <name>`: search the module's code for the syscall.
    start, end = game["address"], game["address"] + game["size"]
    step = 0x4000
    # .sceStub.text is at 0x17CE54 in ULUS10432; look there before the whole module.
    for a in [start + 0x17C000] + list(range(start, end, step)):
        lines = dbg.call("memory.disasm", address=a, end=min(a + step, end))["lines"]
        for ln in lines:
            if ln["name"] == "syscall" and nid_name in ln["params"]:
                return game, ln["address"] - 4
    raise SystemExit(f"no {nid_name} stub found in {game['name']}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ppsspp")
    ap.add_argument("iso")
    ap.add_argument("--input", default="")
    ap.add_argument("--frames", default="")
    ap.add_argument("--every", type=int, default=0, help="also save every Nth frame")
    ap.add_argument("--until", type=int, default=0, help="stop after this frame")
    ap.add_argument("--out", default="build/ref")
    ap.add_argument("--port", type=int, default=45678)
    a = ap.parse_args()

    os.makedirs(a.out, exist_ok=True)
    script = parse_script(a.input)
    f_from, f_to = rng(a.frames)
    until = a.until or max(f_to, int((script[-1][0] + 5) * FPS) if script else 0, 600)

    # The GUI build: its ppsspp.ini starts the debugger on a.port (headless PPSSPP never
    # initialises Winsock on Windows, so its --debugger cannot listen). Started minimised.
    si = subprocess.STARTUPINFO()
    si.dwFlags = subprocess.STARTF_USESHOWWINDOW
    si.wShowWindow = 7   # SW_SHOWMINNOACTIVE
    proc = subprocess.Popen([os.path.abspath(a.ppsspp), os.path.abspath(a.iso)], startupinfo=si,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for _ in range(300):
            try:
                dbg = PPSSPP(a.port)
                break
            except OSError:
                time.sleep(0.1)
        else:
            raise SystemExit("PPSSPP's debugger did not come up")
        for _ in range(900):
            if dbg.call("game.status").get("game"):
                break
            time.sleep(0.1)
        else:
            raise SystemExit("PPSSPP did not start the game")
        # Stop as soon as the game exists: frames are counted from here, which is
        # before the first flip only if the debugger attached in time (game.reset
        # would be exact, but it drops the debugger connection).
        dbg.send("cpu.stepping")
        dbg.wait("cpu.stepping")
        game, stub = find_stub(dbg)
        print(f"{game['name']} at {game['address']:08X}, SetFrameBuf stub {stub:08X}", flush=True)
        dbg.call("cpu.breakpoint.add", address=stub, enabled=True)

        flips, nxt, held, down = 0, 0, None, set()
        t0 = time.time()
        while flips < until:
            dbg.send("cpu.resume")
            msg = dbg.wait("cpu.stepping")
            if msg.get("pc") != stub:
                continue
            top = dbg.call("cpu.getReg", name="a0")["uintValue"]
            if not top:
                continue
            flips += 1
            t = flips / FPS
            if (f_from <= flips <= f_to) or (a.every and flips % a.every == 0):
                stride = dbg.call("cpu.getReg", name="a1")["uintValue"] or 512
                fmt = dbg.call("cpu.getReg", name="a2")["uintValue"]
                size = stride * 272 * (4 if fmt == 3 else 2)
                raw = base64.b64decode(dbg.call("memory.read", address=top & 0x0FFFFFFF, size=size)["base64"])
                with open(os.path.join(a.out, f"f{flips:06d}.ppm"), "wb") as f:
                    f.write(b"P6\n480 272\n255\n" + to_rgb(raw, stride, fmt))
            if nxt < len(script) and t >= script[nxt][0]:
                held, nxt = script[nxt], nxt + 1
            if held and t >= held[0] + held[1]:
                held = None
            want = {held[2]} if held else set()
            if want != down:
                dbg.call("input.buttons.send", buttons={b: b in want for b in down | want})
                down = want
            if flips % 600 == 0:
                print(f"frame {flips} ({t:.0f} s game, {time.time() - t0:.0f} s wall)", flush=True)
        print(f"stopped at frame {flips}")
    finally:
        proc.kill()


if __name__ == "__main__":
    main()
