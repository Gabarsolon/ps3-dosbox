#!/usr/bin/env python3
"""Makes app/assets/ICON0.PNG (320x176) from the icon of DOSBox."""
from pathlib import Path
from PIL import Image

W, H, SIZE = 320, 176, 172
root = Path(__file__).resolve().parents[1]
icon = Image.open(root / "core/src/dosbox.ico").ico.getimage((256, 256)).convert("RGBA").resize((SIZE, SIZE), Image.LANCZOS)
image = Image.new("RGBA", (W, H), (0, 0, 0, 0))
image.paste(icon, ((W - SIZE) // 2, (H - SIZE) // 2))
out = root / "app/assets/ICON0.PNG"
image.save(out, optimize=True)
print(out, out.stat().st_size)
