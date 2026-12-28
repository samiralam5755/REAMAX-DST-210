#!/usr/bin/env python3
"""Zero-dependency HTTP (:8080) + WebSocket (:81) mock DST-210 server.

Tests web/index.html and web/wifi.html locally without hardware:
    python tools/mock_dst210.py
Then open:
    http://127.0.0.1:8080/
"""
import base64
import hashlib
import http.server
import json
import math
import os
import random
import socket
import struct
import threading
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WEB_DIR = os.path.join(ROOT, "web")
HTTP_PORT = int(os.environ.get("MOCK_HTTP_PORT", "8080"))
WS_PORT = int(os.environ.get("MOCK_WS_PORT", "81"))

WS_MAGIC = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
clients = []
clients_lock = threading.Lock()
seq = 0
seq_lock = threading.Lock()
start_time = time.time()


def next_n() -> int:
    global seq
    with seq_lock:
        n = seq
        seq += 1
        return n


def ws_frame(text: str) -> bytes:
    data = text.encode("utf-8")
    n = len(data)
    hdr = bytearray([0x81])
    if n < 126:
        hdr.append(n)
    elif n < 65536:
        hdr.append(126)
        hdr.extend(struct.pack("!H", n))
    else:
        hdr.append(127)
        hdr.extend(struct.pack("!Q", n))
    return bytes(hdr) + data


def ws_send(conn: socket.socket, obj: dict) -> None:
    if "n" not in obj and obj.get("t") != "ack":
        obj["n"] = next_n()
    frame = ws_frame(json.dumps(obj, separators=(",", ":")) + "\n")
    conn.sendall(frame)


def broadcast(obj: dict) -> None:
    if "n" not in obj:
        obj["n"] = next_n()
    frame = ws_frame(json.dumps(obj, separators=(",", ":")) + "\n")
    dead = []
    with clients_lock:
        for c in clients:
            try:
                c.sendall(frame)
            except OSError:
                dead.append(c)
        for c in dead:
            clients.remove(c)


def make_rle_screen_rows() -> list[dict]:
    """Generate a synthetic 320x240 RGB565 RLE test screen matching Link.cpp."""
    rows = []
    bar_c = 0x10A4
    bg_c = 0x0842
    acc_c = 0x2F2F
    cyan_c = 0x3DFD
    for y in range(240):
        pixels = [bar_c if y < 20 else bg_c] * 320
        if 45 <= y < 195:
            for x in range(20, 300):
                if x in (20, 299) or y in (45, 194):
                    pixels[x] = cyan_c
            sy = int(120 - 52 * math.sin((y * 0.0) + 0.0))
            _ = sy
        if 46 <= y < 194:
            for x in range(21, 299):
                wy = int(120 - 50 * math.sin((x - 21) * 0.06))
                if abs(wy - y) <= 1:
                    pixels[x] = acc_c
        runs = bytearray()
        x = 0
        while x < 320:
            col = pixels[x]
            ln = 1
            while x + ln < 320 and pixels[x + ln] == col and ln < 256:
                ln += 1
            runs.extend((ln - 1, (col >> 8) & 0xFF, col & 0xFF))
            x += ln
        rows.append({"t": "screen", "y": y, "w": 320, "h": 240, "d": base64.b64encode(runs).decode("ascii")})
    return rows


CAP_SAMPLES = bytes(
    max(0, min(255, int(128 + 72 * (1 if math.sin(i * 0.045) >= 0 else -1) + random.randint(-2, 2))))
    for i in range(4608)
)


