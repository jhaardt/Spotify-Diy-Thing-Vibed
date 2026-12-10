"""Generate the UI assets for the Cheap Yellow Display as C arrays:
anti-aliased TFT_eSPI smooth fonts (.vlw format) and the control icons,
plus a WOFF web font for the setup web pages.

Usage:
    pip install pillow fonttools
    python scripts/generate_ui_assets.py

Reads fonts/Jost/Jost[wght].ttf (SIL Open Font License 1.1, see
fonts/Jost/OFL.txt) and writes SpotifyDiyThing/uiAssets.h and
SpotifyDiyThing/webAssets.h.

vlw layout (all integers big-endian int32), as parsed by TFT_eSPI:
    header:  glyphCount, version(11), size, 0, ascent, descent
    glyphs:  unicode, height, width, xAdvance, dY (baseline to top, +up),
             dX (cursor to left edge), 0
    bitmaps: one byte of alpha per pixel, glyph after glyph
    trailer: font name info + smoothing flag
"""

import io
import math
import struct
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
TTF = ROOT / "fonts" / "Jost" / "Jost[wght].ttf"
OUTPUT = ROOT / "SpotifyDiyThing" / "uiAssets.h"
WEB_OUTPUT = ROOT / "SpotifyDiyThing" / "webAssets.h"
WEB_WEIGHTS = (400, 600)  # variable weight range kept in the web font

TEXT_CHARS = (
    list(range(0x20, 0x7F))
    + list(range(0xA0, 0x180))  # Latin-1 Supplement + Latin Extended-A
    + [0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC]
)
TIME_CHARS = [ord(c) for c in " 0123456789:/"]
BIG_CHARS = [ord(c) for c in " 0123456789+-"]

# (C name, weight, pixel size, characters)
FONTS = [
    ("FONT_TITLE", 500, 19, TEXT_CHARS),  # track name
    ("FONT_BODY", 400, 15, TEXT_CHARS),   # artist / album
    ("FONT_TIME", 500, 14, TIME_CHARS),   # elapsed / total in the progress bar
    ("FONT_BIG", 500, 56, BIG_CHARS),     # value and -/+ on the screensaver delay page
]


def build_vlw(weight, size, chars, cmap):
    font = ImageFont.truetype(str(TTF), size)
    font.set_variation_by_axes([weight])

    ascent = -font.getbbox("d", anchor="ls")[1]
    descent = font.getbbox("p", anchor="ls")[3]

    metrics = []
    bitmaps = []
    for code in chars:
        if code not in cmap:
            continue
        ch = chr(code)
        advance = round(font.getlength(ch))
        x0, y0, x1, y1 = font.getbbox(ch, anchor="ls")
        width, height = max(0, x1 - x0), max(0, y1 - y0)
        if ch.isspace() or width == 0 or height == 0:
            metrics.append((code, 0, 0, advance, 0, 0))
            continue
        if width > 255 or height > 255:
            raise ValueError("glyph too large: %r" % ch)
        image = Image.new("L", (width, height), 0)
        ImageDraw.Draw(image).text((-x0, -y0), ch, font=font, fill=255, anchor="ls")
        metrics.append((code, height, width, advance, -y0, x0))
        bitmaps.append(image.tobytes())

    data = bytearray(struct.pack(">6i", len(metrics), 11, size, 0, ascent, descent))
    for code, height, width, advance, dy, dx in metrics:
        data += struct.pack(">7i", code, height, width, advance, dy, dx, 0)
    for bitmap in bitmaps:
        data += bitmap
    name = b"Jost"
    data += bytes([len(name)]) + name + b"\0" + bytes([len(name)]) + name + b"\0" + b"\x01"
    return bytes(data), len(metrics)


ICON_SIZE = 40
ICON_SCALE = 8  # supersampling for smooth edges


