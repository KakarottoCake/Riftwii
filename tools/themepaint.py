#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Shared drawing helpers for RiftWii's theme generators (numpy + Pillow).

Every shape is worked out from arithmetic: signed distances, anti-aliased
edges, gradients with a little dither so 6-bit colour shows no bands. The
generators (tools/make_wave_theme.py, tools/make_plaza_theme.py) build their
pictures from these.

A canvas is a float32 array of shape (h, w, 4): straight RGB in 0..255 and
alpha in 0..1. `over` composites one RGBA layer on another.
"""
import pathlib
import subprocess
import sys
import wave as wavefile

import numpy as np
from PIL import Image


def canvas(w, h):
    return np.zeros((h, w, 4), np.float32)


def grid(w, h):
    """Pixel centres: x and y arrays of shape (h, w)."""
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    return x + 0.5, y + 0.5


def smooth(v):
    v = np.clip(v, 0.0, 1.0)
    return v * v * (3 - 2 * v)


def mix(a, b, k):
    """a + (b - a) k for colours (3,) or arrays (..., 3), k scalar or (...)."""
    a = np.asarray(a, np.float32)
    b = np.asarray(b, np.float32)
    k = np.asarray(k, np.float32)
    if k.ndim:
        k = k[..., None]
    return a + (b - a) * k


def over(dst, rgb, a):
    """Composites colour `rgb` ((3,) or (h, w, 3)) with alpha `a` ((h, w))
    over `dst` in place."""
    rgb = np.broadcast_to(np.asarray(rgb, np.float32), dst[..., :3].shape)
    a = np.clip(np.asarray(a, np.float32), 0.0, 1.0)
    da = dst[..., 3]
    oa = a + da * (1 - a)
    safe = np.where(oa > 0, oa, 1.0)
    for i in range(3):
        dst[..., i] = np.where(oa > 0, (rgb[..., i] * a + dst[..., i] * da * (1 - a)) / safe, 0.0)
    dst[..., 3] = oa
    return dst


def add_light(dst, rgb, a):
    """Adds light (screen blend) on an opaque or translucent canvas: the
    colour brightens what is there without hiding it."""
    rgb = np.asarray(rgb, np.float32)
    a = np.clip(np.asarray(a, np.float32), 0.0, 1.0)[..., None]
    base = dst[..., :3] / 255.0
    lit = 1 - (1 - base) * (1 - (rgb / 255.0) * a)
    dst[..., :3] = lit * 255.0
    return dst


def rrect(x, y, x0, y0, w, h, r):
    """Signed distance to a rounded rectangle, positive inside, and the
    outward normal (nx, ny) of its nearest edge."""
    r = min(r, w / 2, h / 2)
    cx = np.clip(x, x0 + r, x0 + w - r)
    cy = np.clip(y, y0 + r, y0 + h - r)
    dx, dy = x - cx, y - cy
    dist = np.hypot(dx, dy)
    corner = dist > 0
    d = np.where(corner, r - dist, 0.0)
    nx = np.where(corner, dx / np.where(corner, dist, 1), 0.0)
    ny = np.where(corner, dy / np.where(corner, dist, 1), 0.0)
    # In the straight core: the nearest edge.
    e = np.stack([x - x0, x0 + w - x, y - y0, y0 + h - y])
    k = np.argmin(e, axis=0)
    emin = np.min(e, axis=0)
    core = ~corner
    d = np.where(core, emin, d)
    nx = np.where(core, np.choose(k, [-1.0, 1.0, 0.0, 0.0]), nx)
    ny = np.where(core, np.choose(k, [0.0, 0.0, -1.0, 1.0]), ny)
    return d.astype(np.float32), nx.astype(np.float32), ny.astype(np.float32)


def circle(x, y, cx, cy, r):
    return (r - np.hypot(x - cx, y - cy)).astype(np.float32)


def coverage(d):
    """Anti-aliased coverage of a shape from its signed distance."""
    return np.clip(d + 0.5, 0.0, 1.0)


def dither(h, w, seed=7, amount=0.9):
    """Blue-ish noise in -amount..amount (0..255 units) so gradients quantised
    to 6 bits show no bands."""
    rng = np.random.default_rng(seed)
    n = rng.random((h, w), dtype=np.float32) + rng.random((h, w), dtype=np.float32) - 1.0
    return n * amount


def to_image(c, dith=True, seed=7, opaque=False):
    rgb = c[..., :3].copy()
    if dith:
        n = dither(c.shape[0], c.shape[1], seed, 2.2)
        rgb += n[..., None]
    a = c[..., 3] if not opaque else np.ones(c.shape[:2], np.float32)
    out = np.dstack([np.clip(rgb, 0, 255), np.clip(a * 255.0, 0, 255)]).round().astype(np.uint8)
    img = Image.fromarray(out, "RGBA")
    return img.convert("RGB") if opaque else img


def blur(c, radius):
    """A cheap separable box blur, three passes (close to Gaussian), on a
    premultiplied canvas. Past the canvas's edges is empty, and what the
    blur spreads fades out over the last pixels before them, so a shadow or
    a glow never stops in a hard line at a picture's edge."""
    if radius <= 0:
        return c
    pm = np.dstack([c[..., :3] * c[..., 3:4], c[..., 3:4]])
    r = int(radius)
    for _ in range(3):
        for axis in (0, 1):
            pad = [(0, 0)] * 3
            pad[axis] = (r, r)
            p = np.pad(pm, pad, mode="constant")
            cs = np.cumsum(p, axis=axis, dtype=np.float64)
            zero = np.zeros_like(np.take(cs, [0], axis=axis))
            cs = np.concatenate([zero, cs], axis=axis)
            n = pm.shape[axis]
            hi = np.take(cs, np.arange(2 * r + 1, 2 * r + 1 + n), axis=axis)
            lo = np.take(cs, np.arange(0, n), axis=axis)
            pm = ((hi - lo) / (2 * r + 1)).astype(np.float32)
    a = pm[..., 3] * edge_fade(pm.shape[1], pm.shape[0])
    rgb = np.where(pm[..., 3:4] > 1e-6, pm[..., :3] / np.maximum(pm[..., 3:4], 1e-6), 0.0)
    return np.dstack([rgb, a]).astype(np.float32)


