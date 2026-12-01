#!/usr/bin/env python3
"""
Light, flat theme for the Snes9x RX menu.

Redraws the panels, bars, buttons, scrollbars and keyboard keys in
source/images at their original sizes (the layout code is unchanged).
Icons, the logo and the throbber are kept. Everything is drawn at 4x and
scaled down for smooth edges.

    python tools/theme_light.py            # writes source/images/*.png
    python tools/theme_light.py --sheet x.png   # preview sheet only
"""
import argparse
import os
from PIL import Image, ImageDraw, ImageFilter

S = 4  # supersampling

# Palette
BG = (238, 241, 245)          # screen background
CARD = (255, 255, 255)
BORDER = (214, 220, 228)
TEXT = (43, 47, 54)
MUTED = (120, 128, 140)
ACCENT = (30, 136, 229)
ACCENT_DARK = (21, 101, 192)
ACCENT_SOFT = (227, 240, 253)
TRACK = (221, 226, 232)
SHADOW = (20, 30, 45)

HERE = os.path.dirname(os.path.abspath(__file__))
IMAGES = os.path.join(HERE, "..", "source", "images")


def canvas(w, h):
    return Image.new("RGBA", (w * S, h * S), (0, 0, 0, 0))


def finish(img, w, h):
    return img.resize((w, h), Image.LANCZOS)


