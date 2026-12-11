# clearview mark and wordmark, drawn from geometry and Barlow glyph outlines (no stock art).
#   .venv/bin/python -I tools/record/scope_mark.py submission/brand
# The mark: the round laparoscope field as a ring cut into three arcs, one per criterion of the
# critical view of safety, with a tick inside once all three are seen. Theatre green on the
# monitor's ink, the same palette as cv-monitor and the video overlays.
# The SVG keeps the glyph curves; the PNGs fill the same outlines, flattened, at 4x and scaled down.
import math, os, sys
import numpy as np
from PIL import Image, ImageDraw
from fontTools.ttLib import TTFont
from fontTools.pens.basePen import BasePen
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen

OUT = sys.argv[1]; os.makedirs(OUT, exist_ok=True)
FD = "assets/fonts/"
INK, PANEL, GREEN, PAPER, DIM, VERMILION = "#0a1014", "#141c22", "#40c996", "#f0f3f5", "#a8b6be", "#e84d2e"

def ring_arc(cx, cy, r, t, a0, a1, n=96):
    """Annular sector (degrees, 0 = up, clockwise) as one closed polygon."""
    pts = []
    for i in range(n + 1):
        a = math.radians(a0 + (a1 - a0) * i / n)
        pts.append((cx + (r + t / 2) * math.sin(a), cy - (r + t / 2) * math.cos(a)))
    for i in range(n, -1, -1):
        a = math.radians(a0 + (a1 - a0) * i / n)
        pts.append((cx + (r - t / 2) * math.sin(a), cy - (r - t / 2) * math.cos(a)))
    return pts

def tick(cx, cy, s, w):
    """A thick tick as a polygon, s = overall size, w = stroke width."""
    a, b, c = (cx - 0.42 * s, cy + 0.02 * s), (cx - 0.12 * s, cy + 0.30 * s), (cx + 0.44 * s, cy - 0.28 * s)
    def off(p, q, d):
        dx, dy = q[0] - p[0], q[1] - p[1]; L = math.hypot(dx, dy)
        return (-dy / L * d, dx / L * d)
    o1, o2 = off(a, b, w / 2), off(b, c, w / 2)
    # outer and inner corner at b: average offsets (miter-ish)
    m = ((o1[0] + o2[0]) / 2, (o1[1] + o2[1]) / 2); k = (w / 2) ** 2 / (m[0] ** 2 + m[1] ** 2)
    m = (m[0] * k, m[1] * k)
    return [(a[0] - o1[0], a[1] - o1[1]), (b[0] - m[0], b[1] - m[1]), (c[0] - o2[0], c[1] - o2[1]),
            (c[0] + o2[0], c[1] + o2[1]), (b[0] + m[0], b[1] + m[1]), (a[0] + o1[0], a[1] + o1[1])]

def mark_shapes(cx, cy, R):
    """Polygons (fill colour, points) of the mark, centred at cx, cy with outer ring radius R."""
    t = R * 0.21; r = R - t / 2; gap = 26
    shapes = [(GREEN, ring_arc(cx, cy, r, t, a + gap / 2, a + 120 - gap / 2)) for a in (0, 120, 240)]
    shapes.append((PAPER, tick(cx, cy + R * 0.02, R * 1.0, R * 0.20)))
    return shapes

class Flat(BasePen):
    """Flattens glyph outlines into point lists."""
    def __init__(self, gs): super().__init__(gs); self.c = []; self.cur = []
    def _moveTo(self, p): self.cur = [p]
    def _lineTo(self, p): self.cur.append(p)
    def _curveToOne(self, p1, p2, p3):
        p0 = self.cur[-1]
        for i in range(1, 17):
            t = i / 16; u = 1 - t
            self.cur.append((u**3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t**3 * p3[0],
                             u**3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t**3 * p3[1]))
    def _qCurveToOne(self, p1, p2):
        p0 = self.cur[-1]
        for i in range(1, 13):
            t = i / 12; u = 1 - t
            self.cur.append((u * u * p0[0] + 2 * u * t * p1[0] + t * t * p2[0], u * u * p0[1] + 2 * u * t * p1[1] + t * t * p2[1]))
    def _closePath(self): self.c.append(self.cur); self.cur = []
    _endPath = _closePath