def handle_cmd(conn: socket.socket, line: str) -> None:
    try:
        c = json.loads(line)
    except json.JSONDecodeError:
        return
    if c.get("t") != "cmd":
        return
    cid = c.get("id", 0)
    do = c.get("do", "")
    if do == "peek":
        ws_send(conn, {"t": "ack", "id": cid, "ok": False, "err": "peek disabled over Wi-Fi"})
        return
    if do == "get":
        what = c.get("what", "state")
        if what == "hello":
            ws_send(conn, {"t": "hello", "proto": 1, "dev": "DST-210", "fw": "APRE-210 1.07w (MOCK)", "bits": 8})
        elif what == "insp":
            ws_send(conn, {"t": "insp", "class": "uart", "name": "RS232 9600", "baud": 9600, "fmt": "8N1",
                           "loMv": -8900, "hiMv": 9300, "meanMv": -6750, "scorePm": 996, "info": "Mock sensor line"})
        else:
            ws_send(conn, {"t": "state", "app": "logger", "view": "scope", "run": "run", "range": 6})
    elif do == "capture":
        at = int(c.get("from", 0))
        n = min(int(c.get("n", 1536)), len(CAP_SAMPLES) - at)
        chunk = CAP_SAMPLES[at : at + n]
        crc = zlib.crc32(chunk) & 0xFFFFFFFF
        ws_send(conn, {"t": "capdata", "cap": 7, "at": at, "cnt": n, "crc": crc,
                       "d": base64.b64encode(chunk).decode("ascii")})
    elif do == "screen":
        for row in make_rle_screen_rows():
            ws_send(conn, row)
    ws_send(conn, {"t": "ack", "id": cid, "ok": True})


def read_ws_client(conn: socket.socket) -> None:
    try:
        req = conn.recv(4096).decode("latin-1", "ignore")
        key = None
        for ln in req.splitlines():
            if ln.lower().startswith("sec-websocket-key:"):
                key = ln.split(":", 1)[1].strip()
                break
        if not key:
            conn.close()
            return
        accept = base64.b64encode(hashlib.sha1((key + WS_MAGIC).encode()).digest()).decode()
        conn.sendall((
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            f"Sec-WebSocket-Accept: {accept}\r\n\r\n"
        ).encode())
        with clients_lock:
            clients.append(conn)
        # Replay initial cache
        ws_send(conn, {"t": "hello", "proto": 1, "dev": "DST-210", "fw": "APRE-210 1.07w (MOCK)", "bits": 8})
        ws_send(conn, {"t": "state", "app": "logger", "view": "scope", "run": "run", "range": 6})
        ws_send(conn, {"t": "insp", "class": "uart", "name": "RS232 9600", "baud": 9600, "fmt": "8N1",
                       "loMv": -8900, "hiMv": 9300, "meanMv": -6750, "scorePm": 996, "info": "Mock sensor line"})
        ws_send(conn, {"t": "capture", "cap": 7, "cnt": len(CAP_SAMPLES), "hz": 300000, "zero": 128,
                       "perVolt": 41.0, "trig": 300, "level": 128, "edge": "rise", "coupling": "dc"})
        ws_send(conn, {"t": "frame", "proto": "modbus", "addr": 1, "fn": 3, "bytes": "01030400ea01f4abcd", "crcOk": True})
        ws_send(conn, {"t": "frame", "proto": "lin", "id": 0x12, "pid": 0x52, "response": True, "data": "aabbccdd", "enhancedOk": True})

        while True:
            hdr = conn.recv(2)
            if len(hdr) < 2:
                break
            op = hdr[0] & 0x0F
            masked = (hdr[1] & 0x80) != 0
            length = hdr[1] & 0x7F
            if op == 8:
                break
            if length == 126:
                length = struct.unpack("!H", conn.recv(2))[0]
            elif length == 127:
                length = struct.unpack("!Q", conn.recv(8))[0]
            mask = conn.recv(4) if masked else b"\x00\x00\x00\x00"
            payload = bytearray()
            while len(payload) < length:
                chunk = conn.recv(length - len(payload))
                if not chunk:
                    break
                payload.extend(chunk)
            if masked:
                payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
            if op == 1:
                for ln in payload.decode("utf-8", "ignore").splitlines():
                    if ln.strip():
                        handle_cmd(conn, ln.strip())
    except OSError:
        pass
    finally:
        with clients_lock:
            if conn in clients:
                clients.remove(conn)
        try:
            conn.close()
        except OSError:
            pass


