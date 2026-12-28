#!/usr/bin/env python3
"""mk_art.py OWN_CAR.webp OUT_DIR : the car app's own pictures (OUT_DIR/*.png, in the app jar as art/*.png).

Every picture is drawn here or comes from our own render of the road scene
(OWN_CAR.webp, the prototype's road window: the picture 475x547 at -48,-154
in a 380x338 window). No stock PCM picture, crest, wordmark or lettering.
Deterministic for a given Pillow version. GPL-3.0-only.
"""
import hashlib, io, sys
from pathlib import Path
from PIL import Image, ImageDraw

SCREEN = (8, 9, 10)          # #08090A
WINDOW = (11, 12, 14)        # #0B0C0E
LINE = (58, 61, 67)          # #3A3D43
CHIP = (122, 125, 132)       # #7A7D84
K = 4                        # supersampling


def rounded_mask(w, h, r):
    m = Image.new('L', (w * K, h * K), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, w * K - 1, h * K - 1], r * K, fill=255)
    return m.resize((w, h), Image.LANCZOS)


def window(content, w=380, h=338, r=12):
    """content (RGB, w x h) in a rounded window with a 1 px border, on the screen colour (opaque)."""
    border = Image.new('RGB', (w, h), LINE)
    inner = Image.new('L', (w, h), 0)
    inner.paste(rounded_mask(w - 2, h - 2, r - 1), (1, 1))
    framed = Image.composite(content, border, inner)
    return Image.composite(framed, Image.new('RGB', (w, h), SCREEN), rounded_mask(w, h, r))


def png(im, colors=None):
    # Fewer colours for a smaller file, then RGBA 8-bit: the format of the stock pictures and of the
    # settings page's own previews (the only format known to load on the unit).
    if colors:
        im = im.quantize(colors=colors, method=Image.MEDIANCUT, dither=Image.NONE)
    im = im.convert('RGBA')
    b = io.BytesIO()
    im.save(b, 'PNG', optimize=True)
    return b.getvalue()


def back():
    im = Image.new('RGB', (800, 360), SCREEN)
    ImageDraw.Draw(im).line([0, 0, 799, 0], fill=LINE)
    return png(im, 4)


def road(src):
    car = Image.open(src).convert('RGB').resize((475, 547), Image.LANCZOS)
    content = Image.new('RGB', (380, 338), WINDOW)
    content.paste(car, (-48, -154))
    return png(window(content), 128)


def panel():
    content = Image.new('RGB', (380, 338), (14, 16, 19))
    d = ImageDraw.Draw(content)
    for y in (128, 254):
        d.line([16, y, 363, y], fill=(34, 37, 43))
    return png(window(content), 16)


def pill(w, h=44):
    im = Image.new('RGBA', (w * K, h * K), (0, 0, 0, 0))
    ImageDraw.Draw(im).rounded_rectangle([K // 2, K // 2, w * K - 1 - K // 2, h * K - 1 - K // 2], (h * K) // 2,
                                         outline=CHIP + (255,), width=int(1.5 * K))
    return png(im.resize((w, h), Image.LANCZOS))


def sign():
    """Placeholder limit sign: a grey ring (no speed limit source yet)."""
    s = 48 * K
    im = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse([0, 0, s - 1, s - 1], fill=(90, 93, 99, 255))
    d.ellipse([5 * K, 5 * K, s - 1 - 5 * K, s - 1 - 5 * K], fill=(26, 28, 32, 255))
    return png(im.resize((48, 48), Image.LANCZOS))


def chevron(up):
    s = 20 * K
    im = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    f = s / 24.0
    pts = [(6, 15), (12, 9), (18, 15)] if up else [(6, 9), (12, 15), (18, 9)]
    pts = [(x * f, y * f) for x, y in pts]
    d.line(pts, fill=(255, 255, 255, 255), width=int(2.4 * f), joint='curve')
    r = 1.2 * f
    for x, y in (pts[0], pts[2]):
        d.ellipse([x - r, y - r, x + r, y + r], fill=(255, 255, 255, 255))
    return png(im.resize((20, 20), Image.LANCZOS))


def main():
    src, out = sys.argv[1], Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    arts = [('back', back()), ('road', road(src)), ('panel', panel()), ('sign', sign()), ('chip-gear', pill(84)),
            ('chip-shift', pill(70)), ('up', chevron(True)), ('down', chevron(False))]
    for name, data in arts:
        (out / (name + '.png')).write_bytes(data)
        w, h = Image.open(io.BytesIO(data)).size
        print('%-10s %dx%d %6d bytes sha256 %s' % (name, w, h, len(data), hashlib.sha256(data).hexdigest()))


main()
