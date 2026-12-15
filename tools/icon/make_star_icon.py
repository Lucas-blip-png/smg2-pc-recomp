"""Draw Galaxy Recomp's icon, a rounded golden star with a sparkle, into runtime/galaxy.ico (16 to 256 px). It replaces
DKB Recomp's icon in galaxy.exe, the launcher and the installer window (runtime/galaxy.rc, installer/launcher/launcher.rc).

An original drawing made here: a five-pointed star with soft points, a gold gradient, a darker rim and a white
highlight, on a transparent background. Run with the build venv, which has Pillow:
    .venv\\Scripts\\python tools\\icon\\make_star_icon.py
"""
import math
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

S = 1024                       # drawn large, then scaled down for each icon size
OUT = Path(__file__).resolve().parents[2] / 'runtime' / 'galaxy.ico'


def star(cx, cy, r_out, r_in, rot=-math.pi / 2):
    pts = []
    for i in range(10):
        r = r_out if i % 2 == 0 else r_in
        a = rot + i * math.pi / 5
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


def rounded_star_mask(cx, cy, r_out, r_in, blur):
    """A star whose points are softened: drawn, blurred, then thresholded."""
    m = Image.new('L', (S, S), 0)
    ImageDraw.Draw(m).polygon(star(cx, cy, r_out, r_in), fill=255)
    m = m.filter(ImageFilter.GaussianBlur(blur))
    return m.point(lambda v: 255 if v > 128 else 0).filter(ImageFilter.GaussianBlur(2))


def gradient(top, bottom):
    g = Image.new('RGBA', (S, S))
    d = ImageDraw.Draw(g)
    for y in range(S):
        t = y / (S - 1)
        d.line([(0, y), (S, y)], fill=tuple(int(top[k] + (bottom[k] - top[k]) * t) for k in range(3)) + (255,))
    return g


def main():
    cx, cy = S / 2, S * 0.53
    rim = rounded_star_mask(cx, cy, S * 0.50, S * 0.235, 34)
    body = rounded_star_mask(cx, cy, S * 0.445, S * 0.205, 30)
    img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    img.paste(gradient((222, 140, 20), (170, 80, 10)), (0, 0), rim)          # darker rim
    img.paste(gradient((255, 236, 120), (250, 170, 30)), (0, 0), body)       # gold body
    # soft highlight on the upper left part of the body
    hl = Image.new('L', (S, S), 0)
    ImageDraw.Draw(hl).ellipse([cx - S * 0.30, cy - S * 0.36, cx + S * 0.02, cy - S * 0.06], fill=150)
    hl = ImageChops.multiply(hl.filter(ImageFilter.GaussianBlur(40)), body)
    img.paste(Image.new('RGBA', (S, S), (255, 255, 235, 255)), (0, 0), hl)
    # a small four-pointed sparkle at the top right
    sp = Image.new('L', (S, S), 0)
    sx, sy, sr = S * 0.82, S * 0.17, S * 0.12
    ImageDraw.Draw(sp).polygon([(sx, sy - sr), (sx + sr * 0.22, sy - sr * 0.22), (sx + sr, sy),
                                (sx + sr * 0.22, sy + sr * 0.22), (sx, sy + sr), (sx - sr * 0.22, sy + sr * 0.22),
                                (sx - sr, sy), (sx - sr * 0.22, sy - sr * 0.22)], fill=255)
    edge = sp.filter(ImageFilter.MaxFilter(13)).filter(ImageFilter.GaussianBlur(2))
    img.paste(Image.new('RGBA', (S, S), (214, 130, 20, 255)), (0, 0), edge)                 # gold outline
    img.paste(Image.new('RGBA', (S, S), (255, 250, 215, 255)), (0, 0), sp.filter(ImageFilter.GaussianBlur(2)))
    sizes = [(n, n) for n in (16, 24, 32, 48, 64, 128, 256)]
    img.resize((256, 256), Image.LANCZOS).save(OUT, sizes=sizes)
    print(f'wrote {OUT}')


if __name__ == '__main__':
    main()
