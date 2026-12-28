#!/usr/bin/env python3
"""Convert web/logo.jpg into a crisp multi-size Windows .ico icon."""
import os
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "dst210-wifi-portal", "web", "logo.jpg")
DST = os.path.join(ROOT, "REAMAX_Studio", "reamax.ico")

img = Image.open(SRC).convert("RGBA")
w, h = img.size
side = max(w, h)
sq = Image.new("RGBA", (side, side), (7, 11, 18, 255))
sq.paste(img, ((side - w) // 2, (side - h) // 2))
sq.save(DST, format="ICO", sizes=[(16, 16), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
print(f"Created {DST} ({os.path.getsize(DST):,} B)")