def shadow_layer(w, h, box, radius, offset=2, blur=3, alpha=46):
    """Soft drop shadow for a rounded box (coordinates in final pixels)."""
    sh = Image.new("RGBA", (w * S, h * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(sh)
    x0, y0, x1, y1 = box
    d.rounded_rectangle([x0 * S, (y0 + offset) * S, x1 * S, (y1 + offset) * S],
                        radius * S, fill=SHADOW + (alpha,))
    return sh.filter(ImageFilter.GaussianBlur(blur * S))


def card(w, h, radius, fill=CARD, border=BORDER, border_w=1, shadow=True, inset=None):
    """Rounded card with optional soft shadow, filling the image."""
    if inset is None:
        inset = 3 if shadow else 1
    img = canvas(w, h)
    box = (inset, inset - 1 if shadow else inset, w - inset - 1, h - inset - (2 if shadow else 1))
    if shadow:
        img.alpha_composite(shadow_layer(w, h, box, radius))
    d = ImageDraw.Draw(img)
    x0, y0, x1, y1 = box
    d.rounded_rectangle([x0 * S, y0 * S, x1 * S, y1 * S], radius * S, fill=fill,
                        outline=border, width=max(1, int(border_w * S)) if border else 0)
    return finish(img, w, h)


def button(w, h, over=False, radius=None):
    radius = radius if radius is not None else min(12, (h - 8) // 2)
    if over:
        return card(w, h, radius, fill=ACCENT_SOFT, border=ACCENT, border_w=2)
    return card(w, h, radius)


def bar(w, h, top):
    """Header (top) / footer bar: white, hairline and soft shadow towards the content."""
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    edge = 8  # shadow band
    if top:
        d.rectangle([0, 0, w * S, (h - edge) * S], fill=CARD)
        d.rectangle([0, (h - edge) * S, w * S, (h - edge) * S + S], fill=BORDER)
        for i in range(edge * S):
            a = int(34 * (1 - i / (edge * S)) ** 2)
            d.line([0, (h - edge) * S + S + i, w * S, (h - edge) * S + S + i], fill=SHADOW + (a,))
    else:
        d.rectangle([0, edge * S, w * S, h * S], fill=CARD)
        d.rectangle([0, edge * S - S, w * S, edge * S], fill=BORDER)
        for i in range(edge * S - S):
            a = int(34 * (1 - i / (edge * S)) ** 2)
            d.line([0, edge * S - S - 1 - i, w * S, edge * S - S - 1 - i], fill=SHADOW + (a,))
    return finish(img, w, h)


def entry(w, h):
    """Selected row: soft accent fill with an accent bar on the left."""
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([2 * S, 1 * S, (w - 3) * S, (h - 2) * S], 6 * S, fill=ACCENT_SOFT)
    d.rounded_rectangle([4 * S, 5 * S, 8 * S, (h - 6) * S], 2 * S, fill=ACCENT)
    return finish(img, w, h)


def chevron(w, h, direction, color, circle=None):
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    cx, cy = w * S / 2, h * S / 2
    if circle:
        r = min(w, h) * S / 2 - 3 * S
        d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=circle)
    k = min(w, h) * S * 0.16
    pts = {
        "up": [(cx - 1.6 * k, cy + 0.8 * k), (cx, cy - 0.8 * k), (cx + 1.6 * k, cy + 0.8 * k)],
        "down": [(cx - 1.6 * k, cy - 0.8 * k), (cx, cy + 0.8 * k), (cx + 1.6 * k, cy - 0.8 * k)],
        "left": [(cx + 0.8 * k, cy - 1.6 * k), (cx - 0.8 * k, cy), (cx + 0.8 * k, cy + 1.6 * k)],
        "right": [(cx - 0.8 * k, cy - 1.6 * k), (cx + 0.8 * k, cy), (cx - 0.8 * k, cy + 1.6 * k)],
    }[direction]
    d.line(pts, fill=color, width=int(2.6 * S), joint="curve")
    for p in (pts[0], pts[2]):
        r = 1.3 * S
        d.ellipse([p[0] - r, p[1] - r, p[0] + r, p[1] + r], fill=color)
    return finish(img, w, h)


def scrollbar_track(w, h):
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    cx = w * S / 2
    d.rounded_rectangle([cx - 3 * S, 0, cx + 3 * S, h * S - 1], 3 * S, fill=TRACK)
    return finish(img, w, h)


def scrollbar_thumb(w, h, over):
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    cx = w * S / 2
    d.rounded_rectangle([cx - 6 * S, 4 * S, cx + 6 * S, (h - 4) * S], 6 * S,
                        fill=ACCENT_DARK if over else ACCENT)
    return finish(img, w, h)


def progress_tile(w, h, color):
    return Image.new("RGB", (w, h), color)


def progress_outline(w, h):
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([1 * S, 1 * S, (w - 2) * S, (h - 2) * S], 8 * S, outline=BORDER, width=2 * S)
    return finish(img, w, h)


def dialogue(w, h):
    img = card(w, h, 16, inset=4)
    # thin accent line under the title area
    d = ImageDraw.Draw(img)
    d.rectangle([24, 44, w - 25, 45], fill=ACCENT_SOFT)
    return img


def preview(w, h, original):
    """Preview card keeping the console picture of the original image."""
    img = card(w, h, 14)
    src = Image.open(original).convert("RGBA")
    inner = src.crop((8, 8, src.width - 8, src.height - 8))
    # drop the original's white background so only the console remains
    px = inner.load()
    for y in range(inner.height):
        for x in range(inner.width):
            r, g, b, a = px[x, y]
            if r > 245 and g > 245 and b > 245:
                px[x, y] = (r, g, b, 0)
    img.alpha_composite(inner, (8, 8))
    return img


def recolor_white(path, color):
    """Turn the white parts of a small glyph (battery) into the text colour."""
    src = Image.open(path).convert("RGBA")
    px = src.load()
    for y in range(src.height):
        for x in range(src.width):
            r, g, b, a = px[x, y]
            if a and r > 200 and g > 200 and b > 200:
                px[x, y] = color + (a,)
    return src


def sidebar(w, h):
    """Full-height navigation panel: white with a hairline and soft shadow on the right."""
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    edge = 8
    d.rectangle([0, 0, (w - edge) * S, h * S], fill=CARD)
    d.rectangle([(w - edge) * S, 0, (w - edge) * S + S, h * S], fill=BORDER)
    for i in range(edge * S - S):
        a = int(30 * (1 - i / (edge * S)) ** 2)
        d.line([(w - edge) * S + S + i, 0, (w - edge) * S + S + i, h * S], fill=SHADOW + (a,))
    return finish(img, w, h)


def sidebar_item(w, h, mode):
    """mode: 'none' (transparent), 'over' (hover), 'active' (current section)."""
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    if mode != "none":
        d.rounded_rectangle([0, 2 * S, (w - 1) * S, (h - 3) * S], 8 * S,
                            fill=ACCENT_SOFT if mode == "over" else (210, 230, 250))
        d.rounded_rectangle([0, 9 * S, 4 * S, (h - 10) * S], 2 * S, fill=ACCENT)
    return finish(img, w, h)


def console_glyph(original, size):
    """The SNES console picture from the preview card, on transparency."""
    src = Image.open(original).convert("RGBA")
    px = src.load()
    for y in range(src.height):
        for x in range(src.width):
            r, g, b, a = px[x, y]
            if (r > 240 and g > 240 and b > 240) or a < 200:   # background, card shadow
                px[x, y] = (r, g, b, 0)
    box = src.getbbox()
    # keep only the middle (the console), not the card edges
    inner = src.crop((10, 10, src.width - 10, src.height - 10))
    box = inner.getbbox()
    glyph = inner.crop(box)
    glyph.thumbnail(size, Image.LANCZOS)
    return glyph


def preview_small(w, h, original):
    img = card(w, h, 12)
    g = console_glyph(original, (w - 24, h - 40))
    img.alpha_composite(g, ((w - g.width) // 2, (h - g.height) // 2 - 6))
    return img


def cover_card(w, h, over):
    if over:
        return card(w, h, 10, fill=CARD, border=ACCENT, border_w=3)
    return card(w, h, 10)


def cover_placeholder(w, h, folder=False):
    """Shown when a game has no cover: soft gradient and a simple glyph."""
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    for y in range(h * S):
        t = y / (h * S)
        c = tuple(int(a + (b - a) * t) for a, b in zip((232, 238, 246), (214, 224, 236)))
        d.line([0, y, w * S, y], fill=c)
    mask = Image.new("L", (w * S, h * S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, w * S - 1, h * S - 1], 8 * S, fill=255)
    img.putalpha(mask)
    d = ImageDraw.Draw(img)
    cx, cy = w * S / 2, h * S * 0.42
    if folder:
        fw, fh = 46 * S, 34 * S
        d.rounded_rectangle([cx - fw / 2, cy - fh / 2 - 6 * S, cx - 4 * S, cy - fh / 2 + 6 * S], 3 * S, fill=ACCENT)
        d.rounded_rectangle([cx - fw / 2, cy - fh / 2, cx + fw / 2, cy + fh / 2], 5 * S, fill=ACCENT)
    else:
        # cartridge silhouette
        cw, ch = 50 * S, 40 * S
        d.rounded_rectangle([cx - cw / 2, cy - ch / 2, cx + cw / 2, cy + ch / 2], 6 * S, fill=(178, 186, 198))
        d.rounded_rectangle([cx - cw / 2 + 7 * S, cy - ch / 2 + 6 * S, cx + cw / 2 - 7 * S, cy + 4 * S], 3 * S, fill=(236, 240, 245))
        for k in range(5):
            x = cx - 14 * S + k * 7 * S
            d.rectangle([x, cy + ch / 2 - 2 * S, x + 3 * S, cy + ch / 2 + 4 * S], fill=(178, 186, 198))
    return finish(img, w, h)


def round_button(d_, over):
    if over:
        return card(d_, d_, d_ // 2 - 3, fill=ACCENT_SOFT, border=ACCENT, border_w=2)
    return card(d_, d_, d_ // 2 - 3)


def build():
    out = {}
    j = lambda n: os.path.join(IMAGES, n)
    out["bg_top.png"] = bar(720, 96, top=True)
    out["bg_bottom.png"] = bar(720, 112, top=False)
    out["bg_game_selection.png"] = card(315, 268, 14)
    out["bg_options.png"] = card(540, 248, 14)
    out["bg_preview.png"] = preview(255, 268, j("bg_preview.png"))
    out["bg_game_selection_entry.png"] = entry(315, 28)
    out["bg_options_entry.png"] = entry(540, 32)
    for name, (w, h) in {"button": (196, 52), "button_long": (216, 52), "button_short": (160, 52),
                         "button_small": (104, 40), "button_large": (164, 96),
                         "button_prompt": (196, 52), "button_gamesave": (244, 72),
                         "keyboard_key": (40, 40), "keyboard_mediumkey": (80, 40),
                         "keyboard_largekey": (200, 40)}.items():
        r = 8 if name.startswith("keyboard") else None
        if name == "button_large":
            r = 16
        out[name + ".png"] = button(w, h, False, r)
        out[name + "_over.png"] = button(w, h, True, r)
    out["button_gamesave_blank.png"] = card(68, 64, 10, fill=BG)
    out["screen_position.png"] = card(68, 64, 12, fill=ACCENT_SOFT, border=ACCENT, border_w=2)
    out["keyboard_textbox.png"] = card(400, 40, 8, shadow=False, border_w=1.5)
    out["dialogue_box.png"] = dialogue(448, 288)
    out["credits_box.png"] = card(580, 448, 18, inset=4)
    for d, (w, h) in {"up": (32, 28), "down": (32, 28), "left": (28, 32), "right": (28, 32)}.items():
        out["button_arrow_%s.png" % d] = chevron(w, h, d, MUTED)
        out["button_arrow_%s_over.png" % d] = chevron(w, h, d, ACCENT)
    out["scrollbar.png"] = scrollbar_track(40, 200)
    out["scrollbar_box.png"] = scrollbar_thumb(40, 40, False)
    out["scrollbar_box_over.png"] = scrollbar_thumb(40, 40, True)
    out["scrollbar_arrowup.png"] = chevron(40, 40, "up", MUTED)
    out["scrollbar_arrowup_over.png"] = chevron(40, 40, "up", CARD, circle=ACCENT)
    out["scrollbar_arrowdown.png"] = chevron(40, 40, "down", MUTED)
    out["scrollbar_arrowdown_over.png"] = chevron(40, 40, "down", CARD, circle=ACCENT)
    out["progressbar.png"] = progress_tile(4, 40, ACCENT)
    out["progressbar_empty.png"] = progress_tile(4, 40, TRACK)
    out["progressbar_outline.png"] = progress_outline(400, 40)
    # Sidebar and Console layouts (menu.cpp, gui_coverbrowser.cpp)
    out["sidebar.png"] = sidebar(160, 480)
    out["sidebar_item.png"] = sidebar_item(136, 40, "none")
    out["sidebar_item_over.png"] = sidebar_item(136, 40, "over")
    out["sidebar_item_active.png"] = sidebar_item(136, 40, "active")
    out["bg_preview_small.png"] = preview_small(128, 268, j("bg_preview.png"))
    out["cover_card.png"] = cover_card(128, 176, False)
    out["cover_card_over.png"] = cover_card(128, 176, True)
    out["cover_placeholder.png"] = cover_placeholder(116, 164)
    out["cover_folder.png"] = cover_placeholder(116, 164, folder=True)
    out["button_round.png"] = round_button(60, False)
    out["button_round_over.png"] = round_button(60, True)
    out["battery.png"] = recolor_white(j("battery.png"), TEXT)
    out["battery_bar.png"] = recolor_white(j("battery_bar.png"), TEXT)
    return out


def sheet(images, path):
    W = 1500
    x = y = rowh = 0
    big = Image.new("RGBA", (W, 2000), BG + (255,))
    d = ImageDraw.Draw(big)
    for name, im in images.items():
        im = im.convert("RGBA")
        if x + im.width > W:
            x = 0
            y += rowh + 18
            rowh = 0
        big.alpha_composite(im, (x, y + 14))
        d.text((x, y), name, fill=TEXT + (255,))
        x += im.width + 12
        rowh = max(rowh, im.height + 14)
    big.crop((0, 0, W, y + rowh + 10)).save(path)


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