def edge_fade(w, h, inset=2.0):
    """1 inside a w x h picture, falling smoothly to 0 at its edges."""
    x, y = grid(w, h)
    dist = np.minimum(np.minimum(x + 0.5, w - 0.5 - x), np.minimum(y + 0.5, h - 0.5 - y))
    return smooth(dist / inset)


def free_margins(alpha, threshold=0.02):
    """How many clear pixels a shape (an alpha mask) leaves at its picture's
    top, bottom, left and right."""
    rows = np.where(alpha.max(axis=1) > threshold)[0]
    cols = np.where(alpha.max(axis=0) > threshold)[0]
    if rows.size == 0:
        return 0, 0, 0, 0
    h, w = alpha.shape
    return int(rows[0]), int(h - 1 - rows[-1]), int(cols[0]), int(w - 1 - cols[-1])


def fit_radius(alpha, radius):
    """A glow's blur radius cut down to what fits the margin round the shape:
    RiftWii's pictures have fixed sizes, the shape a few pixels in from the
    edges, and a three-pass blur spreads about 2.5 times its radius."""
    top, bottom, left, right = free_margins(alpha)
    room = min(top, bottom, left, right)
    return max(0, min(int(radius), int(room / 2.5)))


def shadow_of(shape_alpha, radius, strength, dy=2):
    """A soft drop shadow (black) from an alpha mask, moved down by dy, both
    cut down to fit the clear margin under and beside the shape."""
    h, w = shape_alpha.shape
    _, bottom, left, right = free_margins(shape_alpha)
    dy = max(0, min(dy, bottom // 3))
    room = min(bottom - dy, left + dy, right + dy)
    radius = max(0, min(int(radius), int(room / 2.5)))
    c = np.zeros((h, w, 4), np.float32)
    c[..., 3] = np.roll(shape_alpha, dy, axis=0) * strength
    if dy > 0:
        c[:dy, :, 3] = 0
    return blur(c, radius)


def bar_tops(W, dip_frac=0.58, high=11.0, low=62.0):
    """Home's bottom bar: the y of its top edge in each column, as RiftWii
    paints the dip (high at the sides, sinking over the middle dip_frac)."""
    dip = W * dip_frac
    left = W / 2 - dip / 2
    xs = np.arange(W, dtype=np.float32) + 0.5
    t = (xs - left) / dip
    inside = (t > 0) & (t < 1)
    d = np.where(inside, np.minimum(smooth(t / 0.3), smooth((1 - t) / 0.3)), 0.0)
    return high + (low - high) * d


def save(img, path):
    img.save(path, optimize=True)
    return str(path)


def chevron(c, cx, cy, size, direction, rgb=(240, 246, 255), width=2.4, a=1.0):
    """An anti-aliased chevron (left, right, up, down) centred on cx, cy."""
    h, w = c.shape[:2]
    x, y = grid(w, h)
    s = size / 2
    pts = {"left": ((cx + s * 0.45, cy - s), (cx - s * 0.45, cy), (cx + s * 0.45, cy + s)),
           "right": ((cx - s * 0.45, cy - s), (cx + s * 0.45, cy), (cx - s * 0.45, cy + s)),
           "up": ((cx - s, cy + s * 0.45), (cx, cy - s * 0.45), (cx + s, cy + s * 0.45)),
           "down": ((cx - s, cy - s * 0.45), (cx, cy + s * 0.45), (cx + s, cy - s * 0.45))}[direction]
    dist = np.full((h, w), 1e9, np.float32)
    for (ax, ay), (bx, by) in ((pts[0], pts[1]), (pts[1], pts[2])):
        vx, vy = bx - ax, by - ay
        tt = np.clip(((x - ax) * vx + (y - ay) * vy) / (vx * vx + vy * vy), 0, 1)
        dist = np.minimum(dist, np.hypot(x - ax - vx * tt, y - ay - vy * tt))
    over(c, rgb, np.clip(width / 2 + 0.5 - dist, 0, 1) * a)


def triangle(c, pts, rgb, a=1.0, ss=4):
    """A filled triangle, anti-aliased by supersampling."""
    h, w = c.shape[:2]
    x, y = grid(w * ss, h * ss)
    x, y = x / ss, y / ss
    (ax, ay), (bx, by), (qx, qy) = pts

    def side(px, py, ex, ey, fx, fy):
        return (fx - ex) * (py - ey) - (fy - ey) * (px - ex)

    s1 = side(x, y, ax, ay, bx, by)
    s2 = side(x, y, bx, by, qx, qy)
    s3 = side(x, y, qx, qy, ax, ay)
    ins = ((s1 >= 0) & (s2 >= 0) & (s3 >= 0)) | ((s1 <= 0) & (s2 <= 0) & (s3 <= 0))
    cov = ins.astype(np.float32).reshape(h, ss, w, ss).mean(axis=(1, 3))
    over(c, rgb, cov * a)


# --- sound -------------------------------------------------------------------

def circular_convolve(x, kernel):
    """np.convolve(x, kernel, mode="same") for a loop: the signal wraps round
    at its ends, so the samples at the loop point are filtered like the rest."""
    k = len(kernel)
    n = len(x)
    wrapped = np.concatenate([x[-k:], x, x[:k]])
    return np.convolve(wrapped, kernel, mode="same")[k:k + n]


def write_wav(path, samples, rate=32000, stereo=None):
    """16-bit PCM WAV from float samples in -1..1: mono, or stereo with
    `stereo` the right channel."""
    left = np.clip(samples, -1, 1)
    if stereo is None:
        data = (left * 32000).astype(np.int16)
        channels = 1
    else:
        right = np.clip(stereo, -1, 1)
        data = np.empty(left.size * 2, np.int16)
        data[0::2] = (left * 32000).astype(np.int16)
        data[1::2] = (right * 32000).astype(np.int16)
        channels = 2
    with wavefile.open(str(path), "wb") as f:
        f.setnchannels(channels)
        f.setsampwidth(2)
        f.setframerate(rate)
        f.writeframes(data.tobytes())


def envelope(n, attack, decay, rate):
    t = np.arange(n) / rate
    a = np.clip(t / max(attack, 1e-4), 0, 1)
    return a * np.exp(-t / decay)


def to_ogg(wav_path, ogg_path, quality=3):
    """Encodes a WAV as Ogg Vorbis at 48000 Hz: RiftWii's music player takes
    44100 or 48000 Hz only, so a tune synthesised at a lower rate is
    resampled here."""
    subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", str(wav_path), "-ar", "48000",
                    "-c:a", "libvorbis", "-q:a", str(quality), str(ogg_path)], check=True)


