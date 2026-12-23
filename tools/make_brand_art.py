#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Draws RiftWii's logo at the sizes a page, a post or a store needs, into
docs/images/brand/. Needs Pillow 10 or newer (sizes that are not whole
numbers) and numpy.

    make_brand_art.py [name ...]     all of them, or only those named

It is the logo of the Wii Menu channel's banner (tools/make_channel.py's
scene_banner: the same font, colours, ring, rift and places, at rest), drawn
large instead of from the channel's small textures. Change the logo there
and here together.
"""
import math
import os
import random
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

from make_channel_art import FONT, WORD, glow, smooth_noise, sparkle, streak

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "docs", "images", "brand")

# make_channel.py's colours.
ICE = (205, 238, 255)
CYAN = (47, 182, 233)
DEEP = (20, 110, 210)
VIOLET = (150, 90, 255)
PINK = (235, 110, 225)
TAG = (150, 196, 240)

TAGLINE = "ALL-IN-ONE WII & GAMECUBE GAMING"

# The banner's own numbers, in its units.
LETTER_PX = 104
WORD_SCALE = 1.22
GAP = 26.0
RING_TILT = -8


class Canvas:
    """A picture in banner units: `scale` pixels each, the origin in the
    middle, y up. Colours are blended as the Wii does it, as they are."""

    def __init__(self, width, height, scale, transparent=False):
        self.width, self.height, self.scale = width, height, scale
        self.rgb = np.zeros((height, width, 3))
        self.alpha = np.zeros((height, width)) if transparent else np.ones((height, width))

    def pixel(self, x, y):
        return self.width / 2 + x * self.scale, self.height / 2 - y * self.scale

    def blend(self, color, alpha, left, top):
        """`color` ((r, g, b) or an array of them) through `alpha` (0..1)."""
        height, width = alpha.shape
        x0, y0 = max(0, left), max(0, top)
        x1, y1 = min(self.width, left + width), min(self.height, top + height)
        if x0 >= x1 or y0 >= y1:
            return
        part = (slice(y0 - top, y1 - top), slice(x0 - left, x1 - left))
        here = (slice(y0, y1), slice(x0, x1))
        over = np.clip(alpha[part], 0, 1)
        paint = np.asarray(color, np.float64)
        if paint.ndim == 3:
            paint = np.broadcast_to(paint, (height, width, 3))[part]
        under = self.alpha[here]
        total = over + under * (1 - over)
        weight = np.divide(over, total, out=np.zeros_like(over), where=total > 0)[..., None]
        self.rgb[here] = self.rgb[here] * (1 - weight) + paint * weight
        self.alpha[here] = total

    def sprite(self, alpha, x, y, color, opacity=1.0):
        """A shape already at its size in pixels, centred on (x, y)."""
        px, py = self.pixel(x, y)
        height, width = alpha.shape
        self.blend(color, alpha * opacity, round(px - width / 2), round(py - height / 2))

    def image(self):
        pixels = np.dstack([np.clip(self.rgb, 0, 255), self.alpha * 255])
        # A little noise before rounding, or the dark sky shows bands.
        noise = np.random.default_rng(1).uniform(-0.5, 0.5, pixels.shape[:2] + (1,))
        pixels[..., :3] += noise
        return Image.fromarray((np.clip(pixels, 0, 255) + 0.5).astype(np.uint8))


def round_glow(width, height):
    """make_channel_art's glow, stretched. Drawn small and enlarged: it has no detail."""
    small = Image.fromarray((glow(256) * 65535).astype(np.int32))
    return np.asarray(small.resize((max(2, round(width)), max(2, round(height))), Image.BICUBIC), np.float64) / 65535