def render_mask(draw_fn):
    big = ICON_SIZE * ICON_SCALE
    image = Image.new("L", (big, big), 0)
    draw_fn(ImageDraw.Draw(image), ICON_SCALE)
    return image.resize((ICON_SIZE, ICON_SIZE), Image.LANCZOS).tobytes()


def rounded_triangle(d, s, points, radius):
    """Filled triangle (points in icon pixels) with corners rounded by radius."""
    (ax, ay), (bx, by), (cx, cy) = points
    # Incentre: shrinking every vertex towards it by the same factor keeps the
    # edges parallel, so the rounded outline below fits exactly.
    la = math.dist((bx, by), (cx, cy))
    lb = math.dist((ax, ay), (cx, cy))
    lc = math.dist((ax, ay), (bx, by))
    perimeter = la + lb + lc
    ix = (la * ax + lb * bx + lc * cx) / perimeter
    iy = (la * ay + lb * by + lc * cy) / perimeter
    area = abs((bx - ax) * (cy - ay) - (cx - ax) * (by - ay)) / 2
    inradius = 2 * area / perimeter
    k = (inradius - radius) / inradius
    inner = [((ix + (x - ix) * k) * s, (iy + (y - iy) * k) * s) for x, y in points]
    r = radius * s
    d.polygon(inner, fill=255)
    d.line(inner + [inner[0]], fill=255, width=round(2 * r), joint="curve")
    for x, y in inner:
        d.ellipse([x - r, y - r, x + r, y + r], fill=255)


def icon_drawers():
    """Spotify-style control icons, as functions draw(d, s) that draw the
    icon in ICON_SIZE units scaled by s (also used by render_readme_images.py).

    Previous / next are bare glyphs (no disc): a solid rounded triangle
    pointing into a rounded bar. Play sits on a solid disc, drawn in the
    background colour, like the big round button in the Spotify app.
    """
    c = ICON_SIZE / 2

    def disc(d, s):
        d.ellipse([0, 0, ICON_SIZE * s - 1, ICON_SIZE * s - 1], fill=255)

    def play(d, s):
        # Shifted right of centre so it looks optically centred in the disc
        rounded_triangle(d, s, [(c - 6, c - 9), (c + 9, c), (c - 6, c + 9)], 1.5)

    def pause(d, s):
        for x in (c - 6.5, c + 1.5):
            d.rounded_rectangle([x * s, (c - 8) * s, (x + 5) * s - 1, (c + 8) * s - 1], radius=1.5 * s, fill=255)

    half_h = 11  # glyph is 22 px tall
    bar_w = 4

    def next_track(d, s):
        rounded_triangle(d, s, [(c - 10, c - half_h), (c + 6, c), (c - 10, c + half_h)], 1.5)
        d.rounded_rectangle([(c + 6) * s, (c - half_h) * s, (c + 6 + bar_w) * s - 1, (c + half_h) * s - 1],
                            radius=1.5 * s, fill=255)

    def previous_track(d, s):
        rounded_triangle(d, s, [(c + 10, c - half_h), (c - 6, c), (c + 10, c + half_h)], 1.5)
        d.rounded_rectangle([(c - 6 - bar_w) * s, (c - half_h) * s, (c - 6) * s - 1, (c + half_h) * s - 1],
                            radius=1.5 * s, fill=255)

    def star_points(s, outer=11.5, inner=4.9):
        points = []
        for i in range(10):
            r = outer if i % 2 == 0 else inner
            a = math.pi * i / 5 - math.pi / 2  # first point straight up
            points.append(((c + r * math.cos(a)) * s, (c + 0.8 + r * math.sin(a)) * s))
        return points

    # Lock on the Spotify page of the menu: filled = the locked device,
    # outline = tap to lock. Only the middle STAR rows hold the glyph.
    def star(d, s):
        points = star_points(s)
        d.polygon(points, fill=255)
        d.line(points + [points[0]], fill=255, width=round(1.4 * s), joint="curve")

    def star_outline(d, s):
        points = star_points(s, 10.8, 4.6)
        d.line(points + [points[0], points[1]], fill=255, width=round(1.8 * s), joint="curve")

    return {
        "ICON_DISC": disc,
        "ICON_PLAY": play,
        "ICON_PAUSE": pause,
        "ICON_NEXT": next_track,
        "ICON_PREVIOUS": previous_track,
        "ICON_STAR": star,
        "ICON_STAR_OUTLINE": star_outline,
    }