# --- a box's back (blank_back) ---------------------------------------------------

# Where RiftWii sets crops of the cover on a made-up back (160x224): keep
# these clear of anything that should show.
BACK_PICTURES = ((13, 31, 147, 105), (13, 114, 77, 148), (83, 114, 147, 148))


def box(c, x0, y0, x1, y1, rgb, a=1.0, r=0.0):
    """A filled box from (x0, y0) to (x1, y1), its corners rounded by r."""
    x, y = grid(c.shape[1], c.shape[0])
    d, _, _ = rrect(x, y, x0, y0, x1 - x0, y1 - y0, max(r, 0.01))
    over(c, rgb, coverage(d) * a)


def text_lines(c, x0, y0, widths, rgb, a=1.0, gap=3.0, thick=1.0):
    """Lines standing in for small print: one per width, `gap` apart."""
    for k, w in enumerate(widths):
        box(c, x0, y0 + k * gap, x0 + w, y0 + k * gap + thick, rgb, a)


def barcode(c, x0, y0, x1, y1, seed=7):
    """A white label with black bars of uneven widths (no real code)."""
    box(c, x0, y0, x1, y1, (255, 255, 255))
    rng = np.random.default_rng(seed)
    x = x0 + 2.0
    while x < x1 - 3.0:
        w = 0.6 + rng.random() * 1.2
        box(c, x, y0 + 2, x + w, y1 - 4, (16, 16, 16))
        x += w + 0.6 + rng.random() * 1.4
    box(c, x0 + 2, y1 - 3, x1 - 2, y1 - 2.4, (90, 90, 90))


