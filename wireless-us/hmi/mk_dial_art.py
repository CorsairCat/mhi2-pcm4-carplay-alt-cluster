#!/usr/bin/env python3
"""Draws the cluster-dial previews of the CarPlay settings page (0.6.2) and
writes them into Pcm4acPageArt.java as Java string constants.

Our own drawings only (no OEM or Apple art): a dark map with grey roads, a
blue route and a white position arrow; an instruction card with a turn arrow
and two text bars; both together. 0.6.8: each drawing is clipped to the
visible face of the car type's right dial (dial-masks.json: circles fitted to
the stock highlight overlay, numbers only: the dial disc minus the neighbouring
housing), alpha 0 outside, with a soft 1-px edge inside; identical masks share
one set of PNGs.

Needs Pillow. Usage: python3 mk_dial_art.py Pcm4acPageArt.java [preview-dir]
The generated Java file is committed, so the jar build does not need Pillow.
"""
import hashlib
import io
import json
import sys
from pathlib import Path

from PIL import Image, ImageDraw

MODES = ("map", "instr", "both")  # Pcm4acPage popup order: 0 map, 1 instructions, 2 both
MASKS = Path(__file__).with_name("dial-masks.json")
EDGE = (40, 140, 255)  # the soft 1-px edge is tinted blue, inside the mask


SS = 4  # supersampling per axis for the edge coverage


def coverage(t, x, y, erode=.5):
    """Covered fraction of cockpit pixel x,y by the type's face (D minus T,
    inside the cut), eroded by half a pixel: the soft edge lies inside."""
    dx, dy, dr = t["D"]
    tx, ty, tr = t["T"]
    cut = t["cut"]
    n = 0
    for i in range(SS):
        for j in range(SS):
            px, py = x + (i + .5) / SS, y + (j + .5) / SS
            if (px - dx) ** 2 + (py - dy) ** 2 > (dr - erode) ** 2:
                continue
            if (px - tx) ** 2 + (py - ty) ** 2 <= (tr + erode) ** 2:
                continue
            if cut and (px - cut[0]) * cut[2] + (py - cut[1]) * cut[3] > -erode:
                continue
            n += 1
    return n / (SS * SS)


def masks():
    """Unique dial masks (box, rows, cover) and the mask of every car type:
    box x,y,w,h in the cockpit picture, per row the first/last covered x
    (relative) or None, cover[y][x] the edge coverage 0..1."""
    data = json.loads(MASKS.read_text())["types"]
    unique, of_type = [], []
    for t in data:
        dx, dy, dr = t["D"]
        xs = range(int(dx - dr) - 1, int(dx + dr) + 2)
        ys = range(int(dy - dr) - 1, int(dy + dr) + 2)
        cov = {(x, y): coverage(t, x, y) for x in xs for y in ys}
        pts = [p for p, c in cov.items() if c > 0]
        x0, y0 = min(p[0] for p in pts), min(p[1] for p in pts)
        x1, y1 = max(p[0] for p in pts), max(p[1] for p in pts)
        w, h = x1 - x0 + 1, y1 - y0 + 1
        cover = [[cov.get((x0 + x, y0 + y), 0) for x in range(w)] for y in range(h)]
        rows = []
        for y in range(h):
            on = [x for x in range(w) if cover[y][x] > 0]
            assert on == list(range(on[0], on[-1] + 1)), "one run per row"
            rows.append((on[0], on[-1]))
        key = ((x0, y0, w, h), tuple(rows), tuple(map(tuple, cover)))
        if key not in unique:
            unique.append(key)
        of_type.append(unique.index(key))
    return unique, of_type


def inside(rows, x, y):
    return 0 <= y < len(rows) and rows[y] is not None and rows[y][0] <= x <= rows[y][1]


def art(mode, w, h, k=4):
    """Our drawing over the whole box, drawn at k times the size and reduced."""
    W, H = w * k, h * k
    im = Image.new("RGBA", (W, H), (24, 28, 34, 255))
    d = ImageDraw.Draw(im)
    if mode in ("map", "both"):
        for x0, y0, x1, y1 in ((0, .3, 1, .45), (.2, 0, .35, 1), (.6, 0, .75, 1), (0, .75, 1, .7), (0, 1, 1, .05)):
            d.line((x0 * W, y0 * H, x1 * W, y1 * H), fill=(70, 78, 90, 255), width=int(2.2 * k))
        d.line((.48 * W, 1.1 * H, .48 * W, .5 * H, .7 * W, .43 * H, .7 * W, -.1 * H),
               fill=(40, 140, 255, 255), width=int(3.2 * k), joint="curve")
        cx, cy, r = .48 * W, .74 * H, 4.2 * k
        d.polygon(((cx, cy - r * 1.3), (cx + r, cy + r), (cx, cy + r * .45), (cx - r, cy + r)), fill=(255, 255, 255, 255))
    if mode in ("instr", "both"):
        top = .12 * H if mode == "both" else .25 * H
        bh = .3 * H if mode == "both" else .5 * H
        d.rectangle((0, top, W, top + bh), fill=(16, 18, 22, 235))
        ax, ay, s = .32 * W, top + bh * .5, bh * .32
        d.line((ax, ay + s, ax, ay - s * .2, ax + s * .9, ay - s * .2), fill=(255, 255, 255, 255), width=int(2 * k))
        d.polygon(((ax + s * 1.25, ay - s * .2), (ax + s * .75, ay - s * .65), (ax + s * .75, ay + s * .25)),
                  fill=(255, 255, 255, 255))
        d.rectangle((.52 * W, ay - s * .55, .86 * W, ay - s * .15), fill=(230, 230, 230, 255))
        d.rectangle((.52 * W, ay + s * .15, .76 * W, ay + s * .45), fill=(140, 146, 155, 255))
    return im.resize((w, h), Image.LANCZOS)


