#!/usr/bin/env python3
"""Draws app/assets/ICON0.PNG (320x176): a DOS prompt on a monitor."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

W, H = 320, 176
image = Image.new("RGB", (W * 2, H * 2), (14, 16, 44))
d = ImageDraw.Draw(image)
d.rounded_rectangle((90, 24, 550, 286), 22, fill=(196, 188, 168))
d.rounded_rectangle((116, 48, 524, 250), 12, fill=(4, 10, 6))
d.polygon([(250, 286), (390, 286), (420, 326), (220, 326)], fill=(160, 152, 134))
font = ImageFont.truetype("consolab.ttf", 58)
small = ImageFont.truetype("consolab.ttf", 34)
d.text((140, 66), "PS3 DOSBox", font=small, fill=(90, 230, 120))
d.text((140, 138), "C:\\>", font=font, fill=(90, 230, 120))
d.rectangle((276, 184, 308, 194), fill=(90, 230, 120))
out = Path(__file__).resolve().parents[1] / "app" / "assets" / "ICON0.PNG"
image.resize((W, H), Image.LANCZOS).save(out, optimize=True)
print(out, out.stat().st_size)
