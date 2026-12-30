"""A minimal client for PPSSPP's WebSocket debugger (standard library only).

PPSSPP's GUI build serves it at ws://127.0.0.1:PORT/debugger with
RemoteDebuggerOnStartup = True and RemoteISOPort = PORT in ppsspp.ini; the headless
build can't on Windows (docs/running.md, "Comparing with PPSSPP"). Requests and replies are JSON
objects named by "event"; the method list is in PPSSPP's
Core/Debugger/WebSocket/*.cpp. Besides replies, PPSSPP sends unsolicited
events (cpu.stepping, cpu.resume, log, game.start, ...), which `recv` returns
like any other message.
"""
import base64
import json
import os
import socket
import struct


class PPSSPP:
    def __init__(self, port, host="127.0.0.1", timeout=None):
        self.sock = socket.create_connection((host, port), timeout=10)
        self.sock.settimeout(timeout)
        key = base64.b64encode(os.urandom(16)).decode()
        self.sock.sendall((
            "GET /debugger HTTP/1.1\r\n"
            f"Host: {host}:{port}\r\n"
            "Upgrade: websocket\r\nConnection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n"
            "Sec-WebSocket-Protocol: debugger.ppsspp.org\r\n\r\n").encode())
        head = b""
        while b"\r\n\r\n" not in head:
            chunk = self.sock.recv(1)
            if not chunk:
                raise ConnectionError("PPSSPP closed the connection during the handshake")
            head += chunk
        if b" 101 " not in head.split(b"\r\n")[0]:
            raise ConnectionError(head.decode(errors="replace"))
        self.pending = []   # messages that arrived while waiting for another

    def _read(self, n):
        out = b""
        while len(out) < n:
            chunk = self.sock.recv(n - len(out))
            if not chunk:
                raise ConnectionError("PPSSPP closed the connection")
            out += chunk
        return out

    def _send_frame(self, opcode, data):
        mask = os.urandom(4)
        n = len(data)
        if n < 126:
            head = struct.pack("!BB", 0x80 | opcode, 0x80 | n)
        elif n < 65536:
            head = struct.pack("!BBH", 0x80 | opcode, 0x80 | 126, n)
        else:
            head = struct.pack("!BBQ", 0x80 | opcode, 0x80 | 127, n)
        self.sock.sendall(head + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

    def send(self, event, **params):
        self._send_frame(1, json.dumps(dict(event=event, **params)).encode())

    def _recv_wire(self):
        payload = b""
        while True:
            b0, b1 = self._read(2)
            n = b1 & 0x7F
            if n == 126:
                n = struct.unpack("!H", self._read(2))[0]
            elif n == 127:
                n = struct.unpack("!Q", self._read(8))[0]
            data = self._read(n)
            opcode = b0 & 0x0F
            if opcode == 9:                      # ping
                self._send_frame(10, data)
                continue
            if opcode == 8:
                raise ConnectionError("PPSSPP closed the connection")
            payload += data
            if b0 & 0x80:
                return json.loads(payload)

    def recv(self):
        """The next message from PPSSPP, as a dict."""
        return self.pending.pop(0) if self.pending else self._recv_wire()

    def wait(self, event):
        """Wait for a message named `event`; the others stay queued for recv()."""
        for i, msg in enumerate(self.pending):
            if msg.get("event") == event:
                return self.pending.pop(i)
        while True:
            msg = self._recv_wire()
            if msg.get("event") == event:
                return msg
            if msg.get("event") == "error":
                raise RuntimeError(msg.get("message"))
            self.pending.append(msg)

    def call(self, event, **params):
        self.send(event, **params)
        return self.wait(event)

    def framebuffer(self):
        """The current render buffer as (width, height, RGBA bytes, top row first).
        The CPU must be stepping."""
        r = self.call("gpu.buffer.renderColor", type="base64")
        w, h = r["width"], r["height"]
        px = base64.b64decode(r["base64"])
        if r["format"].startswith("B8G8R8A8"):
            px = bytearray(px)
            px[0::4], px[2::4] = px[2::4], px[0::4]
            px = bytes(px)
        if r.get("flipped"):
            px = b"".join(px[y * w * 4:(y + 1) * w * 4] for y in reversed(range(h)))
        return w, h, px


def save_ppm(path, w, h, rgba, crop_w=480, crop_h=272):
    """Write the top-left crop_w x crop_h of an RGBA buffer as a binary PPM."""
    cw, ch = min(w, crop_w), min(h, crop_h)
    rgb = bytearray()
    for y in range(ch):
        row = memoryview(rgba)[y * w * 4:(y * w + cw) * 4]
        px = bytearray(row)
        del px[3::4]
        rgb += px
    with open(path, "wb") as f:
        f.write(b"P6\n%d %d\n255\n" % (cw, ch) + rgb)