def ring(size, seed):
    """make_channel_art's energy ring (the same arcs), on a larger square so
    that its glow fades out instead of ending at the edge."""
    room = 1.35
    side = round(size * room)
    y, x = np.mgrid[0:side, 0:side]
    x = ((x + 0.5) / side * 2 - 1) * room
    y = ((y + 0.5) / side * 2 - 1) * room
    distance = np.sqrt(x * x + y * y)
    angle = np.arctan2(y, x)
    band = np.exp(-((distance - 0.86) / 0.035) ** 2) + 0.35 * np.exp(-((distance - 0.86) / 0.11) ** 2)
    rng = np.random.default_rng(seed)
    arcs = np.zeros_like(angle)
    for _ in range(5):
        middle, width = rng.uniform(-math.pi, math.pi), rng.uniform(0.35, 0.9)
        away = np.angle(np.exp(1j * (angle - middle)))
        arcs = np.maximum(arcs, np.clip(1 - np.abs(away) / width, 0, 1) ** 0.6)
    return np.clip(band * (0.25 + 0.75 * arcs), 0, 1)


def tilted_ring(size, flatten, seed, degrees):
    """The ring seen from the side."""
    pixels = Image.fromarray((ring(max(8, round(size)), seed) * 255).astype(np.uint8))
    size = pixels.width
    flat = pixels.resize((size, max(4, round(size * flatten))), Image.LANCZOS)
    return np.asarray(flat.rotate(-degrees, Image.BICUBIC, expand=True), np.float64) / 255


def bolt_points(seed):
    """make_channel_art's rift line (0..1 each way), its straight pieces
    broken into smaller ones: at a large size they look like cut paper."""
    rng = np.random.default_rng(seed)
    count = 24
    ys = np.linspace(0, 1, count)
    xs = np.concatenate([[0], rng.uniform(-0.14, 0.14, count - 2), [0]])
    points = [(0.5 + xs[i] * 0.5, ys[i]) for i in range(count)]
    for size in (0.016, 0.008, 0.004):
        finer = [points[0]]
        for before, after in zip(points, points[1:]):
            middle_x = (before[0] + after[0]) / 2 + rng.uniform(-size, size)
            finer += [(middle_x, (before[1] + after[1]) / 2), after]
        points = finer
    return points


def rift(width, height, seed=42):
    """The tear's glow and body, and its white-hot middle: two shapes."""
    width, height = round(width), round(height)
    big = 3
    points = bolt_points(seed)

    def line(thickness):
        image = Image.new("L", (width * big, height * big), 0)
        draw = ImageDraw.Draw(image)
        for before, after in zip(points, points[1:]):
            for step in range(9):
                t = step / 8
                x = (before[0] * (1 - t) + after[0] * t) * width * big
                down = before[1] * (1 - t) + after[1] * t
                radius = thickness * width * big * math.sin(math.pi * min(1.0, down)) ** 0.7 / 2 + 0.6
                draw.ellipse([x - radius, down * height * big - radius, x + radius, down * height * big + radius], fill=255)
        return image

    body = line(0.066)
    core = np.asarray(body.resize((width, height), Image.LANCZOS), np.float64) / 255
    soft = np.asarray(body.resize((width, height), Image.LANCZOS).filter(ImageFilter.GaussianBlur(0.1 * width)),
                      np.float64) / 255
    near = np.asarray(body.resize((width, height), Image.LANCZOS).filter(ImageFilter.GaussianBlur(0.03 * width)),
                      np.float64) / 255
    hot = np.asarray(line(0.03).resize((width, height), Image.LANCZOS), np.float64) / 255
    y, x = np.mgrid[0:height, 0:width]
    x = (x + 0.5) / width * 2 - 1
    y = (y + 0.5) / height * 2 - 1
    edge = np.clip((1 - np.abs(x)) * 3, 0, 1) * np.clip((1 - np.abs(y)) * 8, 0, 1)
    return np.clip(core * 0.8 + near * 0.7 + soft * 1.9, 0, 1) * edge, hot * edge


