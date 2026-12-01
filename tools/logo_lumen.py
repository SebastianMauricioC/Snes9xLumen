#!/usr/bin/env python3
"""
Snes9x Lumen logo: a glowing orb and the wordmark, in the light theme's
colors (theme_light.py), with the app's own font (FreeSans).

    python tools/logo_lumen.py                 # writes the menu logo and hbc/icon.png
    python tools/logo_lumen.py --sheet out.png # preview only

- source/images/logo.png, logo_over.png: 128x52, top bar of the menus
- hbc/icon.png: 128x48, Homebrew Channel icon
"""
import argparse
import os
from PIL import Image, ImageDraw, ImageFilter, ImageFont

S = 4
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
FONT = os.path.join(ROOT, "source", "fonts", "font.ttf")

TEXT = (43, 47, 54)
MUTED = (120, 128, 140)
ACCENT = (30, 136, 229)
GLOW = (120, 190, 255)
WARM = (255, 214, 120)


def orb(size, bright):
    """A small light: soft halo, blue sphere with a warm core and a highlight."""
    img = Image.new("RGBA", (size * S, size * S), (0, 0, 0, 0))
    c = size * S / 2
    halo = Image.new("RGBA", img.size, GLOW + (0,))   # blur towards blue, not black
    d = ImageDraw.Draw(halo)
    r = size * S * 0.40
    d.ellipse([c - r, c - r, c + r, c + r], fill=GLOW + (150 if bright else 105,))
    img.alpha_composite(halo.filter(ImageFilter.GaussianBlur(size * S * 0.10)))
    d = ImageDraw.Draw(img)
    r = size * S * 0.26
    steps = 24
    for i in range(steps):   # radial gradient: accent edge to warm core
        t = i / (steps - 1)
        rr = r * (1 - t * 0.85)
        col = tuple(int(ACCENT[k] + (WARM[k] - ACCENT[k]) * t ** 1.6) for k in range(3))
        d.ellipse([c - rr, c - rr, c + rr, c + rr], fill=col + (255,))
    hr = r * 0.28
    d.ellipse([c - r * 0.45 - hr, c - r * 0.45 - hr, c - r * 0.45 + hr, c - r * 0.45 + hr],
              fill=(255, 255, 255, 200))
    return img


def wordmark(w, h, over, orb_size, small_px, big_px, x_text, card=False):
    img = Image.new("RGBA", (w * S, h * S), (0, 0, 0, 0))
    if card:
        bg = Image.new("RGBA", img.size, (0, 0, 0, 0))
        d = ImageDraw.Draw(bg)
        d.rounded_rectangle([0, 0, w * S - 1, h * S - 1], 10 * S, fill=(255, 255, 255, 255),
                            outline=(214, 220, 228, 255), width=S)
        img.alpha_composite(bg)
    o = orb(orb_size, over)
    img.alpha_composite(o, (int((x_text - orb_size - 1) * S), int((h - orb_size) * S / 2)))
    d = ImageDraw.Draw(img)
    small = ImageFont.truetype(FONT, small_px * S)
    big = ImageFont.truetype(FONT, big_px * S)
    sb = d.textbbox((0, 0), "Snes9x", font=small)
    bb = d.textbbox((0, 0), "Lumen", font=big)
    gap = 3 * S
    total = (sb[3] - sb[1]) + gap + (bb[3] - bb[1])
    top = (h * S - total) / 2
    x = x_text * S
    d.text((x - sb[0], top - sb[1]), "Snes9x", font=small, fill=MUTED + (255,))
    d.text((x - bb[0], top + (sb[3] - sb[1]) + gap - bb[1]), "Lumen", font=big,
           fill=(ACCENT if over else TEXT) + (255,), stroke_width=int(0.6 * S),
           stroke_fill=(ACCENT if over else TEXT) + (255,))
    return img.resize((w, h), Image.LANCZOS)


def build():
    return {
        os.path.join(ROOT, "source", "images", "logo.png"): wordmark(128, 52, False, 34, 11, 22, 38),
        os.path.join(ROOT, "source", "images", "logo_over.png"): wordmark(128, 52, True, 34, 11, 22, 38),
        os.path.join(ROOT, "hbc", "icon.png"): wordmark(128, 48, False, 32, 11, 21, 40, card=True),
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sheet", help="only write a preview")
    args = ap.parse_args()
    images = build()
    if args.sheet:
        bars = [(255, 255, 255), (238, 241, 245), (40, 44, 52)]
        sheet = Image.new("RGBA", (3 * 4 * 140, 3 * 4 * 60), (0, 0, 0, 255))
        for row, col in enumerate(bars):
            for i, im in enumerate(images.values()):
                tile = Image.new("RGBA", (140, 60), col + (255,))
                tile.alpha_composite(im, (6, 4))
                sheet.alpha_composite(tile.resize((140 * 4, 60 * 4), Image.NEAREST), (i * 140 * 4, row * 60 * 4))
        sheet.save(args.sheet)
        return
    for path, im in images.items():
        im.save(path, optimize=True)
        print("wrote", os.path.relpath(path, ROOT))


if __name__ == "__main__":
    main()