def text_shapes(text, font_file, x, baseline, size, fill, tracking=0.0):
    """Returns (svg path d, flattened contours, advance width) for text set at x, baseline."""
    f = TTFont(FD + font_file); gs = f.getGlyphSet(); cmap = f.getBestCmap(); upm = f["head"].unitsPerEm
    s = size / upm; d = []; contours = []; pen_x = x
    for ch in text:
        g = cmap[ord(ch)]
        tr = (s, 0, 0, -s, pen_x, baseline)
        sp = SVGPathPen(gs); gs[g].draw(TransformPen(sp, tr)); d.append(sp.getCommands())
        fp = Flat(gs); gs[g].draw(TransformPen(fp, tr)); contours += fp.c
        pen_x += f["hmtx"][g][0] * s + tracking * size
    return " ".join(d), contours, pen_x - x - tracking * size

def text_width(text, font_file, size, tracking=0.0):
    return text_shapes(text, font_file, 0, 0, size, None, tracking)[2]

def poly_d(pts): return "M" + " L".join("%.2f %.2f" % p for p in pts) + " Z"

def render(w, h, bg, items, path, scale=4):
    """items: ("poly", colour, points) or ("text", colour, contours). Even-odd fill per text item."""
    big = Image.new("RGBA", (w * scale, h * scale), (0, 0, 0, 0))
    if bg is not None:
        ImageDraw.Draw(big).rounded_rectangle((0, 0, w * scale - 1, h * scale - 1), radius=bg[1] * scale, fill=bg[0])
    for kind, col, data in items:
        if kind == "poly":
            m = Image.new("L", big.size, 0); ImageDraw.Draw(m).polygon([(x * scale, y * scale) for x, y in data], fill=255)
        else:
            acc = np.zeros((big.size[1], big.size[0]), bool)
            for c in data:
                cm = Image.new("L", big.size, 0); ImageDraw.Draw(cm).polygon([(x * scale, y * scale) for x, y in c], fill=255)
                acc ^= np.array(cm) > 0
            m = Image.fromarray((acc * 255).astype(np.uint8))
        big.paste(Image.new("RGBA", big.size, col), (0, 0), m)
    big.resize((w, h), Image.LANCZOS).save(path)

def svg(w, h, bg, items, path):
    out = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" width="%d" height="%d">' % (w, h, w, h),
           '<title>clearview</title>']
    if bg is not None: out.append('<rect width="%d" height="%d" rx="%d" fill="%s"/>' % (w, h, bg[1], bg[0]))
    for kind, col, data in items:
        out.append('<path fill="%s"%s d="%s"/>' % (col, ' fill-rule="evenodd"' if kind == "text" else "", data))
    out.append("</svg>")
    open(path, "w").write("\n".join(out) + "\n")

# Square mark: 1024 canvas, the mark alone (it has to read at 64 px, so no wordmark).
S = 1024
sq = [("poly", c, p) for c, p in mark_shapes(S / 2, S / 2, 380)]
svg(S, S, (INK, 200), [(k, c, poly_d(p)) for k, c, p in sq], OUT + "/logo.svg")
render(S, S, (INK, 200), sq, OUT + "/logo-1024.png")
render(512, 512, (INK, 100), [("poly", c, p) for c, p in mark_shapes(256, 256, 190)], OUT + "/logo-512.png")

# Wide lockup 1200x400: mark, wordmark, one line under it.
W, H = 1200, 400
items_svg, items_png = [], []
for c, p in mark_shapes(200, 200, 130):
    items_svg.append(("poly", c, poly_d(p))); items_png.append(("poly", c, p))
d1, c1, w1 = text_shapes("clear", "Barlow-Bold.ttf", 380, 232, 150, PAPER)
d2, c2, w2 = text_shapes("view", "Barlow-Bold.ttf", 380 + w1, 232, 150, GREEN)
d3, c3, _ = text_shapes("CRITICAL VIEW OF SAFETY  ·  QNX 8.0", "BarlowSemiCondensed-Medium.ttf", 386, 300, 34, DIM, tracking=0.06)
for d, c, col in ((d1, c1, PAPER), (d2, c2, GREEN), (d3, c3, DIM)):
    items_svg.append(("text", col, d)); items_png.append(("text", col, c))
svg(W, H, (INK, 0), items_svg, OUT + "/logo-wide.svg")
render(W, H, (INK, 0), items_png, OUT + "/logo-wide.png")
print("brand written to", OUT)
