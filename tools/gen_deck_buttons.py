#!/usr/bin/env python3
"""Generate src/dusk/deck_button_textures.inc: the Steam Deck button art.

Original drawings (letters: Fira Sans Condensed Bold, res/). GameCube IA4 texture
data behind a 0x20-byte ResTIMG header, drawn at 8x and scaled down.
"""
from pathlib import Path
import math
import struct
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
FONT = str(ROOT / "res" / "FiraSansCondensed-Bold.ttf")
SS = 8


def canvas(w, h):
    im = Image.new("LA", (w * SS, h * SS), (0, 0))
    return im, ImageDraw.Draw(im)


def label(d, box, text, size, fill):
    f = ImageFont.truetype(FONT, size * SS)
    d.text(((box[0] + box[2]) / 2 * SS, (box[1] + box[3]) / 2 * SS), text, font=f, fill=fill, anchor="mm")


def shape(d, box, r, edge):
    """White shape with a dark edge, like the button bases on the disc."""
    b = [v * SS for v in box]
    d.rounded_rectangle((b[0], b[1], b[2] - 1, b[3] - 1), r * SS, fill=(0, 255))
    e = edge * SS
    d.rounded_rectangle((b[0] + e, b[1] + e, b[2] - 1 - e, b[3] - 1 - e), (r - edge) * SS, fill=(255, 255))


def menu_lines(d, w, h, half, thick, step, fill):
    for i in (-1, 0, 1):
        cy = h / 2 + i * step
        d.rounded_rectangle([v * SS for v in (w / 2 - half, cy - thick / 2, w / 2 + half, cy + thick / 2)],
                            thick / 2 * SS, fill=fill)


