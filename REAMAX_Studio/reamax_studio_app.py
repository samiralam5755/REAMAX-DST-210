#!/usr/bin/env python3
"""REAMAX DST-210 Studio — Standalone Windows 10/11 Desktop Application.

Fixes:
  - Waits for TCP loopback readiness before launching Edge/Chrome (no startup race).
  - Survives Edge process handoff (when Popen exits early while window opens) via
    heartbeat watchdog (/__studio/ping).
  - Uses persistent %LOCALAPPDATA%\\REAMAX_Studio\\profile + preferred port 18123
    so saved themes, Wi-Fi host IP, PIN, IndexedDB logs, and Bode sweeps persist!
  - Reuses existing running instance via instance.json instead of crashing on lock.
  - Passes --proxy-bypass-list=127.0.0.1;localhost so VPN/proxy never blocks UI.

Supports BOTH:
  - Direct USB COM mode (Web Serial inside secure http://127.0.0.1 context)
  - Wi-Fi mode (direct ws://<host>:81 + built-in HTTP proxy /api/* -> ESP32-C3)
"""
import http.server
import json
import os
import shutil
import socket
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import webbrowser

try:
    import serial.tools.list_ports as list_ports
except Exception:
    list_ports = None

try:
    import studio_assets
except Exception:
    studio_assets = None

APP_TITLE = "REAMAX DST-210 Studio"
PREFERRED_PORT = 18123
ASSET_DIR = getattr(sys, "_MEIPASS", os.path.dirname(os.path.abspath(__file__)))
DATA_DIR = os.path.join(os.environ.get("LOCALAPPDATA") or os.path.expanduser("~"), "REAMAX_Studio")
PROFILE_DIR = os.path.join(DATA_DIR, "profile")
INSTANCE_FILE = os.path.join(DATA_DIR, "instance.json")

STATE = {
    "wifi_host": "192.168.4.1",
    "last_ping": time.time(),
    "seen_ping": False,
}


class StudioServer(http.server.ThreadingHTTPServer):
    allow_reuse_address = True
    daemon_threads = True


def port_alive(port: int) -> bool:
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/__studio/ping?probe", timeout=0.6) as r:
            return r.status == 200
    except Exception:
        return False


def wait_for_server(port: int, timeout_s: float = 5.0) -> bool:
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.25):
                return True
        except OSError:
            time.sleep(0.05)
    return False


def pick_port() -> int:
    for p in (PREFERRED_PORT, 0):
        try:
            with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
                s.bind(("127.0.0.1", p))
                return int(s.getsockname()[1])
        except OSError:
            continue
    return PREFERRED_PORT


def find_browser_app_exe():
    candidates = [
        r"%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe",
        r"%ProgramFiles%\Microsoft\Edge\Application\msedge.exe",
        r"%ProgramFiles%\Google\Chrome\Application\chrome.exe",
        r"%ProgramFiles(x86)%\Google\Chrome\Application\chrome.exe",
    ]
    for c in candidates:
        p = os.path.expandvars(c)
        if os.path.isfile(p):
            return p
    return shutil.which("msedge") or shutil.which("chrome")


def sanitize_host(raw: str) -> str:
    h = (raw or "").strip().replace("http://", "").replace("https://", "")
    h = h.split("/")[0].strip()
    if not h or any(ch not in "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:" for ch in h):
        return "192.168.4.1"
    return h


def launch_ui(url: str):
    browser = find_browser_app_exe()
    if browser:
        os.makedirs(PROFILE_DIR, exist_ok=True)
        cmd = [
            browser,
            f"--app={url}",
            "--window-size=1440,900",
            f"--user-data-dir={PROFILE_DIR}",
            "--proxy-bypass-list=127.0.0.1;localhost",
            "--no-first-run",
            "--no-default-browser-check",
            "--disable-features=TranslateUI",
        ]
        return subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    webbrowser.open(url)
    return None


class StudioHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def _send_json(self, code: int, obj: dict):
        data = json.dumps(obj).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def _serve_asset(self, filename: str, ctype: str):
        data = studio_assets.get_asset(filename) if studio_assets is not None else None
        if data is None:
            path = os.path.join(ASSET_DIR, filename)
            if not os.path.isfile(path):
                self.send_response(404)
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            with open(path, "rb") as f:
                data = f.read()
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        self.wfile.write(data)

    def _proxy_wifi(self, method: str):
        host = STATE["wifi_host"]
        url = f"http://{host}{self.path}"
        body = None
        if method == "POST":
            ln = int(self.headers.get("Content-Length", "0") or "0")
            body = self.rfile.read(ln) if ln > 0 else b""
        hdrs = {}
        for k in ("Content-Type", "X-PIN", "Authorization"):
            if k in self.headers:
                hdrs[k] = self.headers[k]
        req = urllib.request.Request(url, data=body, headers=hdrs, method=method)
        try:
            with urllib.request.urlopen(req, timeout=4.0) as resp:
                data = resp.read()
                self.send_response(resp.status)
                self.send_header("Content-Type", resp.headers.get("Content-Type", "application/octet-stream"))
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(data)
        except urllib.error.HTTPError as e:
            data = e.read()
            self.send_response(e.code)
            self.send_header("Content-Type", e.headers.get("Content-Type", "application/json"))
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        except Exception as e:
            self._send_json(502, {"ok": False, "err": f"Wi-Fi unreachable ({host}): {e}"})

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        p = parsed.path
        if p in ("/", "/REAMAX_Studio.html", "/index.html"):
            STATE["last_ping"] = time.time()
            self._serve_asset("REAMAX_Studio.html", "text/html; charset=utf-8")
        elif p == "/pinout_db.js":
            self._serve_asset("pinout_db.js", "application/javascript; charset=utf-8")
        elif p in ("/logo.jpg", "/favicon.ico"):
            self._serve_asset("logo.jpg" if p == "/logo.jpg" else "reamax.ico", "image/jpeg" if p == "/logo.jpg" else "image/x-icon")
        elif p == "/__studio/ping":
            STATE["last_ping"] = time.time()
            if parsed.query != "probe":
                STATE["seen_ping"] = True
            self._send_json(200, {"ok": True, "wifiHost": STATE["wifi_host"], "app": APP_TITLE})
        elif p == "/__studio/ports":
            ports = []
            if list_ports is not None:
                for info in list_ports.comports():
                    ports.append({"port": info.device, "desc": info.description or ""})
            self._send_json(200, {"ok": True, "ports": ports})
        elif p == "/__studio/set_wifi":
            qs = urllib.parse.parse_qs(parsed.query)
            STATE["wifi_host"] = sanitize_host((qs.get("host") or ["192.168.4.1"])[0])
            self._send_json(200, {"ok": True, "wifiHost": STATE["wifi_host"]})
        elif p.startswith("/api/") or p in ("/wifi", "/update"):
            self._proxy_wifi("GET")
        else:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()

    def do_POST(self):
        parsed = urllib.parse.urlparse(self.path)
        p = parsed.path
        if p.startswith("/api/"):
            self._proxy_wifi("POST")
        else:
            self._send_json(404, {"ok": False})


def main():
    os.makedirs(DATA_DIR, exist_ok=True)
    # Reuse already-running instance cleanly if alive (prevents profile lock / dead reload)
    if os.path.isfile(INSTANCE_FILE):
        try:
            old = json.load(open(INSTANCE_FILE, "r", encoding="utf-8"))
            old_port = int(old.get("port", 0))
            if old_port and port_alive(old_port):
                launch_ui(f"http://127.0.0.1:{old_port}/REAMAX_Studio.html")
                return
        except Exception:
            pass

    port = pick_port()
    srv = StudioServer(("127.0.0.1", port), StudioHandler)
    ready = threading.Event()

    def run_srv():
        ready.set()
        srv.serve_forever(poll_interval=0.25)

    t = threading.Thread(target=run_srv, daemon=True)
    t.start()
    ready.wait(timeout=3.0)
    wait_for_server(port, timeout_s=5.0)

    try:
        with open(INSTANCE_FILE, "w", encoding="utf-8") as f:
            json.dump({"port": port, "pid": os.getpid()}, f)
    except Exception:
        pass

    url = f"http://127.0.0.1:{port}/REAMAX_Studio.html"
    t_start = time.time()
    proc = launch_ui(url)
    try:
        if proc is not None:
            proc.wait()
            # If Edge handed the window off to an existing process (< 3 s), DO NOT kill server!
            # Stay alive cleanly until the UI stops sending /__studio/ping heartbeats.
            if time.time() - t_start < 4.0 or STATE["seen_ping"]:
                if time.time() - t_start < 4.0:
                    STATE["last_ping"] = time.time()
                    while True:
                        time.sleep(1.5)
                        idle = time.time() - STATE["last_ping"]
                        if STATE["seen_ping"] and idle > 18.0:
                            break
                        if not STATE["seen_ping"] and idle > 45.0:
                            break
        else:
            while True:
                time.sleep(2.0)
                idle = time.time() - STATE["last_ping"]
                if STATE["seen_ping"] and idle > 18.0:
                    break
                if not STATE["seen_ping"] and idle > 60.0:
                    break
    except KeyboardInterrupt:
        pass
    finally:
        srv.shutdown()
        srv.server_close()
        try:
            if os.path.isfile(INSTANCE_FILE):
                cur = json.load(open(INSTANCE_FILE, "r", encoding="utf-8"))
                if int(cur.get("pid", -1)) == os.getpid():
                    os.remove(INSTANCE_FILE)
        except Exception:
            pass


if __name__ == "__main__":
    main()
