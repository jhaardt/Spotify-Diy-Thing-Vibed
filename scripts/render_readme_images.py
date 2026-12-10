"""Render the README / flasher page pictures of the device screens.

Draws the player (landscape and portrait), the settings menu and the
screensaver with the firmware's layout, colours, Jost fonts and icons, on a
drawing of the real board (in_board) or in the snap case (in_case). Cover art and track names are made up, so the
pictures don't show anyone's album art.

Usage:
    pip install pillow fonttools
    python scripts/render_readme_images.py

Writes images/player.png, portrait.png, settings.png, screensaver.png
(Shapes), arcade.png, memory.png, screensaver-settings.png, touch.png (touch
zones) and back.png (back of the board: where BOOT and RST are), plus
images/readme/: the README's title card,
section headings, setup steps and install button in the look of the menu
and the setup web pages (GitHub doesn't allow CSS or fonts in a README).
Keep the numbers here in step with cheapYellowLCD.h (PlayerLayout, menu)
screensaver.h, arcadeScreensaver.h and memoryScreensaver.h when the UI changes.
"""

import math
import random
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
from generate_ui_assets import ICON_SIZE, TTF, icon_drawers  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "images"

SCALE = 3  # output pixels per display pixel
SS = 3     # extra supersampling, everything is drawn at SCALE * SS
R = SCALE * SS

# Colours from cheapYellowLCD.h
INK = (0, 0, 0)
PAPER = (245, 241, 230)
RED = (221, 51, 38)
YELLOW = (244, 190, 30)
TRACK = (48, 48, 48)
MUTED = (150, 146, 138)

# (weight, size) from generate_ui_assets.FONTS
FONT_SPECS = {"title": (500, 19), "body": (400, 15), "time": (500, 14), "big": (500, 56)}


class UiFont:
    """A Jost font placed like TFT_eSPI places its smooth fonts: the text top
    is maxAscent ("d") above the baseline, the height is ascent + descent."""

    def __init__(self, weight, size):
        self.font = ImageFont.truetype(str(TTF), size * R)
        self.font.set_variation_by_axes([weight])
        self.ascent = -self.font.getbbox("d", anchor="ls")[1]
        self.descent = max(self.font.getbbox(chr(c), anchor="ls")[3] for c in range(0x21, 0x7F))
        self.height = self.ascent + self.descent


FONTS = {name: UiFont(*spec) for name, spec in FONT_SPECS.items()}
ICONS = icon_drawers()


def px(v):
    return round(v * R)


class Screen:
    def __init__(self, width, height):
        self.w = width
        self.h = height
        self.image = Image.new("RGB", (px(width), px(height)), INK)
        self.draw = ImageDraw.Draw(self.image)

    def rect(self, x, y, w, h, color):
        self.draw.rectangle([px(x), px(y), px(x + w) - 1, px(y + h) - 1], fill=color)

    def round_rect(self, x, y, w, h, r, color):
        self.draw.rounded_rectangle([px(x), px(y), px(x + w) - 1, px(y + h) - 1], radius=px(r), fill=color)

    def text(self, font_name, text, x, y, color, datum="TL"):
        f = FONTS[font_name]
        width = f.font.getlength(text)
        left = px(x)
        top = px(y)
        if datum[1] == "C":
            left -= width / 2
        elif datum[1] == "R":
            left -= width
        if datum[0] == "M":
            top -= f.height // 2
        self.draw.text((left, top + f.ascent), text, font=f.font, fill=color, anchor="ls")

    def circle(self, cx, cy, r, color):
        self.draw.ellipse([px(cx - r), px(cy - r), px(cx + r) - 1, px(cy + r) - 1], fill=color)

    def icon(self, name, cx, cy, color):
        mask = Image.new("L", (px(ICON_SIZE), px(ICON_SIZE)), 0)
        ICONS[name](ImageDraw.Draw(mask), R)
        self.image.paste(color, (px(cx - ICON_SIZE / 2), px(cy - ICON_SIZE / 2)), mask)

    def paste(self, image, x, y, w, h):
        self.image.paste(image.resize((px(w), px(h)), Image.LANCZOS), (px(x), px(y)))

    def result(self):
        return self.image.resize((self.w * SCALE, self.h * SCALE), Image.LANCZOS)


# ---- Made-up cover art (flat, geometric) ----

def cover_art(variant, size=600):
    img = Image.new("RGB", (size, size))
    d = ImageDraw.Draw(img)
    u = size / 12
    if variant == 0:
        d.rectangle([0, 0, size, size], fill=(236, 228, 210))
        d.ellipse([2 * u, 1.5 * u, 9 * u, 8.5 * u], fill=(221, 51, 38))
        d.rectangle([0, 8 * u, size, 9.2 * u], fill=(20, 20, 20))
        d.pieslice([6 * u, 6 * u, 14 * u, 14 * u], 180, 270, fill=(244, 190, 30))
        d.rectangle([1 * u, 9.9 * u, 5 * u, 10.5 * u], fill=(20, 20, 20))
    elif variant == 1:
        d.rectangle([0, 0, size, size], fill=(28, 52, 110))
        for i, c in enumerate([(244, 190, 30), (236, 228, 210), (221, 51, 38)]):
            d.ellipse([(2 + i * 2.5) * u, (2 + i * 2.5) * u, (6 + i * 2.5) * u, (6 + i * 2.5) * u], fill=c)
        d.line([0, 11 * u, size, 1 * u], fill=(236, 228, 210), width=round(u * 0.35))
    elif variant == 2:
        d.rectangle([0, 0, size, size], fill=(244, 190, 30))
        d.polygon([(0, size), (size / 2, 2 * u), (size, size)], fill=(20, 20, 20))
        d.ellipse([7.5 * u, 1.5 * u, 10.5 * u, 4.5 * u], fill=(221, 51, 38))
    else:
        d.rectangle([0, 0, size, size], fill=(221, 51, 38))
        for i in range(6):
            d.rectangle([i * 2 * u, 0, i * 2 * u + u, size], fill=(236, 228, 210) if i % 2 else (190, 38, 30))
        d.ellipse([3 * u, 3 * u, 9 * u, 9 * u], fill=(20, 20, 20))
        d.ellipse([5 * u, 5 * u, 7 * u, 7 * u], fill=(236, 228, 210))
    return img


COVER_PALETTES = [((28, 52, 110), (244, 190, 30), (236, 228, 210)), ((30, 120, 90), (236, 228, 210), (20, 20, 20)),
                  ((120, 40, 120), (244, 160, 60), (236, 228, 210)), ((236, 228, 210), (28, 52, 110), (221, 51, 38)),
                  ((20, 20, 20), (221, 51, 38), (244, 190, 30)), ((90, 160, 200), (20, 20, 20), (236, 228, 210)),
                  ((200, 90, 60), (40, 40, 60), (244, 210, 150)), ((60, 60, 60), (30, 215, 96), (236, 228, 210))]


