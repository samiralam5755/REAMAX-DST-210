#!/usr/bin/env python3
"""Pack REAMAX Studio web assets into an obfuscated, compressed Python module.

Removes plain-text .html / .js files from the PyInstaller bundle archive so casual
extraction (e.g. pyinstxtractor / 7-Zip) cannot read the UI source directly.
NOTE: Client-side software obfuscation raises the reverse-engineering bar; it is
NOT mathematically unbreakable against a determined attacker with a debugger.
"""
import base64
import hashlib
import os
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STUDIO = os.path.join(ROOT, "REAMAX_Studio")
LOGO = os.path.join(ROOT, "dst210-wifi-portal", "web", "logo.jpg")
OUT = os.path.join(STUDIO, "studio_assets.py")

FILES = {
    "REAMAX_Studio.html": os.path.join(STUDIO, "REAMAX_Studio.html"),
    "pinout_db.js": os.path.join(STUDIO, "pinout_db.js"),
    "logo.jpg": LOGO,
    "reamax.ico": os.path.join(STUDIO, "reamax.ico"),
}

SEED = b"REAMAX-DST210-STUDIO-PROPRIETARY-V1"


def keystream(n: int, salt: bytes) -> bytes:
    out = bytearray()
    ctr = 0
    while len(out) < n:
        out.extend(hashlib.sha256(SEED + salt + ctr.to_bytes(4, "big")).digest())
        ctr += 1
    return bytes(out[:n])


def pack(raw: bytes, salt: bytes) -> str:
    comp = zlib.compress(raw, level=9)
    ks = keystream(len(comp), salt)
    xored = bytes(a ^ b for a, b in zip(comp, ks))
    return base64.b85encode(xored).decode("ascii")


def main():
    lines = [
        '"""Auto-generated packed assets (proprietary REAMAX binary bundle)."""',
        "import base64, hashlib, zlib",
        f"_S = {SEED!r}",
        "_CACHE = {}",
        "_DATA = {",
    ]
    for name, path in FILES.items():
        raw = open(path, "rb").read()
        salt = name.encode("utf-8")
        enc = pack(raw, salt)
        sha = hashlib.sha256(raw).hexdigest()[:16]
        lines.append(f"    {name!r}: ({enc!r}, {sha!r}),")
        print(f"Packed {name}: {len(raw):,} B -> {len(enc):,} chars (sha {sha})")
    lines.extend([
        "}",
        "def get_asset(name: str):",
        "    if name in _CACHE:",
        "        return _CACHE[name]",
        "    entry = _DATA.get(name)",
        "    if not entry:",
        "        return None",
        "    enc, _ = entry",
        "    raw_x = base64.b85decode(enc.encode('ascii'))",
        "    salt = name.encode('utf-8')",
        "    ks = bytearray()",
        "    ctr = 0",
        "    while len(ks) < len(raw_x):",
        "        ks.extend(hashlib.sha256(_S + salt + ctr.to_bytes(4, 'big')).digest())",
        "        ctr += 1",
        "    data = zlib.decompress(bytes(a ^ b for a, b in zip(raw_x, ks[:len(raw_x)])))",
        "    _CACHE[name] = data",
        "    return data",
        "",
    ])
    with open(OUT, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    print(f"Wrote {OUT} ({os.path.getsize(OUT):,} B)")


if __name__ == "__main__":
    main()
