#!/usr/bin/env python3
"""
Images of the restyled settings screens (same palette and helpers as
theme_light.py; this script only writes the images listed in build()).

    python tools/theme_settings.py            # writes source/images/*.png
    python tools/theme_settings.py --sheet out.png

- settings_row(_over): a section row of the Settings screen.
- settings_tile_*: the section icons, white glyphs on colored tiles.
- bg_options / bg_options_entry: the option list card and its selected row.
- bg_preview_empty, bg_preview_small_empty: preview boxes behind an image,
  and their square / wide / tall variants (and the Console cards'), chosen
  by the shape of the image.
"""
import argparse
import os
from PIL import Image, ImageDraw

from theme_light import (S, CARD, BORDER, MUTED, ACCENT, ACCENT_SOFT, BG, IMAGES,
                         canvas, finish, card, sheet, cover_card)

TILE_COLORS = {
    "file": (30, 136, 229),     # blue
    "menu": (126, 87, 194),     # purple
    "network": (38, 166, 91),   # green
    "credits": (245, 124, 0),   # orange
}
WHITE = (255, 255, 255, 255)


def row(w, h, over):
    """Section row, with its "more" chevron at the right end."""
    if over:
        img = card(w, h, 12, fill=ACCENT_SOFT, border=ACCENT, border_w=2)
    else:
        img = card(w, h, 12)
    ch = chevron(16, 24, ACCENT if over else MUTED)
    img.alpha_composite(ch, (w - 38, (h - 24) // 2 - 1))
    return img


def tile(kind, size=40):
    img = canvas(size, size)
    d = ImageDraw.Draw(img)
    s = S
    d.rounded_rectangle([0, 0, size * s - 1, size * s - 1], 10 * s, fill=TILE_COLORS[kind])
    c = size * s / 2
    if kind == "file":
        # SD card: notched corner and contacts
        x0, y0, x1, y1 = c - 9 * s, c - 12 * s, c + 9 * s, c + 12 * s
        d.polygon([(x0 + 6 * s, y0), (x1, y0), (x1, y1), (x0, y1), (x0, y0 + 6 * s)], fill=WHITE)
        for i in range(4):
            xx = x0 + 5 * s + i * 3.4 * s
            d.rectangle([xx, y0 + 3 * s, xx + 1.6 * s, y0 + 8 * s], fill=TILE_COLORS[kind])
    elif kind == "menu":
        # sliders: three lines with knobs
        for i, kx in enumerate((-4, 5, -1)):
            y = c + (i - 1) * 8 * s
            d.rounded_rectangle([c - 12 * s, y - 1.3 * s, c + 12 * s, y + 1.3 * s], 1.3 * s, fill=WHITE)
            k = c + kx * s
            d.ellipse([k - 3.6 * s, y - 3.6 * s, k + 3.6 * s, y + 3.6 * s], fill=WHITE)
            d.ellipse([k - 1.6 * s, y - 1.6 * s, k + 1.6 * s, y + 1.6 * s], fill=TILE_COLORS[kind])
    elif kind == "network":
        # wifi: dot and three arcs
        cy = c + 9 * s
        for r in (8, 14, 20):
            d.arc([c - r * s, cy - r * s, c + r * s, cy + r * s], 225, 315, fill=WHITE, width=int(3.2 * s))
        d.ellipse([c - 2.8 * s, cy - 2.8 * s, c + 2.8 * s, cy + 2.8 * s], fill=WHITE)
    elif kind == "credits":
        # "i" in a circle
        r = 13 * s
        d.ellipse([c - r, c - r, c + r, c + r], outline=WHITE, width=int(2.6 * s))
        d.ellipse([c - 2 * s, c - 8.5 * s, c + 2 * s, c - 4.5 * s], fill=WHITE)
        d.rounded_rectangle([c - 1.7 * s, c - 2 * s, c + 1.7 * s, c + 8 * s], 1.5 * s, fill=WHITE)
    return finish(img, size, size)


def layout_icon(size=20):
    """The Layout button glyph: a 2x2 grid of rounded squares, black like the
    other 20x20 menu icons (icon_settings, icon_home)."""
    img = canvas(size, size)
    d = ImageDraw.Draw(img)
    cell, gap = 8 * S, 2 * S
    x0 = (size * S - (2 * cell + gap)) / 2
    for r in range(2):
        for c in range(2):
            x = x0 + c * (cell + gap)
            y = x0 + r * (cell + gap)
            d.rounded_rectangle([x, y, x + cell, y + cell], 2 * S, fill=(0, 0, 0, 255))
    return finish(img, size, size)


def chevron(w, h, color):
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    cx, cy = w * S / 2, h * S / 2
    a = 4.5 * S
    d.line([(cx - a / 2, cy - a), (cx + a / 2, cy), (cx - a / 2, cy + a)], fill=color + (255,),
           width=int(2.4 * S), joint="curve")
    return finish(img, w, h)


def options_entry(w, h):
    """Selected option row: soft accent fill and an accent bar on the left."""
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([4 * S, 2 * S, (w - 5) * S, (h - 3) * S], 8 * S, fill=ACCENT_SOFT)
    d.rounded_rectangle([7 * S, 7 * S, 11 * S, (h - 8) * S], 2 * S, fill=ACCENT)
    return finish(img, w, h)


def options_card(w, h, rows, row_h, top):
    """The option list card, with hairline separators between its rows."""
    img = card(w, h, 14)
    d = ImageDraw.Draw(img)
    for i in range(1, rows):
        y = top + i * row_h
        d.line([(22, y), (w - 54, y)], fill=(234, 237, 241, 255), width=1)
    return img


def build():
    out = {}
    out["settings_row.png"] = row(528, 58, False)
    out["settings_row_over.png"] = row(528, 58, True)
    for k in TILE_COLORS:
        out["settings_tile_%s.png" % k] = tile(k)
    # GuiOptionBrowser: 8 rows of 30 px from y = 3 in a 248 px tall list
    out["bg_options.png"] = options_card(552, 248, 8, 30, 3)
    out["bg_options_entry.png"] = options_entry(500, 30)
    # preview boxes without the console picture, behind a cover or screenshot
    # (same sizes and corners as bg_preview / bg_preview_small, theme_light.py)
    out["bg_preview_empty.png"] = card(255, 268, 14)
    out["bg_preview_small_empty.png"] = card(128, 268, 12)
    # containers shaped like the image (menu.cpp PreviewShape): tall is the
    # full box above, then square and wide
    out["bg_preview_small_square.png"] = card(128, 128, 12)
    out["bg_preview_small_wide.png"] = card(128, 100, 12)
    out["bg_preview_tall.png"] = card(180, 268, 14)
    out["bg_preview_square.png"] = card(240, 240, 14)
    out["bg_preview_wide.png"] = card(255, 190, 14)
    out["cover_card_square.png"] = cover_card(168, 168, False)
    out["cover_card_square_over.png"] = cover_card(168, 168, True)
    out["cover_card_wide.png"] = cover_card(168, 124, False)
    out["cover_card_wide_over.png"] = cover_card(168, 124, True)
    out["icon_layout.png"] = layout_icon()
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sheet", help="only write a preview sheet")
    args = ap.parse_args()
    images = build()
    if args.sheet:
        sheet(images, args.sheet)
        return
    for name, im in images.items():
        im.save(os.path.join(IMAGES, name), optimize=True)
    print("wrote %d images" % len(images))


if __name__ == "__main__":
    main()
