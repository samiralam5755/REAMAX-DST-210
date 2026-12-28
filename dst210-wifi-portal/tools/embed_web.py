#!/usr/bin/env python3
"""Embed web/index.html and web/wifi.html as gzipped PROGMEM headers."""
import gzip
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WEB_DIR = os.path.join(ROOT, "web")
INC_DIR = os.path.join(ROOT, "include")

TARGETS = [
    ("index.html", "portal_html.h", "PORTAL_HTML_GZ"),
    ("wifi.html", "wifi_html.h", "WIFI_HTML_GZ"),
    ("update.html", "update_html.h", "UPDATE_HTML_GZ"),
    ("sw.js", "sw_js.h", "SW_JS_GZ"),
]


def emit_header(src_name: str, dst_name: str, sym: str) -> None:
    src = os.path.join(WEB_DIR, src_name)
    dst = os.path.join(INC_DIR, dst_name)
    with open(src, "rb") as f:
        raw = f.read()
    gz = gzip.compress(raw, compresslevel=9, mtime=0)

    lines = [
        "#pragma once",
        "#include <stdint.h>",
        "#include <pgmspace.h>",
        f"// Generated from web/{src_name} by tools/embed_web.py",
        f"// Raw: {len(raw)} bytes | Gzip: {len(gz)} bytes ({len(gz)*100.0/max(len(raw),1):.1f}%)",
        f"const uint32_t {sym}_LEN = {len(gz)}u;",
        f"const uint8_t {sym}[] PROGMEM = {{",
    ]
    for i in range(0, len(gz), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in gz[i : i + 16])
        lines.append(f"  {chunk},")
    lines.append("};")
    lines.append("")

    os.makedirs(INC_DIR, exist_ok=True)
    with open(dst, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    print(f"Embedded {src_name}: {len(raw):,} B -> {len(gz):,} B gz ({dst_name})")


def main() -> int:
    for src, dst, sym in TARGETS:
        if not os.path.exists(os.path.join(WEB_DIR, src)):
            print(f"ERROR: missing web/{src}", file=sys.stderr)
            return 1
        emit_header(src, dst, sym)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