def tile(mode, box, cover):
    """The drawing on the dial's face: alpha = edge coverage (0 outside the
    face, a soft 1-px edge tinted blue, opaque inside)."""
    w, h = box[2], box[3]
    im = art(mode, w, h)
    px = im.load()
    for y in range(h):
        for x in range(w):
            c = cover[y][x]
            if c <= 0:
                px[x, y] = (0, 0, 0, 0)
            elif c < 1:
                r, g, b, _ = px[x, y]
                px[x, y] = ((r + EDGE[0]) // 2, (g + EDGE[1]) // 2, (b + EDGE[2]) // 2, round(255 * c))
    out = io.BytesIO()
    im.save(out, "PNG", optimize=True)  # RGBA 8-bit, as the stock images
    return out.getvalue(), im


def literal(data, width=96):
    """Java string literals (one per source line) of the bytes as Latin-1 chars:
    octal escapes, never \\u escapes (those are decoded before lexing)."""
    tokens = [chr(b) if 32 <= b < 127 and b not in (34, 92) else "\\%03o" % b for b in data]
    lines, line, size = [], [], 0
    for token in tokens:
        if size + len(token) > width:
            lines.append('"' + "".join(line) + '"')
            line, size = [], 0
        line.append(token)
        size += len(token)
    lines.append('"' + "".join(line) + '"')
    return lines


def main():
    target = Path(sys.argv[1])
    preview = Path(sys.argv[2]) if len(sys.argv) > 2 else None
    unique, of_type = masks()
    rows_out, notes, boxes, spans = [], [], [], []
    for n, (box, rows, cover) in enumerate(unique):
        boxes.append("{%d,%d,%d,%d}" % box)
        spans.append("{" + ",".join("%d,%d" % (r if r else (-1, -2)) for r in rows) + "}")
        for m, mode in enumerate(MODES):
            data, im = tile(mode, box, cover)
            a = im.getchannel("A").load()
            for y in range(box[3]):
                for x in range(box[2]):
                    if a[x, y] and not inside(rows, x, y):
                        raise SystemExit("preview pixel outside the mask")
            if sum(2 if b == 0 or b >= 128 else 1 for b in data) > 65535:
                raise SystemExit("constant too long")
            if preview:
                preview.mkdir(parents=True, exist_ok=True)
                (preview / f"dial-{n}-{m}.png").write_bytes(data)
            notes.append(f" * {n}-{m} {mode:5} {box[2]}x{box[3]} {len(data)} bytes sha256 {hashlib.sha256(data).hexdigest()}")
            rows_out.append("        " + "\n        +".join(literal(data)))
    java = f"""package local.pcm4;

/**
 * GENERATED by mk_dial_art.py from dial-masks.json; do not edit. The
 * cluster-dial previews of the CarPlay settings page: our own drawings, PNG
 * bytes as Latin-1 chars, each clipped to the visible right dial of the stock
 * cockpit (0.6.8: the dial disc minus the neighbouring housing, fitted to the
 * stock highlight overlay of that car type).
 * Index mask*3+mode; mode 0 map only, 1 instructions only, 2 map + instructions.
{chr(10).join(notes)}
 */
final class Pcm4acPageArt {{
    private Pcm4acPageArt() {{ }}
    /** The mask of each car type (stock CarModelAndTypeMapper index). */
    static final int[] TYPE_MASK={{{",".join(map(str, of_type))}}};
    /** Per mask x, y, w, h in the 598x379 cockpit picture; the PNG is w x h. */
    static final int[][] BOX={{{",".join(boxes)}}};
    /** Per mask and row: first and last visible x (relative); -1,-2 for none. */
    static final int[][] SPANS={{{",".join(spans)}}};
    private static final String[] PNG={{
{(","+chr(10)).join(rows_out)}
    }};
    static byte[] png(int mask,int mode) {{
        String s=PNG[mask*3+mode];byte[] b=new byte[s.length()];
        for(int i=0;i<b.length;i++)b[i]=(byte)s.charAt(i);
        return b;
    }}
}}
"""
    target.write_text(java, encoding="ascii")


if __name__ == "__main__":
    main()