def glass_base(cw, ch, x0, y0, w, h, radius, *, circle_shape, shadow, depth, glow, strength, size,
               shade=(0, 0, 0)):
    """Lay down the shadow and optional glow before the theme paints its glass."""
    x, y = grid(cw, ch)
    if circle_shape:
        distance = circle(x, y, x0 + w / 2, y0 + h / 2, w / 2)
    else:
        distance, _, _ = rrect(x, y, x0, y0, w, h, radius)
    mask = coverage(distance)
    base = canvas(cw, ch)
    if shadow > 0:
        over(base, shade, shadow_of(mask, depth, shadow, dy=depth)[..., 3])
    if glow is not None:
        light = canvas(cw, ch)
        light[..., :3] = glow
        light[..., 3] = mask
        light = blur(light, fit_radius(mask, size))
        over(base, glow, light[..., 3] * strength)
    return x, y, distance, mask, base


def popup_bands(yy, top, bottom, stripe, opacity, line_opacity):
    head = yy < 44
    foot = yy > 276 - 18
    rgb = np.where(head[..., None], np.asarray(top, np.float32), np.asarray(bottom, np.float32))
    alpha = np.where(head | foot, opacity, 0.0)
    line = np.abs(yy - 44) < 0.8
    return np.where(line[..., None], np.asarray(stripe, np.float32), rgb), np.where(line, line_opacity, alpha)


def arrow_base(direction, glow, opacity):
    base = canvas(48, 48)
    points = ((34, 8), (13, 24), (34, 40)) if direction == "left" else ((14, 8), (35, 24), (14, 40))
    if glow is not None:
        light = canvas(48, 48)
        triangle(light, points, glow, 1.0)
        over(base, glow, blur(light, 3)[..., 3])
    shadow = canvas(48, 48)
    triangle(shadow, [(px, py + 2) for px, py in points], (0, 0, 0), opacity)
    over(base, (0, 0, 0), blur(shadow, 1)[..., 3])
    return base, points


def chimes(samples, spacing, pitches, play):
    up = np.zeros(samples)
    down = np.zeros(samples)
    for index, (rising, falling) in enumerate(zip(pitches, reversed(pitches))):
        start = index * spacing
        for track, pitch in ((up, rising), (down, falling)):
            note = play(pitch)
            track[start:start + note.size] += note[:samples - start]
    return up, down


def menu_sounds(out, rate, hover, click, up, down):
    for name, sound in (("hover", hover), ("click", click), ("home_open", up), ("home_close", down)):
        write_wav(out / f"{name}.wav", sound, rate)


def loop_frames(out, wall, width, height, count, seed):
    """Average down a triple-size wall so fine lines stay smooth in the small loop."""
    paths = []
    for index in range(count):
        big = wall(width * 3, height * 3, index / count, scale=3.0)
        frame = canvas(width, height)
        frame[..., :3] = big[..., :3].reshape(height, 3, width, 3, 3).mean(axis=(1, 3))
        frame[..., 3] = 1.0
        image = to_image(frame, seed=seed + index, opaque=True)
        paths.append(save(image, out / f"backdrop_{index:02d}.png"))
    return paths


