#!/usr/bin/env python3
"""REAMAX™ DST-210 SCPI TCP Client (connects to ESP32-C3 port 5025, zero deps).

Usage:
  python REAMAX_Studio_SCPI.py [host] [port]
  python REAMAX_Studio_SCPI.py 192.168.4.1 5025 "*IDN?"
"""
import socket
import sys


def query(host: str, port: int, cmd: str, timeout: float = 3.0) -> str:
    with socket.create_connection((host, port), timeout=timeout) as s:
        s.settimeout(timeout)
        s.sendall((cmd.strip() + "\n").encode("ascii", errors="ignore"))
        data = b""
        while not data.endswith(b"\n"):
            chunk = s.recv(1024)
            if not chunk:
                break
            data += chunk
        return data.decode("utf-8", errors="replace").strip()


def main() -> int:
    host = sys.argv[1] if len(sys.argv) > 1 else "192.168.4.1"
    port = int(sys.argv[2]) if len(sys.argv) > 2 else 5025
    if len(sys.argv) > 3:
        cmd = " ".join(sys.argv[3:])
        print(query(host, port, cmd))
        return 0

    print(f"REAMAX™ DST-210 SCPI Console -> {host}:{port}")
    print("Commands: *IDN? | MEAS:VOLT:DC? | MEAS:DMM? | MEAS:SCOP:VRMS? | MEAS:SCOP:DUTY?")
    print("          SYST:TEMP? | I2C:SCAN? | GEN:SET w,hz,amp,off,duty | PWM:SET hz,duty | SYST:APP name")
    print("Type 'quit' to exit.\n")
    try:
        while True:
            cmd = input("SCPI> ").strip()
            if not cmd:
                continue
            if cmd.lower() in ("quit", "exit"):
                break
            try:
                print(query(host, port, cmd))
            except Exception as e:
                print(f"ERR: {e}")
    except (EOFError, KeyboardInterrupt):
        pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