def icon_masks():
    return [(name, render_mask(draw)) for name, draw in icon_drawers().items()]


def c_array(lines, c_name, data):
    lines.append("const uint8_t %s[] PROGMEM = {" % c_name)
    for i in range(0, len(data), 24):
        lines.append("  " + ",".join("0x%02X" % b for b in data[i : i + 24]) + ",")
    lines.append("};")
    lines.append("")


def build_web_font():
    """Jost as a WOFF web font (zlib, so no brotli needed): Latin-1 plus a
    few punctuation marks, variable weight limited to WEB_WEIGHTS. ~20 KB."""
    chars = [c for c in TEXT_CHARS if c < 0x100 or c >= 0x2000]
    font = TTFont(str(TTF), lazy=False)  # lazy loading breaks subsetting gvar
    options = subset.Options()
    options.layout_features = ["kern", "liga"]
    options.notdef_outline = True
    subsetter = subset.Subsetter(options)
    subsetter.populate(unicodes=chars)
    subsetter.subset(font)
    font = instancer.instantiateVariableFont(font, {"wght": WEB_WEIGHTS})
    font.flavor = "woff"
    font.recalcTimestamp = False  # keep the source date, so the output is reproducible
    out = io.BytesIO()
    font.save(out)
    return out.getvalue()


def write_web_assets():
    data = build_web_font()
    lines = [
        "// Generated by scripts/generate_ui_assets.py - do not edit.",
        "// Jost (https://github.com/indestructible-type/Jost) as a WOFF web font,",
        "// Copyright 2020 The Jost Project Authors.",
        "// Licensed under the SIL Open Font License 1.1, see fonts/Jost/OFL.txt.",
        "#pragma once",
        "#include <pgmspace.h>",
        "",
        "// Weights %d-%d (variable), Latin-1" % WEB_WEIGHTS,
        "#define JOST_WOFF_LENGTH %d" % len(data),
    ]
    c_array(lines, "JOST_WOFF", data)
    WEB_OUTPUT.write_text("\n".join(lines), encoding="utf-8")
    print("JOST_WOFF: %d bytes" % len(data))
    print("wrote", WEB_OUTPUT)


def main():
    cmap = TTFont(str(TTF)).getBestCmap()
    lines = [
        "// Generated by scripts/generate_ui_assets.py - do not edit.",
        "// Glyphs rendered from Jost (https://github.com/indestructible-type/Jost),",
        "// Copyright 2020 The Jost Project Authors.",
        "// Licensed under the SIL Open Font License 1.1, see fonts/Jost/OFL.txt.",
        "#pragma once",
        "#include <pgmspace.h>",
        "",
    ]
    for c_name, weight, size, chars in FONTS:
        data, count = build_vlw(weight, size, chars, cmap)
        print("%s: weight %d, %dpx, %d glyphs, %d bytes" % (c_name, weight, size, count, len(data)))
        lines.append("// Jost weight %d, %d px, %d glyphs" % (weight, size, count))
        c_array(lines, c_name, data)

    lines.append("// Control icons: %dx%d 8-bit alpha masks" % (ICON_SIZE, ICON_SIZE))
    lines.append("#define UI_ICON_SIZE %d" % ICON_SIZE)
    for c_name, data in icon_masks():
        c_array(lines, c_name, data)
    OUTPUT.write_text("\n".join(lines), encoding="utf-8")
    print("wrote", OUTPUT)

    write_web_assets()


if __name__ == "__main__":
    main()
