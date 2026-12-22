# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""Draws metadata/icon16.png, icon32.png and icon64.png: shards around a bright core. Needs Pillow."""
import math, os, random
from PIL import Image, ImageDraw, ImageFilter

BIG = 1024
COLOURS = [(255, 138, 48), (46, 196, 255), (255, 52, 112), (255, 214, 120)]

def icon(size, sectors, rings, gap):
    im = Image.new("RGBA", (BIG, BIG), (0, 0, 0, 0)); back = ImageDraw.Draw(im)
    back.rounded_rectangle((0, 0, BIG - 1, BIG - 1), BIG // 6, fill=(12, 14, 28, 255))
    art = Image.new("RGBA", (BIG, BIG), (0, 0, 0, 0)); d = ImageDraw.Draw(art); rnd = random.Random(7); c = BIG / 2
    for r, (r0, r1) in enumerate(rings):
        turn = r * math.pi / sectors + .2
        for i in range(sectors):
            a0, a1 = (turn + 2 * math.pi * (i + k) / sectors for k in (0, 1)); m = (a0 + a1) / 2; push = gap * (1 + r)
            pts = [(r0, a0), (r1 * rnd.uniform(.86, 1.08), a0), (r1 * rnd.uniform(1.0, 1.14), m), (r1 * rnd.uniform(.86, 1.08), a1), (r0, a1)]
            pts = [(c + (p * math.cos(a) * (1 - gap)) * c + push * math.cos(m) * c, c + (p * math.sin(a) * (1 - gap)) * c + push * math.sin(m) * c) for p, a in pts]
            col = COLOURS[(i * 3 + r) % 4] if r else (255, 240, 205); d.polygon(pts, fill=col + (255,))
    glow = Image.new("RGBA", (BIG, BIG), (255, 190, 110, 0)); q = rings[0][1] * c * 1.1
    a = Image.new("L", (BIG, BIG), 0); ImageDraw.Draw(a).ellipse((c - q, c - q, c + q, c + q), fill=170); glow.putalpha(a.filter(ImageFilter.GaussianBlur(BIG / 14)))
    out = Image.alpha_composite(Image.alpha_composite(im, glow), art); out.putalpha(im.getchannel("A"))
    return out.resize((size, size), Image.LANCZOS)

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "metadata")
icon(64, 8, [(.0, .27), (.30, .56), (.62, .84)], .045).save(os.path.join(here, "icon64.png"))
icon(32, 7, [(.0, .30), (.36, .80)], .06).save(os.path.join(here, "icon32.png"))
icon(16, 6, [(.0, .30), (.42, .84)], .07).save(os.path.join(here, "icon16.png"))