def made_up_cover(n, size=300):
    """Covers for the screensavers: the four above, then more from COVER_PALETTES."""
    if n < 4:
        return cover_art(n, size)
    rng = random.Random(n * 31)
    bg, a, b = COVER_PALETTES[(n - 4) % len(COVER_PALETTES)]
    img = Image.new("RGB", (size, size), bg)
    d = ImageDraw.Draw(img)
    u = size / 12
    kind = n % 3
    if kind == 0:   # stripes and a disc
        for i in range(0, 12, 3):
            d.rectangle([0, i * u, size, (i + 1.2) * u], fill=a)
        d.ellipse([3 * u, 3 * u, 9 * u, 9 * u], fill=b)
    elif kind == 1:  # stacked triangles
        for i in range(3):
            top = (2 + i * 3) * u
            d.polygon([(rng.uniform(1, 4) * u, top + 3 * u), (6 * u, top), (rng.uniform(8, 11) * u, top + 3 * u)],
                      fill=a if i % 2 else b)
    else:           # quarter circles
        d.pieslice([-6 * u, -6 * u, 8 * u, 8 * u], 0, 90, fill=a)
        d.pieslice([4 * u, 4 * u, 18 * u, 18 * u], 180, 270, fill=b)
    return img


# ---- Screens ----

LANDSCAPE = dict(width=320, height=240, buttonY=75, buttonLeftX=40, buttonRightX=280, barY=156,
                 lineY=(176, 199, 217))
PORTRAIT = dict(width=240, height=320, buttonY=184, buttonLeftX=60, buttonRightX=180, barY=214,
                lineY=(240, 263, 281))