def build_theme(theme, theme_name, *, loop_seed=None):
    here = pathlib.Path(__file__).resolve().parent
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else here.parent / "build-themes" / theme_name
    only = set(sys.argv[2:])
    pictures = {
        "background": lambda: theme.background(640),
        "background_wide": lambda: theme.background(856),
        "bar": lambda: theme.bar(640),
        "bar_wide": lambda: theme.bar(856),
        "tile": lambda: theme.tile(False),
        "tile_over": lambda: theme.tile(True),
        "tile_empty": theme.tile_empty,
        "cover_tile": lambda: theme.cover_tile(False),
        "cover_tile_over": lambda: theme.cover_tile(True),
        "tile9": lambda: theme.tile9(),
        "tile9_over": lambda: theme.tile9(lit=True),
        "tile9_primary": lambda: theme.tile9(primary=True),
        "tile9_primary_over": lambda: theme.tile9(lit=True, primary=True),
        "pill": lambda: theme.pill(),
        "pill_over": lambda: theme.pill(lit=True),
        "pill_primary": lambda: theme.pill(primary=True),
        "pill_primary_over": lambda: theme.pill(lit=True, primary=True),
        "home_button": lambda: theme.home_button(False),
        "home_button_over": lambda: theme.home_button(True),
        "round_button": lambda: theme.round_button(False),
        "round_button_over": lambda: theme.round_button(True),
        "chip_off": lambda: theme.chip(False),
        "chip_on": lambda: theme.chip(True),
        "row_focus": theme.row_focus,
        "step_back": lambda: theme.round_arrow("left", False),
        "step_back_over": lambda: theme.round_arrow("left", True),
        "step_forward": lambda: theme.round_arrow("right", False),
        "step_forward_over": lambda: theme.round_arrow("right", True),
        "scroll_up": lambda: theme.round_arrow("up", False),
        "scroll_up_over": lambda: theme.round_arrow("up", True),
        "scroll_down": lambda: theme.round_arrow("down", False),
        "scroll_down_over": lambda: theme.round_arrow("down", True),
        "switch_on": lambda: theme.switch(True),
        "switch_off": lambda: theme.switch(False),
        "panel_game": lambda: theme.panel(240),
        "panel_settings": lambda: theme.panel(284),
        "popup": theme.popup,
        "banner_stripes": theme.banner_stripes,
        "arrow_left": lambda: theme.page_arrow("left", False),
        "arrow_left_over": lambda: theme.page_arrow("left", True),
        "arrow_right": lambda: theme.page_arrow("right", False),
        "arrow_right_over": lambda: theme.page_arrow("right", True),
        "shelf": theme.shelf,
        "blank_cover": theme.blank_cover,
        "blank_back": theme.blank_back,
    }
    # Names that are neither a picture nor a part stop the run before
    # anything is written: a typo would otherwise leave the old file in place.
    parts = {"sounds"} if loop_seed is None else {"loop", "sounds", "music"}
    unknown = sorted(only - set(pictures) - parts)
    if unknown:
        raise SystemExit("not a picture or part of this theme: " + ", ".join(unknown))
    # A full build goes into an empty folder, so nothing left from an
    # older build (a sound, a frame, music) ends up in the theme.
    if not only and out.exists() and any(out.iterdir()):
        raise SystemExit(f"{out} is not empty: build the whole theme into a new folder")
    out.mkdir(parents=True, exist_ok=True)
    # theme.ini and LICENSE: always on a full build; a run for some parts
    # only adds them when they are missing.
    for name, text in (("theme.ini", theme.INI.replace("\n", "\r\n")), ("LICENSE", theme.LICENSE)):
        if not only or not (out / name).exists():
            (out / name).write_bytes(text.encode("utf-8"))
    written = []
    for name, paint in pictures.items():
        if only and name not in only:
            continue
        written.append(save(paint(), out / (name + ".png")))
        print(name)
    if loop_seed is not None and (not only or "loop" in only):
        loop_paths = loop_frames(out, theme.wall, theme.LOOP_W, theme.LOOP_H, theme.LOOP_FRAMES, loop_seed)
        print(f"loop: {len(loop_paths)} frames")
        written += loop_paths
    if not only or "sounds" in only:
        theme.sounds(out)
        print("sounds")
    if loop_seed is not None and (not only or "music" in only):
        theme.music(out)
        print("music")
    if written:
        shrinker = str(here / "shrink_theme_pictures.py")
        subprocess.run([sys.executable, shrinker, "--"] + written, check=True)
