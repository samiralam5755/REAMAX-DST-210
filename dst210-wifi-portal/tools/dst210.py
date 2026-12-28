#!/usr/bin/env python3
"""Minimal zero-dependency Python CLI / HIL SDK for DST-210 Wi-Fi Portal v2.0.

Talks to the ESP32-C3 SCPI TCP server (port 5025).

Usage examples:
    python tools/dst210.py 192.168.4.1 *IDN?
    python tools/dst210.py 192.168.4.1 MEAS:DMM?
    python tools/dst210.py 192.168.4.1 I2C:SCAN?
    python tools/dst210.py 192.168.4.1 "GEN:SET 1,2000,100,50,50"
    python tools/dst210.py 192.168.4.1 "PWM:SET 1000,25"
"""
import json
import socket
import sys


class Dst210:
    def __init__(self, host: str = "192.168.4.1", port: int = 5025, timeout: float = 3.0):
        self.host = host
        self.port = port
        self.timeout = timeout

    def query(self, cmd: str) -> str:
        with socket.create_connection((self.host, self.port), timeout=self.timeout) as s:
            s.sendall((cmd.strip() + "\n").encode("ascii"))
            buf = bytearray()
            while True:
                ch = s.recv(1024)
                if not ch:
                    break
                buf.extend(ch)
                if b"\n" in ch:
                    break
            return buf.decode("utf-8", "replace").strip()

    def idn(self) -> str:
        return self.query("*IDN?")

    def measure_dmm(self) -> str:
        return self.query("MEAS:DMM?")

    def set_app(self, app: str) -> str:
        return self.query(f"SYST:APP {app}")

    def set_gen(self, wave: int, hz: int = 1000, amp: int = 100, offset: int = 50, duty: int = 50) -> str:
        return self.query(f"GEN:SET {wave},{hz},{amp},{offset},{duty}")

    def set_pwm(self, hz: int, duty: int = 50) -> str:
        return self.query(f"PWM:SET {hz},{duty}")

    def i2c_scan(self) -> dict:
        return json.loads(self.query("I2C:SCAN?"))


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        raise SystemExit(1)
    host, cmd = sys.argv[1], " ".join(sys.argv[2:])
    print(Dst210(host).query(cmd))


if __name__ == "__main__":
    main()