def button_base(w, h, edge):
    """Dark edge and a face lit from the top left, the same for round and shoulder buttons."""
    im, d = canvas(w, h)
    shape(d, (1, 1, w - 1, h - 1), h / 2 - 1, edge)
    small = 64
    light = Image.new("L", (small * w // h, small))
    for y in range(small):
        for x in range(light.width):
            # Distance to the highlight, in button heights.
            dist = math.hypot((x / light.width - 0.3) * (1 + (w / h - 1) * 0.4), y / small - 0.24)
            rim = max(0.0, y / small - 0.72) * 0.35
            light.putpixel((x, y), round(255 * max(0.46, min(1.0, 1.0 - 0.95 * dist + rim))))
    l, a = im.split()
    return Image.merge("LA", (ImageChops.multiply(l, light.resize(im.size, Image.BICUBIC)), a))


def text(t, w=112, h=80, size=80):
    im, d = canvas(w, h)
    im.paste((255, 0), (0, 0, *im.size))
    label(d, (0, 0, w, h), t, size, (255, 255))
    return im


def letter(t):
    """A letter that fills the texture, so that the size of its pane is the size of the letter."""
    f = ImageFont.truetype(FONT, 100 * SS)
    x0, y0, x1, y1 = f.getbbox(t)
    im = Image.new("L", (x1 - x0, y1 - y0))
    ImageDraw.Draw(im).text((-x0, -y0), t, font=f, fill=255)
    a = Image.new("L", (48 * SS, 64 * SS))
    a.paste(im.resize((44 * SS, 60 * SS), Image.LANCZOS), (2 * SS, 2 * SS))
    return Image.merge("LA", (Image.new("L", a.size, 255), a))


def menu():
    im, d = canvas(48, 48)
    im.paste((255, 0), (0, 0, *im.size))
    menu_lines(d, 48, 48, 17, 6, 12, (255, 255))
    return im


def stick():
    im, d = canvas(64, 64)
    shape(d, (1, 1, 63, 63), 31, 3)
    d.ellipse([v * SS for v in (9, 9, 55, 55)], outline=(90, 255), width=3 * SS)
    label(d, (0, 0, 64, 64), "R", 36, (0, 255))
    return im


def icon(t, pill):
    im, d = canvas(48, 48)
    if pill:
        shape(d, (0, 8, 48, 40), 13, 2)
        label(d, (0, 8, 48, 40), t, 27, (0, 255))
    else:
        shape(d, (3, 3, 45, 45), 21, 2)
        label(d, (3, 3, 45, 45), t, 34, (0, 255))
    return im


# Ornament behind the buttons: 104 x 104 HUD units at 2 texels per unit, centred on the
# diamond, whose buttons are 29 units away from the centre.
WIRE_UNITS = 104
BUTTON_DISTANCE = 29


def arc(cx, cy, r, a0, a1):
    n = max(8, int(abs(a1 - a0) * r / 12))
    return [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
             cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]


def curl(x, y, heading, turn):
    """A tendril that leaves (x, y) and winds up; turn is 1 (clockwise) or -1."""
    pts = [(x, y)]
    for i in range(170):
        heading += turn * (0.7 + 4.6 * (i / 170) ** 1.3)
        x += 0.24 * math.cos(math.radians(heading))
        y += 0.24 * math.sin(math.radians(heading))
        pts.append((x, y))
    return pts


def wires(sockets, quadrants, curls, center, art=None):
    """sockets: button angles; quadrants: angles of the arcs that join two sockets.
    art: a drawing that covers the same area, used for everything but the sockets."""
    im, d = canvas(WIRE_UNITS * 2, WIRE_UNITS * 2)
    im.paste((255, 0), (0, 0, *im.size))
    k = 2 * SS
    if art is not None:
        im.paste(Image.open(art).resize(im.size, Image.LANCZOS))
        d = ImageDraw.Draw(im)
        if len(sockets) == 2:  # only the quarter between A and B
            half = im.width // 2
            d.rectangle((0, 0, im.width, half), fill=(255, 0))
            d.rectangle((0, 0, half, im.height), fill=(255, 0))

    def draw(pts, w0, w1, fill):
        for i, (x, y) in enumerate(pts):
            r = (w0 + (w1 - w0) * i / max(1, len(pts) - 1)) / 2 * k
            px, py = (x + WIRE_UNITS / 2) * k, (y + WIRE_UNITS / 2) * k
            d.ellipse((px - r, py - r, px + r, py + r), fill=fill)

    double = []
    for a in sockets:
        x = BUTTON_DISTANCE * math.cos(math.radians(a))
        y = BUTTON_DISTANCE * math.sin(math.radians(a))
        r = {0: 17.4, 90: 20.2}.get(a, 16.6)
        double.append(arc(x, y, r, 0, 360))
        # X and Y are translucent, and so are the others without an action: plain curves
        # behind them, instead of the loose ends of the drawing.
        d.ellipse([(v + WIRE_UNITS / 2) * k for v in (x - r, y - r, x + r, y + r)], fill=(255, 0))
        for radius in (21.5, 32.5):
            half = 2 * math.degrees(math.asin(min(1, r / 2 / radius)))
            pts = [p for p in arc(0, 0, radius, a - half - 6, a + half + 6) if math.hypot(p[0] - x, p[1] - y) < r]
            draw(pts, 2.4, 2.4, (255, 255))
            draw(pts, 0.9, 0.9, (0, 255))
    for a in quadrants:
        double.append(arc(0, 0, 42, a - 23, a + 23))
    if center:
        double.append(arc(0, 0, 9.0, 0, 360))
    for a, side, turn in curls:
        x, y = arc(0, 0, 42, a + side * 9, a + side * 9)[0]
        draw(curl(x, y, a + side * 35, turn), 1.1, 0.5, (255, 255))
    for pts in double:
        draw(pts, 2.4, 2.4, (255, 255))
    for a in quadrants:
        draw(arc(0, 0, 37, a - 17, a + 17), 0.8, 0.8, (255, 255))
    for pts in double:
        draw(pts, 0.9, 0.9, (0, 255))
    return im


def encode(im, smooth=False):
    """IA4, or IA8 (smooth) where 16 greys would show steps."""
    w, h = im.width // SS, im.height // SS
    assert w % 8 == 0 and h % 4 == 0
    # Premultiply so that transparent texels do not bleed into the edges.
    l, a = im.split()
    small_a = a.resize((w, h), Image.BOX)
    small_l = ImageChops.multiply(l, a).resize((w, h), Image.BOX)
    out = bytearray(struct.pack(">BBHHBBBBHIBBBBBBbbBBhI", 3 if smooth else 2, 1, w, h, 0, 0, 0, 0, 0, 0,
                                0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0, 0x20))
    assert len(out) == 0x20
    outside = l.getpixel((0, 0))
    for ty in range(0, h, 4):
        for tx in range(0, w, 4 if smooth else 8):
            for y in range(ty, ty + 4):
                for x in range(tx, tx + (4 if smooth else 8)):
                    av = small_a.getpixel((x, y))
                    lv = min(255, round(small_l.getpixel((x, y)) * 255 / av)) if av else outside
                    out += bytes((av, lv)) if smooth else bytes((round(av / 17) << 4 | round(lv / 17),))
    return bytes(out)


TEXTURES = {
    "kRoundBase": button_base(96, 96, 5),
    "kPillBase": button_base(160, 80, 6),
    "kTextA": letter("A"),
    "kTextB": letter("B"),
    "kTextX": letter("X"),
    "kTextY": letter("Y"),
    "kTextR1": text("R1"),
    "kTextR2": text("R2"),
    "kTextL2": text("L2"),
    "kTextMenu": menu(),
    "kRightStick": stick(),
    "kWireDiamond": wires((0, 90, 180, 270), (), (), False, ROOT / "tools" / "deck_wire_hud.png"),
    "kWirePair": wires((0, 90), (), (), False, ROOT / "tools" / "deck_wire_hud.png"),
    "kIconX": icon("X", False),
    "kIconY": icon("Y", False),
    "kIconR1": icon("R1", True),
    "kIconR2": icon("R2", True),
    "kIconL2": icon("L2", True),
}


def main():
    if len(sys.argv) > 1:  # preview folder
        for name, im in TEXTURES.items():
            im.resize((im.width // 4, im.height // 4), Image.BOX).save(Path(sys.argv[1]) / f"{name}.png")
    lines = ["// Generated by tools/gen_deck_buttons.py. Do not edit.", ""]
    for name, im in TEXTURES.items():
        data = encode(im, name.endswith("Base"))
        lines.append(f"alignas(32) const u8 {name}[{len(data)}] = {{")
        for i in range(0, len(data), 24):
            lines.append("    " + ",".join(f"0x{b:02X}" for b in data[i:i + 24]) + ",")
        lines += ["};", ""]
    out = ROOT / "src" / "dusk" / "deck_button_textures.inc"
    out.write_text("\n".join(lines), encoding="utf-8", newline="\n")
    print(out, out.stat().st_size)


if __name__ == "__main__":
    main()
