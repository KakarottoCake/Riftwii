#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Paints the RiftWii theme's pictures (themes/RiftWii): a night sky with blue
and violet clouds and small stars, in the colours of riftwii.com.

    py -3.13 tools/make_riftwii_theme.py

Everything is drawn from arithmetic: no source images, textures or fonts.
The same seed gives the same sky every time. Needs numpy and Pillow.
"""

import pathlib

import numpy as np
from PIL import Image

THEME = pathlib.Path(__file__).resolve().parent.parent / "themes" / "RiftWii"
WIDE = (856, 480)
NARROW = (640, 480)
STAR_COUNT = 150
SEED = 21

# The website's page colour, #02051C, and the colours of the clouds on it.
PAGE = np.array([2, 5, 28], np.float32)
DEEP_BLUE = np.array([8, 34, 128], np.float32)
BRIGHT_BLUE = np.array([24, 112, 236], np.float32)
VIOLET = np.array([104, 42, 214], np.float32)
PLUM = np.array([74, 10, 104], np.float32)


def smooth_noise(random, cells_across, x, y):
    """Noise from 0 to 1 at the points (x, y), given in screen widths."""
    cells = random.random((cells_across * 3, cells_across * 3), np.float32)
    column = x * cells_across + cells_across
    row = y * cells_across + cells_across
    left = np.floor(column).astype(int)
    top = np.floor(row).astype(int)
    across = column - left
    down = row - top
    # Easing hides the grid the values lie on.
    across = across * across * (3 - 2 * across)
    down = down * down * (3 - 2 * down)
    limit = cells.shape[0]
    upper = cells[top % limit, left % limit] * (1 - across) + cells[top % limit, (left + 1) % limit] * across
    lower = (cells[(top + 1) % limit, left % limit] * (1 - across)
             + cells[(top + 1) % limit, (left + 1) % limit] * across)
    return upper * (1 - down) + lower * down


def cloud_noise(random, cells_across, x, y, octaves=6):
    """Several sizes of noise added up, the small ones faint: a cloud."""
    total = np.zeros_like(x)
    weight = 1.0
    weights = 0.0
    for octave in range(octaves):
        total += smooth_noise(random, cells_across * 2 ** octave, x, y) * weight
        weights += weight
        weight *= 0.58
    return total / weights


def ramp(values, low, high):
    """0 below `low`, 1 above `high`, a soft slope between them."""
    position = np.clip((values - low) / (high - low), 0, 1)
    return position * position * (3 - 2 * position)


def paint_clouds():
    random = np.random.default_rng(SEED)
    rows, columns = np.mgrid[0:WIDE[1], 0:WIDE[0]].astype(np.float32)
    x = columns / WIDE[0]
    # Clouds are wider than they are high.
    y = rows / WIDE[0] * 1.7
    # Bending the grid a little by more noise turns round blobs into wisps.
    bend_x = cloud_noise(random, 5, x, y, 5) - 0.5
    bend_y = cloud_noise(random, 5, x, y, 5) - 0.5
    x = x + bend_x * 0.16
    y = y + bend_y * 0.16

    haze = ramp(cloud_noise(random, 3, x, y), 0.30, 0.74)
    blue = ramp(cloud_noise(random, 4, x, y), 0.42, 0.84)
    violet = ramp(cloud_noise(random, 4, x, y), 0.42, 0.82)
    plum = ramp(cloud_noise(random, 3, x, y), 0.45, 0.80)
    # Fine detail in the light parts, so they look like vapour, not paint.
    detail = 0.55 + 0.9 * cloud_noise(random, 9, x, y)

    canvas = np.broadcast_to(PAGE, (WIDE[1], WIDE[0], 3)).astype(np.float32)
    # The clouds glow: their light adds up instead of covering what is behind.
    for colour, amount, strength in ((DEEP_BLUE, haze, 0.95), (PLUM, plum, 0.55),
                                     (VIOLET, violet, 0.95), (BRIGHT_BLUE, blue, 0.95)):
        light = colour * (amount * detail * strength)[..., None]
        canvas = canvas + light * (1 - canvas / 255)
    return canvas


def add_stars(canvas, brightness):
    """Small soft stars, the brightest with a faint halo, as the website's."""
    random = np.random.default_rng(SEED)
    height, width = canvas.shape[:2]
    light = np.zeros((height, width), np.float32)
    for _ in range(STAR_COUNT):
        x = int(random.integers(2, width - 3))
        y = int(random.integers(2, height - 3))
        strength = float(random.uniform(0.25, 1.0)) ** 2
        light[y, x] += strength
        if strength > 0.6:
            light[y:y + 2, x:x + 2] += strength * 0.6
            light[y, x - 1:x + 3] += strength * 0.2
            light[y - 1:y + 3, x] += strength * 0.2
    return canvas + (255 - canvas) * (np.clip(light, 0, 1) * brightness)[..., None]


def sky(clouds, strength, stars):
    """The clouds over the page colour. `strength` is how much of them shows
    and `stars` how bright the stars are, both from 0 to 1."""
    return add_stars(PAGE + (clouds - PAGE) * strength, stars)


def six_bits(canvas):
    """Six bits a colour, as tools/shrink_theme_pictures.py leaves them.

    No noise is added against colour bands: the clouds' own detail hides them,
    and noise doubled the files. At 300 KB, background_wide.png no longer fit
    in the memory RiftWii's theme browser checks a downloaded picture in.
    """
    levels = np.clip(np.round(canvas / 255 * 63), 0, 63).astype(np.uint8)
    return Image.fromarray((levels << 2) | (levels >> 4))


def save_background(canvas, name):
    wide = six_bits(canvas)
    left = (WIDE[0] - NARROW[0]) // 2
    wide.save(THEME / f"{name}_wide.png", optimize=True)
    wide.crop((left, 0, left + NARROW[0], NARROW[1])).save(THEME / f"{name}.png", optimize=True)


def save_blank_cover(canvas):
    """The cover of a game without art: a piece of the sky in a thin frame.

    Rows 0-13 are a plain band with a light line under it, because the shelf stretches columns 3-15 down
    the box's spine and prints the name from row 16. The menu writes the
    game's name and ID in the middle, which stays free of stars.
    """
    width, height = 160, 224
    left, top = 250, 130
    cover = canvas[top:top + height, left:left + width].copy()
    cover[:14] = (20, 48, 90)
    cover[13] = (143, 234, 255)
    frame = np.array([53, 83, 138], np.float32)
    cover[:, 0] = frame
    cover[:, -1] = frame
    cover[0] = frame
    cover[-1] = frame
    six_bits(cover).save(THEME / "blank_cover.png", optimize=True)


def main():
    THEME.mkdir(parents=True, exist_ok=True)
    clouds = paint_clouds()
    # Home shows the sky. Most other pages have text straight on it, where a
    # bright star looks like a stray dot, so theirs is quieter.
    save_background(sky(clouds, 0.72, 0.7), "background")
    save_background(sky(clouds, 0.42, 0.22), "background_plain")
    save_blank_cover(sky(clouds, 0.60, 0.0))


if __name__ == "__main__":
    main()