def sky(canvas):
    """make_channel_art's nebula over the whole picture, and the banner's two clouds."""
    width, height = canvas.width, canvas.height
    y, x = np.mgrid[0:height, 0:width]
    x = (x + 0.5) / width * 2 - 1
    y = (y + 0.5) / height * 2 - 1
    # Square noise, cut to the picture: stretched to a wide one it smears sideways.
    side = max(width, height)
    cut = (slice((side - height) // 2, (side - height) // 2 + height), slice(0, width))
    first = smooth_noise(side, side, 4, 11)[cut]
    second = smooth_noise(side, side, 3, 23)[cut]
    down = (y + 1) / 2
    base = np.stack([10 + 12 * (1 - down), 12 + 10 * (1 - down), 34 + 30 * (1 - down)], -1)
    violet = np.clip((first - 0.45) * 2.4, 0, 1)[..., None] * np.array([70, 26, 110])
    cyan = np.clip((second - 0.5) * 2.4, 0, 1)[..., None] * np.array([10, 70, 110])
    centre = np.exp(-(x * x * 1.6 + y * y * 2.2))[..., None] * np.array([18, 40, 70])
    vignette = (1 - 0.55 * np.clip(x * x * 0.7 + y * y, 0, 1))[..., None]
    canvas.rgb[:] = np.clip((base + violet + cyan + centre) * vignette, 0, 255)
    reach = min(width, height * 1.9)
    for color, at_x, at_y, size, turn, opacity in ((VIOLET, -0.24, 0.13, 0.76, 0, 0.35),
                                                   (CYAN, 0.27, -0.15, 0.69, 140, 0.24)):
        side = round(size * reach)
        cloud = np.clip((smooth_noise(side, side, 3, 5) - 0.4) * 2.2, 0, 1) * round_glow(side, side)
        cloud = Image.fromarray((cloud * 255).astype(np.uint8)).rotate(turn, Image.BICUBIC)
        canvas.sprite(np.asarray(cloud, np.float64) / 255, at_x * reach / canvas.scale, at_y * reach / canvas.scale,
                      color, opacity)


def stars(canvas, logo_y, amount=26, seed=7):
    """Four-point stars around the logo, never on it."""
    chance = random.Random(seed)
    half_width = canvas.width / canvas.scale / 2
    half_height = canvas.height / canvas.scale / 2
    placed = 0
    while placed < amount:
        x = chance.uniform(-half_width, half_width)
        y = chance.uniform(-half_height, half_height)
        if abs(x) < 320 and logo_y - 175 < y < logo_y + 130:
            continue
        size = chance.uniform(9, 24) * canvas.scale
        color = chance.choice([ICE, ICE, CYAN, PINK])
        canvas.sprite(sparkle(max(6, round(size))), x, y, color, chance.uniform(0.45, 1.0))
        placed += 1


def word_layout(font):
    """Each letter's place in the word, its middle at 0, with the rift's gap."""
    widths = [font.getlength(ch) for ch in WORD]
    width = sum(widths) + GAP
    places, x = [], -width / 2
    for index, advance in enumerate(widths):
        if index == 4:
            x += GAP
        places.append(x)
        x += advance
    seam = sum(widths[:4]) + GAP / 2 - width / 2
    return places, seam


def logo(canvas, y=0.0, tagline=TAGLINE, tagline_size=26.0, tagline_drop=146.0, halo=True):
    """The word, the ring behind it, the rift through it and the line below."""
    scale = canvas.scale
    small_font = ImageFont.truetype(FONT, LETTER_PX)
    places, seam_in_word = word_layout(small_font)
    seam = seam_in_word * WORD_SCALE

    if halo:
        canvas.sprite(round_glow(560 * scale, 400 * scale), seam, y, DEEP, 150 / 255)
    for size, seed, color, opacity in ((600, 3, CYAN, 230 / 255), (520, 8, VIOLET, 200 / 255)):
        canvas.sprite(tilted_ring(size * scale, 0.30, seed, -RING_TILT), seam, y - 6, color, opacity)
    canvas.sprite(round_glow(150 * scale, 420 * scale), seam, y, CYAN, 210 / 255)
    body, hot = rift(108 * scale, 250 * scale)
    canvas.sprite(body, seam, y, ICE)
    canvas.sprite(hot, seam, y, (255, 255, 255))

    # The letters, drawn at the final size, shaded from top to bottom.
    font = ImageFont.truetype(FONT, LETTER_PX * WORD_SCALE * scale)
    left, top, right, bottom = font.getbbox(WORD)
    pad = round(60 * scale)
    width = round((places[-1] - places[0] + 200) * WORD_SCALE * scale) + 2 * pad
    height = round(bottom - top) + 2 * pad
    word_left, word_top = canvas.pixel(places[0] * WORD_SCALE, y)
    word_left = round(word_left) - pad
    word_top = round(word_top - height / 2)
    shade = np.linspace(0, 1, height)[:, None, None]
    for letters, glow_color, light, dark in ((range(0, 4), CYAN, (255, 255, 255), (200, 228, 255)),
                                             (range(4, 7), VIOLET, (150, 232, 255), (30, 150, 235))):
        mask = Image.new("L", (width, height), 0)
        draw = ImageDraw.Draw(mask)
        for index in letters:
            x = pad + (places[index] - places[0]) * WORD_SCALE * scale
            draw.text((x, pad - top), WORD[index], font=font, fill=255)
        blur = mask.filter(ImageFilter.GaussianBlur(9 * WORD_SCALE * scale))
        around = np.clip(np.asarray(blur, np.float64) / 255 * 2.6, 0, 1)
        canvas.blend(glow_color, around * 150 / 255, word_left, word_top)
        fill = (1 - shade) * np.array(light) + shade * np.array(dark)
        canvas.blend(np.broadcast_to(fill, (height, width, 3)), np.asarray(mask, np.float64) / 255, word_left, word_top)

    # The light passing over the word.
    shine = Image.fromarray((streak(max(4, round(60 * scale)), round(250 * scale)) * 255).astype(np.uint8))
    shine = np.asarray(shine.rotate(-18, Image.BICUBIC, expand=True), np.float64) / 255
    canvas.sprite(shine, -80, y, (255, 255, 255), 0.22)

    if tagline:
        spaced_text(canvas, tagline, 0, y - tagline_drop, tagline_size, TAG, 0.92)


def spaced_text(canvas, text, x, y, size, color, opacity=1.0, spacing=0.24):
    """A line of letters with air between them, its middle at (x, y)."""
    font = ImageFont.truetype(FONT, size * canvas.scale)
    gap = size * spacing * canvas.scale
    width = sum(font.getlength(ch) + gap for ch in text) - gap
    _, top, _, bottom = font.getbbox("H")
    mask = Image.new("L", (math.ceil(width) + 8, math.ceil(size * canvas.scale * 1.5)), 0)
    draw = ImageDraw.Draw(mask)
    at = 4.0
    middle = mask.height / 2 - (top + bottom) / 2
    for ch in text:
        draw.text((at, middle), ch, font=font, fill=255)
        at += font.getlength(ch) + gap
    canvas.sprite(np.asarray(mask, np.float64) / 255, x, y, color, opacity)


def banner():
    """The top of the README and of announcements."""
    canvas = Canvas(1600, 640, 1.72)
    sky(canvas)
    stars(canvas, 26, 34)
    logo(canvas, 26, tagline_size=17, tagline_drop=145)
    return canvas.image().convert("RGB")


def social():
    """What a link to RiftWii shows (GitHub, Discord, the website)."""
    canvas = Canvas(1280, 640, 1.55)
    sky(canvas)
    stars(canvas, 34, 30)
    logo(canvas, 34, tagline_size=17.5, tagline_drop=146)
    return canvas.image().convert("RGB")


def wordmark():
    """The logo alone on nothing, for a page with its own sky."""
    canvas = Canvas(1500, 760, 2.2, transparent=True)
    logo(canvas, 0, tagline=None, halo=False)
    return canvas.image()


PICTURES = {"riftwii-banner": banner, "riftwii-social": social, "riftwii-logo": wordmark}


def main(argv):
    names = argv[1:] or list(PICTURES)
    unknown = [name for name in names if name not in PICTURES]
    if unknown:
        print(__doc__)
        print("Unknown:", ", ".join(unknown), "- there are", ", ".join(PICTURES))
        return 2
    os.makedirs(OUT, exist_ok=True)
    for name in names:
        path = os.path.join(OUT, name + ".png")
        PICTURES[name]().save(path, optimize=True)
        print(name, os.path.getsize(path) // 1024, "KiB")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