def format_time(seconds):
    return "%d:%02d" % (seconds // 60, seconds % 60)


def player(layout, cover, title, artist, album, progress, duration):
    s = Screen(layout["width"], layout["height"])
    center = s.w / 2
    s.paste(cover, center - 75, 0, 150, 150)
    s.icon("ICON_PREVIOUS", layout["buttonLeftX"], layout["buttonY"], PAPER)
    s.icon("ICON_NEXT", layout["buttonRightX"], layout["buttonY"], PAPER)

    # Progress bar: pill, filled part in paper, label switching colour at the fill end
    bar_x, bar_y, bar_w, bar_h = 20, layout["barY"], s.w - 40, 16
    fill = bar_w * progress / duration
    s.round_rect(bar_x, bar_y, bar_w, bar_h, bar_h / 2, TRACK)
    filled = Image.new("RGB", s.image.size, INK)
    ImageDraw.Draw(filled).rounded_rectangle(
        [px(bar_x), px(bar_y), px(bar_x + bar_w) - 1, px(bar_y + bar_h) - 1], radius=px(bar_h / 2), fill=PAPER)
    clip = (px(bar_x), px(bar_y), px(bar_x + fill), px(bar_y + bar_h))
    s.image.paste(filled.crop(clip), clip[:2])

    label = "%s / %s" % (format_time(progress), format_time(duration))
    text_y = bar_y + (bar_h - FONTS["time"].height / R) / 2 + 1
    on_track = s.image.copy()
    s.text("time", label, center, text_y, INK, "TC")          # on the filled part
    track_layer = Screen(s.w, s.h)
    track_layer.image = on_track
    track_layer.draw = ImageDraw.Draw(on_track)
    track_layer.text("time", label, center, text_y, PAPER, "TC")  # on the empty track
    right = (px(bar_x + fill), px(bar_y), px(bar_x + bar_w), px(bar_y + bar_h))
    s.image.paste(on_track.crop(right), right[:2])

    fonts = ("title", "body", "body")
    colors = (PAPER, PAPER, MUTED)
    for text, y, f, c in zip((title, artist, album), layout["lineY"], fonts, colors):
        s.text(f, text, center, y, c, "TC")
    return s.result()


def settings_menu():
    s = Screen(320, 240)
    s.text("title", "Settings", 16, 12, PAPER)
    s.rect(16, 38, 40, 4, RED)
    s.round_rect(s.w - 88, 6, 80, 34, 17, TRACK)
    s.text("body", "Close", s.w - 48, 23, PAPER, "MC")

    tiles = [("Spotify", "Living room"), ("WiFi", "Setup page"), ("Screen", "Landscape"),
             ("Screensaver", "Random, 6 min")]
    cell_w = (s.w - 16) // 2
    footer = 18  # MAIN_FOOTER_H: build time under the tiles
    cell_h = (s.h - 48 - 4 - footer) // 2
    for i, (title, value) in enumerate(tiles):
        x = 8 + (i % 2) * cell_w
        y = 48 + (i // 2) * cell_h
        s.round_rect(x + 4, y + 4, cell_w - 8, cell_h - 8, 10, TRACK)
        mid = y + cell_h // 2
        s.text("title", title, x + cell_w // 2, mid - 10, PAPER, "MC")
        s.text("body", value, x + cell_w // 2, mid + 14, YELLOW, "MC")
    s.text("body", "Built 2026-12-08 14:05", s.w / 2, s.h - footer / 2 - 2, MUTED, "MC")
    return s.result()


MENU_TOP = 48


def devices_page():
    """Settings > Spotify (drawDevicePage): one row per device, the star locks it, "Log in again" below."""
    s = Screen(320, 240)
    s.text("title", "Spotify", 16, 12, PAPER)
    s.rect(16, 38, 40, 4, RED)
    s.round_rect(s.w - 88, 6, 80, 34, 17, TRACK)
    s.text("body", "Back", s.w - 48, 23, PAPER, "MC")

    row_h = 40  # DEVICE_ROW_H
    x, w = 16, s.w - 32
    rows = [  # name, name colour, state, state colour, locked
        ("Living room", YELLOW, "", MUTED, True),
        ("Desktop PC", PAPER, "Playing", GREEN, False),
        ("Phone", PAPER, "", MUTED, False),
    ]
    for i, (name, name_color, state, state_color, locked) in enumerate(rows):
        y = MENU_TOP + 2 + i * row_h
        mid = y + row_h / 2
        s.round_rect(x, y + 3, w, row_h - 6, 10, TRACK)
        s.text("body", name, x + 14, mid, name_color, "ML")
        if state:
            s.text("body", state, x + w - 48, mid, state_color, "MR")  # LOCK_ZONE_W
        s.icon("ICON_STAR" if locked else "ICON_STAR_OUTLINE", x + w - 24, mid, YELLOW if locked else MUTED)

    top = s.h - 40 - 8  # loginButtonTop
    s.round_rect(16, top, s.w - 32, 40, 12, TRACK)
    s.text("body", "Log in again", 30, top + 20, PAPER, "ML")
    s.text("body", "restarts", s.w - 30, top + 20, MUTED, "MR")
    return s.result()


STYLE_NAMES = ("Shapes", "Arcade", "Memory", "Random")


def screensaver_page(chosen=3, seconds=360, enabled=True):
    """Settings > Screensaver (drawScreensaverControls): on/off row, - delay +, looks bar."""
    s = Screen(320, 240)
    s.text("title", "Screensaver", 16, 12, PAPER)
    s.rect(16, 38, 40, 4, RED)
    s.round_rect(s.w - 88, 6, 80, 34, 17, TRACK)
    s.text("body", "Back", s.w - 48, 23, PAPER, "MC")

    row_top, row_bottom = MENU_TOP + 4, MENU_TOP + 40
    mid = (row_top + row_bottom) / 2
    s.round_rect(16, row_top, s.w - 32, row_bottom - row_top, 12, TRACK)
    s.text("body", "On" if enabled else "Off", 30, mid, PAPER if enabled else MUTED, "ML")
    sw, sh = 44, 24
    sx = s.w - 30 - sw
    s.round_rect(sx, mid - sh / 2, sw, sh, sh / 2, YELLOW if enabled else INK)
    knob = sx + sw - sh / 2 if enabled else sx + sh / 2
    s.circle(knob, mid, sh / 2 - 3, INK if enabled else MUTED)

    bar_top = s.h - 6 - 46
    bar_w = s.w - 32
    s.round_rect(16, bar_top, bar_w, 46, 12, TRACK)
    chosen_color = YELLOW if enabled else MUTED
    for i, name in enumerate(STYLE_NAMES):
        left = 16 + bar_w * i // 4
        right = 16 + bar_w * (i + 1) // 4
        if i == chosen:
            s.round_rect(left + 4, bar_top + 4, right - left - 8, 46 - 8, 9, chosen_color)
        s.text("body", name, (left + right) / 2, bar_top + 23, INK if i == chosen else PAPER, "MC")

    center_y = row_bottom + (bar_top - row_bottom) // 2 - 8
    for i, symbol in enumerate("-+"):
        bx = s.w / 2 + (105 if i else -105)
        s.circle(bx, center_y, 28, TRACK)
        s.text("big", symbol, bx, center_y + 2, PAPER if enabled else MUTED, "MC")
    value, unit = (str(seconds), "sec") if seconds < 60 else (str(seconds // 60), "min")
    s.text("big", value, s.w / 2, center_y, YELLOW if enabled else MUTED, "MC")
    s.text("body", unit, s.w / 2, center_y + 34, PAPER if enabled else MUTED, "TC")
    return s.result()


GREEN = (30, 215, 96)
CANNON_RIM = (16, 104, 49)


def play_button(s, cx, cy, r, rim, fill, tri):
    """The arcade's cannon and lives: green disc, black triangle pointing up."""
    if rim:
        s.circle(cx, cy, r, rim)
        r -= 2
    s.circle(cx, cy, r, fill)
    w, top, base = tri
    s.draw.polygon([(px(cx - w), px(cy + base)), (px(cx + w), px(cy + base)), (px(cx), px(cy - top))], fill=INK)


def arcade(seed=4):
    """One frame of arcadeScreensaver.h: 5 x 3 covers of 32 px marching, the
    play-button cannon shooting, a burst where a cover was hit, score line."""
    rng = random.Random(seed)
    s = Screen(320, 240)
    for _ in range(40):  # stars
        level = rng.choice((40, 60, 90))
        x, y = rng.randrange(320), rng.randrange(22, 240)
        s.rect(x, y, 1, 1, (level,) * 3)

    cell, gap_x, gap_y = 32, 12, 10
    formation_x, formation_y = 38, 28
    dead = {3, 11, 13}
    hit = 7  # exploding this frame
    for c in range(15):
        column, row = c % 5, c // 5
        x = formation_x + column * (cell + gap_x)
        y = formation_y + row * (cell + gap_y) + 2 * math.sin(1.3 + column * 0.9)
        if c in dead:
            continue
        if c == hit:
            for _ in range(36):
                a = rng.uniform(0, 2 * math.pi)
                d = rng.uniform(2, 22)
                size = rng.choice((2, 3))
                color = rng.choice((YELLOW, RED, PAPER, (236, 140, 40)))
                s.rect(x + 16 + math.cos(a) * d, y + 16 + math.sin(a) * d * 0.8, size, size, color)
            continue
        s.paste(made_up_cover(c % 10), x, y, cell, cell)

    cannon_x, cannon_y = 150, 240 - 8 - 14
    s.rect(cannon_x - 1, 150, 2, 8, YELLOW)                      # shots
    s.rect(cannon_x - 1, 196, 2, 8, YELLOW)
    s.rect(245 - 1, 128, 3, 6, RED)                              # bombs
    s.rect(92 - 1, 172, 3, 6, RED)
    play_button(s, cannon_x, cannon_y, 14, CANNON_RIM, GREEN, (7, 8, 5))

    # Score line
    s.text("body", "Score", 8, 10, MUTED, "ML")
    score_x = 8 + FONTS["body"].font.getlength("Score") / R + 6
    s.text("time", "1250", score_x, 10, PAPER, "ML")
    lives_left = 320 - 8 - 3 * 18
    center = (112 + lives_left - 4) / 2
    label_w = FONTS["body"].font.getlength("Wave") / R
    wave_x = center - (label_w + 6 + 16) / 2
    s.text("body", "Wave", wave_x, 10, MUTED, "ML")
    s.text("time", "3", wave_x + label_w + 6, 10, MUTED, "ML")
    for i in range(3):
        cx = lives_left + 9 + i * 18
        if i < 2:
            play_button(s, cx, 10, 7, None, GREEN, (3, 4, 2))
        else:
            s.circle(cx, 10, 7, TRACK)
    return s.result()


def darken(image, factor):
    return image.point(lambda v: int(v * factor))


def memory():
    """One moment of memoryScreensaver.h: 12 cards of 75 px, the backs a
    darkened cover, two pairs found, one card turning."""
    s = Screen(320, 240)
    card = 75
    gap_x, gap_y = (320 - 4 * card) // 5, (240 - 3 * card) // 4
    back = darken(made_up_cover(5, card * R), 115 / 256)
    faces = [0, 3, 2, 5, 1, 4, 3, 0, 4, 1, 5, 2]          # cover per card (pairs)
    up = {0, 7, 1, 6, 9}                                    # pairs 0 and 3 found, 9 turned
    turning = 4                                              # halfway through its flip
    for i in range(12):
        x = gap_x + (i % 4) * (card + gap_x)
        y = gap_y + (i // 4) * (card + gap_y)
        if i == turning:
            w = round(card * 0.42)
            squashed = darken(made_up_cover(faces[i] + 6, card * R), (140 + 116 * 0.42) / 256)
            s.paste(squashed, x + (card - w) / 2, y, w, card)
        elif i in up:
            s.paste(made_up_cover(faces[i] + 6, card * R), x, y, card, card)
        else:
            s.paste(back, x, y, card, card)
    return s.result()


def screensaver(seed=7):
    """One frame: drifting triangles, three covers, the web between them."""
    rng = random.Random(seed)
    w, h = 320, 240
    nodes = []  # (corners, fade)

    shapes = []
    for _ in range(10):
        x, y = rng.uniform(10, w - 10), rng.uniform(10, h - 10)
        size = rng.uniform(14, 60) * rng.uniform(0.55, 1.0)
        angle = rng.uniform(0, 2 * math.pi)
        corners = []
        for k in range(3):
            a = angle + k * 2 * math.pi / 3 + rng.uniform(-0.7, 0.7)
            r = size * rng.uniform(0.45, 1.0)
            corners.append((x + math.cos(a) * r, y + math.sin(a) * r))
        shade = rng.choice((245, 210, 165, 120))
        fade = rng.uniform(0.6, 1.0)
        shapes.append((corners, shade, rng.random() < 0.45, fade))
        nodes.append(((x, y), corners, fade))

    covers = []
    spots = [(70, 70), (245, 80), (170, 175)]
    for i, (x, y) in enumerate(spots):
        x += rng.uniform(-15, 15)
        y += rng.uniform(-12, 12)
        size = rng.uniform(34, 46)
        angle = rng.uniform(-0.6, 0.6)
        ux, uy = math.cos(angle) * size * rng.uniform(0.85, 1.15), math.sin(angle) * size
        shear = rng.uniform(-0.3, 0.3)
        vx, vy = -uy + ux * shear, ux * rng.uniform(0.85, 1.15) + uy * shear
        corners = [(x - ux - vx, y - uy - vy), (x + ux - vx, y + uy - vy), (x + ux + vx, y + uy + vy),
                   (x - ux + vx, y - uy + vy)]
        covers.append((corners, cover_art(i + 1)))
        nodes.append(((x, y), corners, 1.0))

    s = Screen(w, h)
    # Web: nearest corners of every pair closer than LINK_DISTANCE
    for i in range(len(nodes)):
        for j in range(i + 1, len(nodes)):
            (ax, ay), ac, af = nodes[i]
            (bx, by), bc, bf = nodes[j]
            d = math.dist((ax, ay), (bx, by))
            if d >= 210:
                continue
            level = int(150 * (1 - d / 210) * min(af, bf))
            if level < 18:
                continue
            ca = min(ac, key=lambda c: math.dist(c, (bx, by)))
            cb = min(bc, key=lambda c: math.dist(c, (ax, ay)))
            s.draw.line([px(ca[0]), px(ca[1]), px(cb[0]), px(cb[1])], fill=(level,) * 3, width=px(1))

    for corners, cover in covers:
        quad_w, quad_h = s.image.size
        # Map output -> cover pixels with the inverse affine transform of the parallelogram
        (x0, y0), (x1, y1), _, (x3, y3) = [(px(cx), px(cy)) for cx, cy in corners]
        ax, ay, bx, by = x1 - x0, y1 - y0, x3 - x0, y3 - y0
        det = ax * by - ay * bx
        size = cover.width
        inv = (by / det * size, -bx / det * size, 0, -ay / det * size, ax / det * size, 0)
        data = (inv[0], inv[1], -(inv[0] * x0 + inv[1] * y0), inv[3], inv[4], -(inv[3] * x0 + inv[4] * y0))
        warped = cover.transform((quad_w, quad_h), Image.AFFINE, data, Image.BILINEAR)
        mask = Image.new("L", (quad_w, quad_h), 0)
        ImageDraw.Draw(mask).polygon([(px(cx), px(cy)) for cx, cy in corners], fill=255)
        s.image.paste(warped, (0, 0), mask)

    for corners, shade, filled, fade in shapes:
        level = int(shade * fade)
        points = [(px(cx), px(cy)) for cx, cy in corners]
        if filled:
            s.draw.polygon(points, fill=(level,) * 3)
        else:
            s.draw.line(points + [points[0]], fill=(level,) * 3, width=px(1.5), joint="curve")
    return s.result()


# ---- Glass and backlight, shared by both looks ----

def backlit(screen):
    """A backlit LCD's black is a very dark blue-grey, not pure black."""
    return screen.convert("RGB").point([round(9 + v * 0.965) for v in range(256)] +
                                       [round(11 + v * 0.96) for v in range(256)] +
                                       [round(15 + v * 0.95) for v in range(256)])


def add_sheen(image, x, y, w, h):
    """A soft diagonal reflection and a bright top edge on glass at x, y, w, h."""
    # Drawn twice as large, tilted, then cut from the middle: no hard edges
    sheen = _gradient((w * 2, h * 2), [(0, 30), (0.38, 26), (0.5, 9), (0.6, 0), (1, 0)], horizontal=True)
    sheen = sheen.rotate(-22, resample=Image.BICUBIC).crop((w // 2, h // 2, w // 2 + w, h // 2 + h))
    sheen = sheen.filter(ImageFilter.GaussianBlur(4 * SCALE))
    band = Image.new("RGBA", (w, h), (255, 255, 255, 0))
    band.putalpha(sheen)
    image.alpha_composite(band, (x, y))
    image.alpha_composite(Image.new("RGBA", (w, max(1, SCALE)), (255, 255, 255, 70)), (x, y + round(0.6 * SCALE)))


# ---- Case ----

def in_case(screen, portrait=False):
    """The screen in a black case like the CYD snap case: thin bezel on three
    sides, a wider textured block over the board on the fourth."""
    if portrait:
        screen = screen.rotate(90, expand=True)  # draw the case in landscape, turn it back at the end
    sw, sh = screen.size
    u = SCALE
    left, right, top, bottom = 22 * u, 80 * u, 19 * u, 19 * u
    w, h = sw + left + right, sh + top + bottom
    radius = 18 * u

    big = 2  # supersampling for the case outline
    mask = Image.new("L", (w * big, h * big), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, w * big - 1, h * big - 1], radius=radius * big, fill=255)
    mask = mask.resize((w, h), Image.LANCZOS)

    case = Image.new("RGB", (w, h), (22, 22, 22))
    d = ImageDraw.Draw(case)
    # Fine texture on the board cover, a groove between it and the screen part
    rng = random.Random(1)
    block_x = left + sw + 6 * u
    noise = Image.new("L", (w - block_x, h))
    noise.putdata([rng.randint(14, 40) for _ in range((w - block_x) * h)])
    noise = noise.filter(ImageFilter.GaussianBlur(0.6))
    case.paste(Image.merge("RGB", (noise, noise, noise)), (block_x, 0))
    d.rectangle([block_x - 2 * u, 0, block_x - 1, h], fill=(12, 12, 12))
    # Screen recess
    d.rectangle([left - 3 * u, top - 3 * u, left + sw + 3 * u - 1, top + sh + 3 * u - 1], fill=(8, 8, 8))
    case.paste(backlit(screen), (left, top))

    # Light rim so the case stands out on dark backgrounds too
    rim = Image.new("L", (w * big, h * big), 0)
    ImageDraw.Draw(rim).rounded_rectangle([0, 0, w * big - 1, h * big - 1], radius=radius * big,
                                          outline=255, width=2 * u * big // 2)
    rim = rim.resize((w, h), Image.LANCZOS)
    case.paste((58, 58, 58), (0, 0), rim)

    result = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    result.paste(case, (0, 0), mask)
    add_sheen(result, left - 3 * u, top - 3 * u, sw + 6 * u, sh + 6 * u)
    if portrait:
        result = result.rotate(-90, expand=True)
    return on_canvas(result, portrait)


# ---- Bare board ----
#
# Proportions of the real ESP32-2432S028R, front side, landscape with the USB
# end on the right (1 mm = 320 / 57.6 display pixels): PCB 86 x 50 mm with
# rounded corners and 3.2 mm mounting holes 4 mm from the edges; the touch
# glass with the LCD covers the middle 68.7 mm (full height); the LCD sits
# 3 mm from the left of the glass and has its wide border (ribbon side,
# ~8 mm) on the right; PCB shows only on the two end strips, the left one
# with the microSD slot and a small part, the right one with a few SMD parts.

MM = 320 / 57.6
BOARD_W, BOARD_H = 86 * MM, 50 * MM
STRIP_LEFT, STRIP_RIGHT = 8.8 * MM, 8.5 * MM
ACTIVE_X = STRIP_LEFT + 3.0 * MM       # left edge of the display area
ACTIVE_Y = (BOARD_H - 240) / 2
CANVAS_PAD = 16                         # room for the shadow (display pixels)
CANVAS_W, CANVAS_H = BOARD_W + 2 * CANVAS_PAD, BOARD_H + 2 * CANVAS_PAD


def _gradient(size, stops, horizontal=False):
    """L image with a linear ramp through (position 0..1, value) stops."""
    w, h = size
    n = w if horizontal else h
    values = []
    for i in range(n):
        t = i / max(1, n - 1)
        for (t0, v0), (t1, v1) in zip(stops, stops[1:]):
            if t0 <= t <= t1:
                values.append(round(v0 + (v1 - v0) * (t - t0) / max(1e-6, t1 - t0)))
                break
    line = Image.new("L", (n, 1))
    line.putdata(values)
    return line.resize((w, h)) if horizontal else line.rotate(-90, expand=True).resize((w, h))


def on_canvas(device, portrait=False):
    """Centres a device picture on the shared canvas and adds a soft shadow."""
    cw, ch = round(CANVAS_W * SCALE), round(CANVAS_H * SCALE)
    if portrait:
        cw, ch = ch, cw
    canvas = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    x = (cw - device.width) // 2
    y = (ch - device.height) // 2
    shadow = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    alpha = device.getchannel("A").point(lambda a: a * 0.45)
    shadow.paste((0, 0, 0, 255), (x, y + 4 * SCALE), alpha)
    shadow = shadow.filter(ImageFilter.GaussianBlur(6 * SCALE))
    canvas.alpha_composite(shadow)
    canvas.alpha_composite(device, (x, y))
    return canvas


def in_board(screen, portrait=False):
    """The screen on a bare Cheap Yellow Display, drawn after the real board."""
    if portrait:
        screen = screen.rotate(90, expand=True)  # the board is drawn in landscape, turned at the end
    big = 2
    k = SCALE * big                     # px per display pixel while drawing
    W, H = round(BOARD_W * k), round(BOARD_H * k)

    def p(v):
        return round(v * k)

    def mm(v):
        return v * MM

    board = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(board)

    # PCB: yellow solder mask, slightly darker rim, soft light from the top
    d.rounded_rectangle([0, 0, W - 1, H - 1], radius=p(mm(3)), fill=(222, 178, 20))
    d.rounded_rectangle([p(1), p(1), W - 1 - p(1), H - 1 - p(1)], radius=p(mm(3)) - p(1), fill=(246, 204, 38))
    light = _gradient((W, H), [(0, 40), (0.5, 0), (1, 0)])
    board.paste((255, 255, 235), (0, 0), Image.composite(light, Image.new("L", (W, H), 0), board.getchannel("A")))

    # Faint copper traces and vias under the mask on the end strips
    rng = random.Random(3)
    trace = (232, 188, 30)
    for x0, x1 in ((mm(1.5), STRIP_LEFT - mm(1)), (BOARD_W - STRIP_RIGHT + mm(1), BOARD_W - mm(1.5))):
        for _ in range(7):
            y = rng.uniform(mm(9), BOARD_H - mm(9))
            xa = rng.uniform(x0, x1)
            d.line([p(xa), p(y), p(xa), p(y + rng.uniform(mm(3), mm(10)))], fill=trace, width=p(0.9))
        for _ in range(6):
            cx, cy = rng.uniform(x0, x1), rng.uniform(mm(10), BOARD_H - mm(10))
            d.ellipse([p(cx - 1.6), p(cy - 1.6), p(cx + 1.6), p(cy + 1.6)], fill=(190, 150, 30))
            d.ellipse([p(cx - 0.7), p(cy - 0.7), p(cx + 0.7), p(cy + 0.7)], fill=(70, 55, 20))

    # Mounting holes: tinned ring with a little shading, see-through hole
    for cx, cy in [(mm(4), mm(4)), (mm(4), BOARD_H - mm(4)), (BOARD_W - mm(4), mm(4)),
                   (BOARD_W - mm(4), BOARD_H - mm(4))]:
        r_ring, r_hole = mm(2.9), mm(1.6)
        d.ellipse([p(cx - r_ring), p(cy - r_ring), p(cx + r_ring), p(cy + r_ring)], fill=(176, 170, 150))
        d.ellipse([p(cx - r_ring + 1), p(cy - r_ring + 1), p(cx + r_ring - 1.5), p(cy + r_ring - 1.5)],
                  fill=(214, 210, 192))
        d.ellipse([p(cx - r_hole), p(cy - r_hole), p(cx + r_hole), p(cy + r_hole)], fill=(0, 0, 0, 0))

    # Left strip: microSD slot (black, sticks out a little at the edge) and a small part
    sd = [p(-mm(0.6)), p(BOARD_H * 0.31), p(STRIP_LEFT - mm(2.2)), p(BOARD_H * 0.69)]
    d.rounded_rectangle(sd, radius=p(1.5), fill=(26, 26, 28))
    d.rounded_rectangle([sd[0] + p(1.2), sd[1] + p(1.2), sd[2] - p(1.2), sd[3] - p(1.2)], radius=p(1),
                        fill=(38, 38, 42))
    for i, mark_y in enumerate((0.38, 0.47, 0.56)):
        d.rectangle([p(mm(2.2)), p(BOARD_H * mark_y), p(mm(2.2) + 7 - i * 1.5), p(BOARD_H * mark_y + 2.2)],
                    fill=(200, 200, 196))
    part_x, part_y = mm(3.6), BOARD_H * 0.77
    d.rectangle([p(part_x - 3.5), p(part_y - 6), p(part_x + 3.5), p(part_y + 6)], fill=(232, 228, 218))
    for dy in (-6, 4):
        d.rectangle([p(part_x - 3.5), p(part_y + dy), p(part_x + 3.5), p(part_y + dy + 2)], fill=(196, 120, 50))

    # Right strip: a few 0603 parts and pads
    rx = BOARD_W - STRIP_RIGHT / 2
    for i, py in enumerate((BOARD_H * 0.40, BOARD_H * 0.50, BOARD_H * 0.60)):
        body = (40, 36, 34) if i != 1 else (150, 112, 70)
        d.rectangle([p(rx - 2.4), p(py - 4.5), p(rx + 2.4), p(py + 4.5)], fill=(205, 205, 200))
        d.rectangle([p(rx - 2.4), p(py - 2.8), p(rx + 2.4), p(py + 2.8)], fill=body)
    for py in (BOARD_H * 0.30, BOARD_H * 0.70):
        d.rectangle([p(rx - 3.5), p(py - 1.6), p(rx + 3.5), p(py + 1.6)], fill=(200, 160, 70))

    # Touch glass over the LCD: clear, so its rim shows the PCB through it (amber)
    glass = [p(STRIP_LEFT), p(0.4), p(BOARD_W - STRIP_RIGHT), H - p(0.4)]
    d.rounded_rectangle(glass, radius=p(1.2), fill=(196, 150, 42))
    d.rounded_rectangle([glass[0] + p(1.2), glass[1] + p(1.2), glass[2] - p(1.2), glass[3] - p(1.2)],
                        radius=p(1), fill=(214, 168, 52))
    # LCD panel: metal frame line, then the black mask around the display area
    panel = [p(STRIP_LEFT + mm(0.9)), p(mm(1.0)), p(BOARD_W - STRIP_RIGHT - mm(1.6)), H - p(mm(1.0))]
    d.rectangle(panel, fill=(92, 92, 96))
    d.rectangle([panel[0] + p(1.4), panel[1] + p(1.4), panel[2] - p(1.4), panel[3] - p(1.4)], fill=(16, 17, 20))

    board = board.resize((round(BOARD_W * SCALE), round(BOARD_H * SCALE)), Image.LANCZOS)

    board.paste(backlit(screen), (round(ACTIVE_X * SCALE), round(ACTIVE_Y * SCALE)))

    add_sheen(board, round(STRIP_LEFT * SCALE), 0, round((BOARD_W - STRIP_LEFT - STRIP_RIGHT) * SCALE),
              round(BOARD_H * SCALE))

    if portrait:
        board = board.rotate(-90, expand=True)
    return on_canvas(board, portrait)


# ---- Back of the board (README "Using it": where BOOT and RST are) ----
#
# Laid out after a photo of the ESP32-2432S028R's back with the micro-USB
# port on the right edge: ESP32 module on the left with its antenna at the
# left edge, RST and BOOT side by side below it (RST nearer the edge), the
# microSD slot at the top in the middle, the CH340 USB chip at the top right.

def board_back():
    big = 2
    k = SCALE * big
    W, H = round(BOARD_W * k), round(BOARD_H * k)

    def p(v):          # display px -> drawing px
        return round(v * k)

    def m(v):          # mm -> drawing px
        return round(v * MM * k)

    def box(x0, y0, x1, y1):
        return [m(x0), m(y0), m(x1), m(y1)]

    board = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(board)
    d.rounded_rectangle([0, 0, W - 1, H - 1], radius=m(3), fill=(222, 178, 20))
    d.rounded_rectangle([p(1), p(1), W - 1 - p(1), H - 1 - p(1)], radius=m(3) - p(1), fill=(246, 204, 38))
    light = _gradient((W, H), [(0, 40), (0.5, 0), (1, 0)])
    board.paste((255, 255, 235), (0, 0), Image.composite(light, Image.new("L", (W, H), 0), board.getchannel("A")))

    # Copper traces under the mask
    trace = (232, 186, 28)
    traces = [[(25, 20), (36, 20), (38, 22), (60, 22)], [(25, 26), (34, 26), (37, 29), (37, 38), (50, 38)],
              [(25, 30), (31, 30), (33, 32), (33, 44), (52, 44)], [(56, 15), (56, 26), (60, 30), (72, 30)],
              [(62, 14), (62, 20), (66, 24), (76, 24)], [(72, 8), (78, 8), (80, 10)],
              [(14, 37), (14, 34), (30, 34), (30, 16), (38, 12)], [(44, 16), (44, 34), (56, 40), (70, 40)],
              [(70, 18), (74, 22), (74, 40), (78, 44)], [(6, 37), (6, 47), (20, 47)]]
    for line in traces:
        d.line([(m(x), m(y)) for x, y in line], fill=trace, width=p(1.1), joint="curve")
    rng = random.Random(5)
    for _ in range(26):
        cx, cy = rng.uniform(27, 78), rng.uniform(15, 46)
        d.ellipse([m(cx) - p(1.5), m(cy) - p(1.5), m(cx) + p(1.5), m(cy) + p(1.5)], fill=(200, 160, 30))
        d.ellipse([m(cx) - p(0.6), m(cy) - p(0.6), m(cx) + p(0.6), m(cy) + p(0.6)], fill=(80, 60, 20))

    # Mounting holes
    for cx, cy in [(4, 4), (4, 46), (82, 4), (82, 46)]:
        d.ellipse(box(cx - 2.9, cy - 2.9, cx + 2.9, cy + 2.9), fill=(176, 170, 150))
        d.ellipse(box(cx - 2.7, cy - 2.7, cx + 2.6, cy + 2.6), fill=(214, 210, 192))
        d.ellipse(box(cx - 1.6, cy - 1.6, cx + 1.6, cy + 1.6), fill=(0, 0, 0, 0))

    def chip(x0, y0, x1, y1, pins_on, pins, label=None):
        """Black package with tinned pins on two sides ("lr" or "tb")."""
        pin = (200, 200, 196)
        for i in range(pins):
            t = (i + 0.5) / pins
            if pins_on == "lr":
                y = y0 + (y1 - y0) * t
                d.rectangle(box(x0 - 0.9, y - 0.22, x1 + 0.9, y + 0.22), fill=pin)
            else:
                x = x0 + (x1 - x0) * t
                d.rectangle(box(x - 0.22, y0 - 0.9, x + 0.22, y1 + 0.9), fill=pin)
        d.rectangle(box(x0, y0, x1, y1), fill=(30, 30, 32))
        d.ellipse(box(x0 + 0.5, y0 + 0.5, x0 + 1.2, y0 + 1.2), fill=(70, 70, 74))

    def smd(x, y, horizontal=True, body=(60, 52, 46)):
        """0603 resistor / capacitor."""
        w, h = (1.7, 0.9) if horizontal else (0.9, 1.7)
        d.rectangle(box(x - w / 2, y - h / 2, x + w / 2, y + h / 2), fill=(205, 205, 200))
        e = 0.45
        if horizontal:
            d.rectangle(box(x - w / 2 + e, y - h / 2, x + w / 2 - e, y + h / 2), fill=body)
        else:
            d.rectangle(box(x - w / 2, y - h / 2 + e, x + w / 2, y + h / 2 - e), fill=body)

    def connector(x0, y0, x1, y1, pins, vertical=False):
        """White JST-style header with its pins showing."""
        d.rounded_rectangle(box(x0, y0, x1, y1), radius=p(1), fill=(236, 232, 220))
        d.rounded_rectangle(box(x0 + 0.5, y0 + 0.5, x1 - 0.5, y1 - 0.5), radius=p(0.6), fill=(222, 216, 200))
        for i in range(pins):
            t = (i + 0.5) / pins
            if vertical:
                y = y0 + (y1 - y0) * t
                d.rectangle(box(x0 + 1.2, y - 0.35, x1 - 1.2, y + 0.35), fill=(190, 186, 176))
            else:
                x = x0 + (x1 - x0) * t
                d.rectangle(box(x - 0.35, y0 + 1.2, x + 0.35, y1 - 1.2), fill=(190, 186, 176))

    # ESP32 module: black antenna end at the left edge, metal can with pads
    d.rectangle(box(0.4, 14.5, 25.4, 33.2), fill=(24, 24, 26))
    for i in range(14):
        x = 8.2 + i * 1.27
        for y in (14.0, 33.2):
            d.rectangle(box(x - 0.4, y - 0.5, x + 0.4, y + 0.5), fill=(210, 190, 120))
    for i in range(10):
        y = 17.5 + i * 1.27
        d.rectangle(box(25.0, y - 0.4, 25.9, y + 0.4), fill=(210, 190, 120))
    for i in range(6):  # antenna meander
        x = 1.4 + i * 0.95
        d.line([(m(x), m(17)), (m(x), m(30))], fill=(60, 52, 30), width=p(0.8))
    can = box(6.8, 15.3, 24.6, 32.4)
    d.rounded_rectangle(can, radius=p(1.5), fill=(178, 178, 176))
    d.rounded_rectangle([can[0] + p(1), can[1] + p(1), can[2] - p(1), can[3] - p(1)], radius=p(1), fill=(205, 205, 202))
    engrave = ImageFont.truetype(str(TTF), m(1.7))
    engrave.set_variation_by_axes([500])
    for i, text in enumerate(("ESP32-WROOM-32", "WiFi + BT", "CE")):
        d.text((m(15.7), m(20 + i * 3)), text, font=engrave, fill=(150, 150, 148), anchor="mm")

    # RST and BOOT: tactile switches, white plunger in a beige housing
    buttons = {"RST": (8.1, 43.5), "BOOT": (12.4, 43.5)}
    for cx, cy in buttons.values():
        d.rectangle(box(cx - 0.9, cy - 3.9, cx + 0.9, cy + 3.9), fill=(205, 205, 200))   # pads
        d.rounded_rectangle(box(cx - 1.75, cy - 3.2, cx + 1.75, cy + 3.2), radius=p(0.8), fill=(150, 146, 136))
        d.rounded_rectangle(box(cx - 1.5, cy - 2.95, cx + 1.5, cy + 2.95), radius=p(0.6), fill=(236, 230, 214))
        d.rounded_rectangle(box(cx - 0.85, cy - 1.9, cx + 0.85, cy + 1.9), radius=p(0.5), fill=(248, 244, 232))
    silk_small = ImageFont.truetype(str(TTF), m(1.3))
    silk_small.set_variation_by_axes([500])
    for cx, cy in buttons.values():
        smd(cx, cy - 6.2, True)
    for y in (36.5, 38.5):
        smd(3.4, y, True)

    chip(16.6, 40.2, 20.8, 44.8, "lr", 8)                      # U3
    chip(63.6, 3.4, 68.8, 11.8, "lr", 8)                       # CH340
    chip(34.2, 25.0, 37.6, 27.6, "tb", 3)                      # regulator & transistors
    chip(57.5, 24.0, 61.0, 26.6, "tb", 3)
    chip(66.5, 32.5, 70.0, 35.1, "tb", 3)
    chip(63.0, 43.2, 65.6, 45.2, "tb", 3)

    # microSD slot: metal cover at the top in the middle
    d.rectangle(box(38.6, 0.3, 54.4, 13.8), fill=(150, 150, 150))
    d.rectangle(box(39.0, 0.6, 54.0, 13.4), fill=(196, 196, 194))
    d.rectangle(box(40.5, 0.6, 52.5, 2.4), fill=(60, 60, 62))
    for x in (41, 45, 49):
        d.rectangle(box(x, 5, x + 2.5, 5.6), fill=(170, 170, 168))

    # Micro-USB at the right edge, LED, connectors
    d.rounded_rectangle(box(80.4, 11.0, 86.6, 17.6), radius=p(1), fill=(150, 150, 152))
    d.rounded_rectangle(box(80.9, 11.6, 86.4, 17.0), radius=p(0.8), fill=(196, 196, 196))
    d.rounded_rectangle(box(84.8, 12.8, 86.6, 15.8), radius=p(0.4), fill=(40, 40, 42))
    d.rectangle(box(26.8, 8.2, 31.4, 12.6), fill=(240, 240, 236))                           # RGB LED
    d.ellipse(box(27.9, 9.2, 30.3, 11.6), fill=(250, 250, 248))
    connector(9.0, 0.2, 19.4, 4.4, 4)
    connector(25.0, 0.2, 35.4, 4.4, 4)
    connector(79.6, 28.0, 84.4, 37.8, 4, vertical=True)
    connector(55.0, 44.6, 61.0, 49.6, 2)
    d.text((m(52.6), m(47.4)), "SPEAK", font=silk_small, fill=(255, 250, 230), anchor="mm")

    for x, y, h in [(57, 9, False), (59, 9, False), (60, 15, True), (72, 14, True), (72, 17, True), (74, 4, False),
                    (45, 18, True), (47, 18, True), (50, 28, False), (52, 28, False), (68, 28, True), (70, 38, False),
                    (40, 41, True), (43, 41, True), (46, 41, True), (66, 41, False), (75, 45, False), (31, 43, False)]:
        smd(x, y, h)
    for x, y in [(73.5, 10.5), (73.5, 22.5), (77, 22.5)]:      # electrolytic-ish discs
        d.ellipse(box(x - 1.1, y - 1.1, x + 1.1, y + 1.1), fill=(210, 206, 196))

    # Silkscreen: recycling triangle, Pb-free circle, board name (upside down, as printed)
    white = (255, 250, 230)
    d.polygon([(m(41.0), m(32.0)), (m(45.0), m(25.0)), (m(49.0), m(32.0))], outline=white, width=p(0.9))
    d.ellipse(box(51.5, 24.2, 58.5, 31.6), outline=white, width=p(0.9))
    d.line([(m(52.5), m(30.6)), (m(57.5), m(25.2))], fill=white, width=p(0.9))
    pb = ImageFont.truetype(str(TTF), m(3.0))
    pb.set_variation_by_axes([500])
    d.text((m(55), m(27.9)), "Pb", font=pb, fill=white, anchor="mm")
    name = Image.new("RGBA", (m(24), m(3)), (0, 0, 0, 0))
    ImageDraw.Draw(name).text((m(12), m(1.5)), "ESP32-2432S028", font=pb, fill=white, anchor="mm")
    board.alpha_composite(name.rotate(180), (m(37), m(36.5)))

    board = board.resize((round(BOARD_W * SCALE), round(BOARD_H * SCALE)), Image.LANCZOS)

    # Labels in the touch-zone style: name and what it does, with a leader
    # line to the part (drawn first, so the label covers its start)
    layer = Image.new("RGBA", board.size, (0, 0, 0, 0))
    ld = ImageDraw.Draw(layer)
    q = MM * SCALE
    name_font = ImageFont.truetype(str(TTF), round(12 * SCALE))
    name_font.set_variation_by_axes([600])
    info_font = ImageFont.truetype(str(TTF), round(10 * SCALE))
    info_font.set_variation_by_axes([450])
    labels = [  # name, what it does, target (mm), label edge (mm), "left"/"right" edge given, colour
        ("RST", "Restart · press twice: settings menu", (8.1, 43.5), (2.6, 28.6), "left", YELLOW),
        ("BOOT", "Settings menu", (12.4, 43.5), (17.4, 36.4), "left", YELLOW),
        ("USB", "Power and flashing", (80.4, 14.3), (77.6, 21.5), "right", PAPER),
    ]
    pad, line_gap = 7 * SCALE, 2 * SCALE
    for name, info, (tx, ty), (ex, ey), edge, color in labels:
        w = max(ld.textlength(name, font=name_font), ld.textlength(info, font=info_font)) + 2 * pad
        h = 12 * SCALE + 10 * SCALE + line_gap + 2 * pad
        left = ex * q if edge == "left" else ex * q - w
        top = ey * q - h / 2
        # From the label edge facing the part, as close above / below it as the label allows
        sx = min(max(tx * q, left + 2 * pad), left + w - 2 * pad)
        sy = top + h if ty * q > top + h else top
        ld.line([(sx, sy), (tx * q, ty * q)], fill=INK + (255,), width=round(1.6 * SCALE))
        ld.ellipse([tx * q - 2.2 * SCALE, ty * q - 2.2 * SCALE, tx * q + 2.2 * SCALE, ty * q + 2.2 * SCALE],
                   fill=INK + (255,))
        ld.rounded_rectangle([left, top, left + w, top + h], radius=8 * SCALE, fill=color + (255,),
                             outline=INK + (255,), width=round(1.2 * SCALE))
        ld.text((left + pad, top + pad), name, font=name_font, fill=INK, anchor="lt")
        ld.text((left + pad, top + pad + 12 * SCALE + line_gap), info, font=info_font, fill=(60, 52, 30),
                anchor="lt")
    board.alpha_composite(layer)
    return on_canvas(board)


# ---- Touch zones (README "Using it") ----

def touch_zones():
    """The landscape player with the touch zones of touchScreen.h on top."""
    base = player(LANDSCAPE, cover_art(0), "Paper Moons", "Lina Vogt", "Small Hours", 83, 225)
    k = base.width / 320
    layer = Image.new("RGBA", base.size, (0, 0, 0, 90))  # dims the screen so the zones stand out
    d = ImageDraw.Draw(layer)
    label_font = ImageFont.truetype(str(TTF), round(11 * k))
    label_font.set_variation_by_axes([500])
    zones = [  # x, y, w, h, label (TouchZones, landscape)
        (0, 0, 120, 155, "Previous"),
        (120, 0, 80, 155, "Play / Pause"),
        (200, 0, 120, 155, "Next"),
        (0, 155, 320, 20, None),
        (0, 175, 320, 65, "Scroll"),
    ]
    for x, y, w, h, label in zones:
        box = [round((x + 3) * k), round((y + 3) * k), round((x + w - 3) * k), round((y + h - 3) * k)]
        if label is None:  # progress bar: not a button
            continue
        d.rounded_rectangle(box, radius=round(8 * k), fill=None, outline=YELLOW + (255,),
                            width=round(1.5 * k))
        tw = d.textlength(label, font=label_font)
        if y == 0:
            lx, ly = (box[0] + box[2]) / 2, box[1] + 14 * k
        else:  # text area: label at the right end, clear of the centred lines
            lx, ly = box[2] - tw / 2 - 12 * k, (box[1] + box[3]) / 2
        d.rounded_rectangle([lx - tw / 2 - 7 * k, ly - 9 * k, lx + tw / 2 + 7 * k, ly + 9 * k], radius=round(9 * k),
                            fill=YELLOW + (255,))
        d.text((lx, ly), label, font=label_font, fill=INK, anchor="mm")
    out = base.convert("RGBA")
    out.alpha_composite(layer)
    return out.convert("RGB")


# ---- README parts in the look of the menu and the setup pages ----
# Drawn as pictures because GitHub strips CSS and web fonts from READMEs.
# Black card, Jost, red accent bar under headings, yellow number discs and
# pill buttons, as in webStyle.h.

CARD_W = 880   # CSS pixels, about the width of a GitHub README column
HI = 2         # output pixels per CSS pixel (sharp on high-DPI screens)
CS = HI * 3    # drawing scale (supersampled)


def _jost(weight, size):
    font = ImageFont.truetype(str(TTF), round(size * CS))
    font.set_variation_by_axes([weight])
    return font


def _finish(image):
    w, h = image.size
    return image.resize((w * HI // CS, h * HI // CS), Image.LANCZOS)


def _card(height, width=CARD_W):
    image = Image.new("RGBA", (width * CS, height * CS), (0, 0, 0, 0))
    d = ImageDraw.Draw(image)
    d.rounded_rectangle([0, 0, width * CS - 1, height * CS - 1], radius=16 * CS, fill=INK)
    return image, d


def readme_hero():
    image, d = _card(210)
    d.text((40 * CS, 58 * CS), "Spotify DIY Thing Vibed", font=_jost(500, 50), fill=PAPER, anchor="ls")
    d.rectangle([40 * CS, 80 * CS, 104 * CS, 87 * CS], fill=RED)
    sub = _jost(400, 21)
    d.text((40 * CS, 130 * CS), "What's playing on Spotify,", font=sub, fill=PAPER, anchor="ls")
    d.text((40 * CS, 158 * CS), "on a cheap ESP32 touch screen.", font=sub, fill=MUTED, anchor="ls")
    # The player's controls, as on the screen: previous, play disc, next
    for i, name in enumerate(("ICON_PREVIOUS", None, "ICON_NEXT")):
        cx = (CARD_W - 190 + i * 70) * CS
        cy = 118 * CS
        size = 56 * CS
        mask = Image.new("L", (size, size), 0)
        if name is None:
            ICONS["ICON_DISC"](ImageDraw.Draw(mask), size / ICON_SIZE)
            image.paste(PAPER, (cx - size // 2, cy - size // 2), mask)
            mask = Image.new("L", (size, size), 0)
            ICONS["ICON_PLAY"](ImageDraw.Draw(mask), size / ICON_SIZE)
            image.paste(INK, (cx - size // 2, cy - size // 2), mask)
        else:
            ICONS[name](ImageDraw.Draw(mask), size / ICON_SIZE)
            image.paste(PAPER, (cx - size // 2, cy - size // 2), mask)
    return _finish(image)


def readme_heading(title):
    image, d = _card(88)
    d.text((32 * CS, 50 * CS), title, font=_jost(500, 34), fill=PAPER, anchor="ls")
    d.rectangle([32 * CS, 64 * CS, 80 * CS, 69 * CS], fill=RED)
    return _finish(image)


def readme_step(number, title):
    image, d = _card(68)
    cx, cy, r = 50 * CS, 34 * CS, 19 * CS
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=YELLOW)
    d.text((cx, cy + 1 * CS), str(number), font=_jost(600, 22), fill=INK, anchor="mm")
    d.text((86 * CS, 43 * CS), title, font=_jost(500, 26), fill=PAPER, anchor="ls")
    return _finish(image)


def readme_button(label, width=360):
    height = 60
    image = Image.new("RGBA", (width * CS, height * CS), (0, 0, 0, 0))
    d = ImageDraw.Draw(image)
    d.rounded_rectangle([0, 0, width * CS - 1, height * CS - 1], radius=height * CS // 2, fill=YELLOW)
    d.text((width * CS / 2, height * CS / 2 + 1 * CS), label, font=_jost(500, 23), fill=INK, anchor="mm")
    return _finish(image)


README_HEADINGS = {
    "whats-new": "What's new in this fork",
    "hardware": "Hardware",
    "setup": "Setup",
    "using-it": "Using it",
    "settings-menu": "Settings menu",
    "build": "Build from source",
}
README_STEPS = ["Create a Spotify app", "Flash the firmware", "Enter WiFi and Spotify details",
                "Log in to Spotify"]


def readme_parts():
    parts = {"hero.png": readme_hero(), "install.png": readme_button("Install from your browser")}
    for key, title in README_HEADINGS.items():
        parts["h-%s.png" % key] = readme_heading(title)
    for i, title in enumerate(README_STEPS, 1):
        parts["step-%d.png" % i] = readme_step(i, title)
    return parts


def main():
    OUT.mkdir(exist_ok=True)
    pictures = {
        "player.png": in_board(player(LANDSCAPE, cover_art(0), "Paper Moons", "Lina Vogt", "Small Hours", 83, 225)),
        "portrait.png": in_board(player(PORTRAIT, cover_art(3), "Northern Lines", "The Quiet Shapes", "Signals",
                                        14, 278), portrait=True),
        "settings.png": in_case(settings_menu()),
        "devices.png": in_case(devices_page()),
        "screensaver.png": in_case(screensaver()),
        "screensaver-settings.png": in_case(screensaver_page()),
        "arcade.png": in_case(arcade()),
        "memory.png": in_case(memory()),
        "back.png": board_back(),
        "touch.png": in_board(touch_zones()),
    }
    for name, image in pictures.items():
        path = OUT / name
        image.save(path, optimize=True)
        print("wrote", path, image.size)
    (OUT / "readme").mkdir(exist_ok=True)
    for name, image in readme_parts().items():
        path = OUT / "readme" / name
        # Flat colours: a palette keeps these small without visible loss
        image.quantize(colors=64, method=Image.Quantize.FASTOCTREE).save(path, optimize=True)
        print("wrote", path, image.size)


if __name__ == "__main__":
    main()
