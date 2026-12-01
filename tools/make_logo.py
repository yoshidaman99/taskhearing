"""Draws the TaskHearing logo: a round peach-red badge (SW 340 palette) with white sound bars
(hearing) and a black check (tasks). Writes every size the app, installer and Brave extension use.

    python tools/make_logo.py
"""
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
PEACH = (0xF1, 0x5A, 0x30, 255)
WHITE = (255, 255, 255, 255)
INK = (0x11, 0x13, 0x14, 255)


def draw(size: int) -> Image.Image:
    s = size * 4  # supersample, then scale down for smooth edges
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse((0, 0, s - 1, s - 1), fill=PEACH)

    u = s / 256  # design grid: 256 x 256
    # Sound bars: short, tall, middle (left of centre).
    bar_w = 20 * u
    for cx, half in ((62, 34), (94, 62), (126, 44)):
        x0, x1 = cx * u - bar_w / 2, cx * u + bar_w / 2
        y0, y1 = (128 - half) * u, (128 + half) * u
        d.rounded_rectangle((x0, y0, x1, y1), radius=bar_w / 2, fill=WHITE)
    # Check mark with round ends.
    w = 24 * u
    pts = [(150 * u, 134 * u), (172 * u, 160 * u), (210 * u, 100 * u)]
    d.line(pts, fill=INK, width=round(w), joint="curve")
    for x, y in (pts[0], pts[2]):
        d.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=INK)
    return im.resize((size, size), Image.Resampling.LANCZOS)


def main() -> None:
    icons = ROOT / "src" / "app" / "icons"
    big = draw(256)
    big.save(icons / "taskhearing.png")
    big.save(icons / "taskhearing.ico", sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    ext = ROOT / "extension" / "brave" / "icons"
    for n in (16, 32, 48, 128):
        draw(n).save(ext / f"icon{n}.png")
    print("logo written")


if __name__ == "__main__":
    main()