def telemetry_loop() -> None:
    k = 0
    broadcast({"t": "log", "start": True, "spanMs": 60000, "meter": "V", "scope": "V"})
    while True:
        time.sleep(0.5)
        k += 1
        v = 3.31 + math.sin(k * 0.25) * 0.05 + random.uniform(-0.005, 0.005)
        broadcast({
            "t": "meter", "pos": 2, "lcd": f"{v:.4f}"[:5], "count": round(v * 10000),
            "dp": 4, "num": True, "unit": "V", "ac": "DC", "hz": 0, "d": "5aa500112233445566778899",
        })
        t_ms = (k * 500) % 60000
        if t_ms == 0:
            broadcast({"t": "log", "start": True, "spanMs": 60000, "meter": "V", "scope": "V"})
        broadcast({"t": "log", "ch": "meter", "ms": t_ms, "u": round(v * 1_000_000)})
        broadcast({"t": "log", "ch": "scope", "ms": t_ms, "u": round((2.5 + 0.35 * math.cos(k * 0.2)) * 1_000_000)})
        if k % 4 == 0:
            broadcast({"t": "tick", "ms": k * 500, "lost": 0, "wifi": 1})
            txt = f"OK TEMP={25.0 + math.sin(k*0.1)*1.5:.1f}C V={v:.3f}\r\n"
            broadcast({"t": "bytes", "src": "tester", "h": txt.encode().hex()})
        pts = bytes(max(0, min(255, int(128 + 68 * math.sin(i * 0.08 + k * 0.4)))) for i in range(600))
        broadcast({
            "t": "wave", "src": "scope", "kind": "live", "cnt": len(pts), "hz": 300000,
            "zero": 128, "perVolt": 41.0, "level": 128, "edge": "rise", "coupling": "dc",
            "d": base64.b64encode(pts).decode("ascii"),
        })


class MockHttp(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def _send(self, code: int, body: bytes, ctype: str = "text/html; charset=utf-8"):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Cache-Control", "no-cache")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path == "/":
            self._send(200, open(os.path.join(WEB_DIR, "index.html"), "rb").read())
        elif path == "/wifi":
            self._send(200, open(os.path.join(WEB_DIR, "wifi.html"), "rb").read())
        elif path == "/api/info":
            info = {
                "fw": "DST210-WiFi-Portal 1.0.0 (MOCK)", "apSsid": "DST210-Portal",
                "apIp": "192.168.4.1", "staSsid": "HomeWiFi", "staIp": "192.168.1.42",
                "rssi": -54, "host": "dst210", "radioMode": "always", "radioOn": True,
                "dstOnline": True, "dstWifi": True, "dstFw": "APRE-210 1.07w (MOCK)",
                "wsClients": len(clients), "uartRx": 184320, "uartTx": 1280,
                "linesRx": seq, "dropped": 0, "freeHeap": 162400,
                "uptimeSec": int(time.time() - start_time),
            }
            self._send(200, json.dumps(info).encode(), "application/json")
        elif path == "/api/scan":
            nets = [
                {"ssid": "HomeWiFi", "rssi": -52, "open": False},
                {"ssid": "Lab-2.4G", "rssi": -68, "open": False},
                {"ssid": "Guest", "rssi": -79, "open": True},
            ]
            self._send(200, json.dumps(nets).encode(), "application/json")
        else:
            self._send(204, b"", "text/plain")

    def do_POST(self):
        ln = int(self.headers.get("Content-Length", "0"))
        _ = self.rfile.read(ln)
        self._send(200, json.dumps({"ok": True, "msg": "Mock saved."}).encode(), "application/json")


def main():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", WS_PORT))
    srv.listen(8)

    def ws_accept():
        while True:
            conn, _ = srv.accept()
            threading.Thread(target=read_ws_client, args=(conn,), daemon=True).start()

    threading.Thread(target=ws_accept, daemon=True).start()
    threading.Thread(target=telemetry_loop, daemon=True).start()

    httpd = http.server.ThreadingHTTPServer(("127.0.0.1", HTTP_PORT), MockHttp)
    print(f"Mock DST-210 portal: http://127.0.0.1:{HTTP_PORT}/  (WS ws://127.0.0.1:{WS_PORT}/)", flush=True)
    httpd.serve_forever()


if __name__ == "__main__":
    main()
