"""Generate resources/icon.ico: a music note on a dark rounded square."""
from __future__ import annotations

from pathlib import Path
from PIL import Image, ImageDraw

OUT = Path(__file__).resolve().parent / "resources" / "icon.ico"


def make_icon() -> Path:
    OUT.parent.mkdir(parents=True, exist_ok=True)
    S = 512
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((16, 16, S - 16, S - 16), radius=96,
                        fill=(23, 27, 38, 255), outline=(72, 118, 168, 255), width=10)
    d.rounded_rectangle((36, 36, S - 36, S - 36), radius=80,
                        outline=(44, 55, 74, 255), width=4)
    white = (230, 244, 255, 255)
    accent = (125, 211, 252, 255)
    d.rounded_rectangle((296, 108, 324, 348), radius=12, fill=white)
    head = Image.new("RGBA", (150, 110), (0, 0, 0, 0))
    ImageDraw.Draw(head).ellipse((8, 10, 140, 98), fill=white)
    head = head.rotate(-22, resample=Image.Resampling.BICUBIC, expand=True)
    img.alpha_composite(head, (202, 300))
    d.polygon([(324, 110), (414, 154), (410, 212), (324, 170)], fill=accent)
    d.polygon([(324, 168), (410, 210), (400, 258), (324, 218)], fill=white)
    best = img.resize((256, 256), Image.Resampling.LANCZOS)
    best.save(OUT, format="ICO", sizes=[(16, 16), (24, 24), (32, 32), (48, 48),
                                       (64, 64), (128, 128), (256, 256)])
    return OUT


if __name__ == "__main__":
    p = make_icon()
    print(p, p.stat().st_size)
