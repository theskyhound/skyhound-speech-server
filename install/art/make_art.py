"""Draws the Skyhound Speech Server icon and installer welcome picture.

speech.ico          16-256 px: a speech bubble with a sound wave on a night-sky square, one small gold star
speech_welcome.bmp  164 x 314 (NSIS welcome/finish page): night-sky gradient, a few stars, the icon

Run: python make_art.py   (writes next to this script; needs Pillow)
"""

import os
import random
from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = (16, 28, 62)        # night sky, top
BOTTOM = (34, 64, 120)    # night sky, bottom
GOLD = (246, 200, 88)
WHITE = (250, 250, 252)
INK = (26, 46, 92)        # the wave inside the bubble


def gradient(w, h, top, bottom):
    img = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(img)
    for y in range(h):
        t = y / max(1, h - 1)
        d.line([(0, y), (w, y)], fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)))
    return img


def sparkle(d, cx, cy, r, color):
    """Four-point star."""
    k = r * 0.28
    d.polygon([(cx, cy - r), (cx + k, cy - k), (cx + r, cy), (cx + k, cy + k),
               (cx, cy + r), (cx - k, cy + k), (cx - r, cy), (cx - k, cy - k)], fill=color)


def icon_image(size=1024):
    s = size
    img = gradient(s, s, TOP, BOTTOM).convert("RGBA")

    # rounded-square mask
    mask = Image.new("L", (s, s), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, s - 1, s - 1], radius=int(s * 0.2), fill=255)

    d = ImageDraw.Draw(img)

    # a few faint stars (the nod to astronomy; they fade out at small sizes)
    for x, y, r in [(0.16, 0.14, 0.012), (0.30, 0.09, 0.008), (0.12, 0.34, 0.007), (0.88, 0.62, 0.008), (0.80, 0.88, 0.010)]:
        d.ellipse([s * (x - r), s * (y - r), s * (x + r), s * (y + r)], fill=(220, 228, 255, 255))

    # speech bubble with a tail at the lower left
    bx0, by0, bx1, by1 = s * 0.14, s * 0.22, s * 0.86, s * 0.70
    d.rounded_rectangle([bx0, by0, bx1, by1], radius=int(s * 0.12), fill=WHITE)
    d.polygon([(s * 0.26, by1 - s * 0.02), (s * 0.44, by1 - s * 0.02), (s * 0.20, s * 0.86)], fill=WHITE)

    # sound wave: five rounded bars
    cx, cy = (bx0 + bx1) / 2, (by0 + by1) / 2
    bar_w = s * 0.06
    gap = s * 0.035
    heights = [0.12, 0.24, 0.32, 0.24, 0.12]
    x = cx - (len(heights) * bar_w + (len(heights) - 1) * gap) / 2
    for h in heights:
        d.rounded_rectangle([x, cy - s * h / 2, x + bar_w, cy + s * h / 2], radius=int(bar_w / 2), fill=INK)
        x += bar_w + gap

    # one small gold star at the bubble's upper right
    sparkle(d, s * 0.82, s * 0.20, s * 0.10, GOLD)

    img.putalpha(mask)
    return img


def make_icon():
    big = icon_image(1024)
    sizes = [16, 24, 32, 48, 64, 128, 256]
    frames = [big.resize((n, n), Image.LANCZOS) for n in sizes]
    frames[-1].save(os.path.join(HERE, "speech.ico"), sizes=[(n, n) for n in sizes], append_images=frames[:-1])
    big.resize((256, 256), Image.LANCZOS).save(os.path.join(HERE, "speech_preview.png"))


def make_welcome():
    w, h = 164, 314
    scale = 4
    img = gradient(w * scale, h * scale, TOP, BOTTOM)
    d = ImageDraw.Draw(img)
    rnd = random.Random(7)
    for _ in range(70):
        x, y = rnd.random() * w * scale, rnd.random() * h * scale
        r = rnd.choice([1.5, 2, 2.5, 3, 4]) * scale / 2
        a = rnd.randint(120, 255)
        d.ellipse([x - r, y - r, x + r, y + r], fill=(a, a, min(255, a + 20)))
    sparkle(d, w * scale * 0.78, h * scale * 0.82, 7 * scale, GOLD)
    img = img.resize((w, h), Image.LANCZOS)

    ic = icon_image(1024).resize((100, 100), Image.LANCZOS)
    img.paste(ic, ((w - 100) // 2, 70), ic)
    img.save(os.path.join(HERE, "speech_welcome.bmp"))


if __name__ == "__main__":
    make_icon()
    make_welcome()
    print("wrote speech.ico, speech_welcome.bmp, speech_preview.png")
