"""Рисует иконку SysMon: тёмная плитка и два кольцевых индикатора.

Скрипт — источник иконки, а не разовый генератор: правим геометрию/цвета
здесь и пересобираем `assets/icon.svg`, `assets/icon.png`, `assets/icon.ico`.

    python assets/make_icon.py

Иконка рисуется в 4-кратном разрешении и уменьшается с LANCZOS, поэтому
тонкие дуги остаются гладкими на всех размерах. Требуется Pillow.
"""

from __future__ import annotations

import math
from pathlib import Path

from PIL import Image, ImageDraw

# ---------------------------------------------------------------- параметры

SIZE = 1024          # итоговый размер PNG
SCALE = 4            # суперсэмплинг при растеризации

ASSETS = Path(__file__).resolve().parent

# Скругление плитки: примерно как у системных иконок Windows/macOS.
CORNER_RADIUS = 228

BG_TOP = (38, 48, 74)      # #26304A
BG_MID = (18, 22, 31)      # #12161F
BG_BOTTOM = (10, 13, 19)   # #0A0D13

TRACK = (255, 255, 255, 18)  # еле заметная дорожка под дугами

# Кольцо CPU — синее, как рамка кольца CPU в самом виджете.
CPU_START, CPU_SWEEP, CPU_RADIUS, CPU_WIDTH = 140.0, 250.0, 338.0, 92.0
CPU_FROM = (91, 155, 255)    # #5B9BFF
CPU_TO = (166, 200, 255)     # #A6C8FF

# Кольцо RAM — зелёное.
RAM_START, RAM_SWEEP, RAM_RADIUS, RAM_WIDTH = 210.0, 200.0, 196.0, 66.0
RAM_FROM = (52, 211, 153)    # #34D399
RAM_TO = (74, 222, 128)      # #4ADE80

ICO_SIZES = [16, 24, 32, 48, 64, 128, 256]


# ---------------------------------------------------------------- помощники

def lerp(a: tuple[int, int, int], b: tuple[int, int, int], t: float) -> tuple[int, int, int]:
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def polar(cx: float, cy: float, r: float, deg: float) -> tuple[float, float]:
    rad = math.radians(deg)
    return cx + r * math.cos(rad), cy + r * math.sin(rad)


def draw_gradient_arc(
    draw: ImageDraw.ImageDraw,
    cx: float,
    cy: float,
    radius: float,
    width: float,
    start: float,
    sweep: float,
    color_from: tuple[int, int, int],
    color_to: tuple[int, int, int],
    steps: int = 180,
) -> None:
    """Дуга с градиентом вдоль хода и круглыми торцами."""
    box = [cx - radius, cy - radius, cx + radius, cy + radius]
    half = width / 2.0

    for i in range(steps):
        t0 = i / steps
        t1 = (i + 1) / steps
        # +0.6° перекрытия: без него между сегментами видны волосяные щели.
        draw.arc(
            box,
            start + sweep * t0,
            start + sweep * t1 + 0.6,
            fill=lerp(color_from, color_to, (t0 + t1) / 2.0),
            width=int(round(width)),
        )

    for t in (0.0, 1.0):
        x, y = polar(cx, cy, radius, start + sweep * t)
        color = lerp(color_from, color_to, t)
        draw.ellipse([x - half, y - half, x + half, y + half], fill=color)


def svg_path(cx: float, cy: float, r: float, start: float, sweep: float) -> str:
    """Путь SVG для дуги: круглыми торцами занимается stroke-linecap."""
    x0, y0 = polar(cx, cy, r, start)
    x1, y1 = polar(cx, cy, r, start + sweep)
    large = 1 if sweep > 180.0 else 0
    return (
        f"M {x0:.2f} {y0:.2f} "
        f"A {r:.2f} {r:.2f} 0 {large} 1 {x1:.2f} {y1:.2f}"
    )


# ---------------------------------------------------------------- отрисовка

def build_image() -> Image.Image:
    size = SIZE * SCALE
    k = size / SIZE  # все размеры заданы в единицах 1024

    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))

    # Фон плитки с вертикальным градиентом — рисуем построчно и маскируем
    # скруглённым прямоугольником.
    gradient = Image.new("RGBA", (1, size))
    gpx = gradient.load()
    for y in range(size):
        t = y / (size - 1)
        if t < 0.55:
            color = lerp(BG_TOP, BG_MID, t / 0.55)
        else:
            color = lerp(BG_MID, BG_BOTTOM, (t - 0.55) / 0.45)
        gpx[0, y] = (*color, 255)
    gradient = gradient.resize((size, size), Image.NEAREST)

    mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(mask).rounded_rectangle(
        [0, 0, size - 1, size - 1], radius=CORNER_RADIUS * k, fill=255
    )
    img.paste(gradient, (0, 0), mask)

    draw = ImageDraw.Draw(img)

    # Дорожки колец: дуги заметны, но не спорят с заполнением. Рисуются на
    # отдельном слое — ImageDraw не смешивает полупрозрачный цвет с фоном,
    # а заменяет пиксели, и дорожка «прожигала» бы в плитке дыру.
    track = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    track_draw = ImageDraw.Draw(track)
    for radius, width in ((CPU_RADIUS, CPU_WIDTH), (RAM_RADIUS, RAM_WIDTH)):
        r, w = radius * k, width * k
        track_draw.arc(
            [size / 2 - r, size / 2 - r, size / 2 + r, size / 2 + r],
            0, 360, fill=TRACK, width=int(round(w)),
        )
    img = Image.alpha_composite(img, track)
    draw = ImageDraw.Draw(img)

    draw_gradient_arc(
        draw, size / 2, size / 2, CPU_RADIUS * k, CPU_WIDTH * k,
        CPU_START, CPU_SWEEP, CPU_FROM, CPU_TO,
    )
    draw_gradient_arc(
        draw, size / 2, size / 2, RAM_RADIUS * k, RAM_WIDTH * k,
        RAM_START, RAM_SWEEP, RAM_FROM, RAM_TO,
    )

    return img.resize((SIZE, SIZE), Image.LANCZOS)


def build_svg() -> str:
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<svg xmlns="http://www.w3.org/2000/svg" width="{SIZE}" height="{SIZE}"
     viewBox="0 0 1024 1024">
  <defs>
    <linearGradient id="bg" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="#{BG_TOP[0]:02X}{BG_TOP[1]:02X}{BG_TOP[2]:02X}"/>
      <stop offset="0.55" stop-color="#{BG_MID[0]:02X}{BG_MID[1]:02X}{BG_MID[2]:02X}"/>
      <stop offset="1" stop-color="#{BG_BOTTOM[0]:02X}{BG_BOTTOM[1]:02X}{BG_BOTTOM[2]:02X}"/>
    </linearGradient>
    <linearGradient id="cpu" gradientUnits="userSpaceOnUse"
                    x1="0" y1="0" x2="1024" y2="1024">
      <stop offset="0" stop-color="#{CPU_FROM[0]:02X}{CPU_FROM[1]:02X}{CPU_FROM[2]:02X}"/>
      <stop offset="1" stop-color="#{CPU_TO[0]:02X}{CPU_TO[1]:02X}{CPU_TO[2]:02X}"/>
    </linearGradient>
    <linearGradient id="ram" gradientUnits="userSpaceOnUse"
                    x1="512" y1="1024" x2="1024" y2="0">
      <stop offset="0" stop-color="#{RAM_FROM[0]:02X}{RAM_FROM[1]:02X}{RAM_FROM[2]:02X}"/>
      <stop offset="1" stop-color="#{RAM_TO[0]:02X}{RAM_TO[1]:02X}{RAM_TO[2]:02X}"/>
    </linearGradient>
  </defs>
  <rect width="1024" height="1024" rx="{CORNER_RADIUS}" fill="url(#bg)"/>
  <circle cx="512" cy="512" r="{CPU_RADIUS}" fill="none"
          stroke="#FFFFFF" stroke-opacity="0.07" stroke-width="{CPU_WIDTH}"/>
  <circle cx="512" cy="512" r="{RAM_RADIUS}" fill="none"
          stroke="#FFFFFF" stroke-opacity="0.07" stroke-width="{RAM_WIDTH}"/>
  <path d="{svg_path(512, 512, CPU_RADIUS, CPU_START, CPU_SWEEP)}" fill="none"
        stroke="url(#cpu)" stroke-width="{CPU_WIDTH}" stroke-linecap="round"/>
  <path d="{svg_path(512, 512, RAM_RADIUS, RAM_START, RAM_SWEEP)}" fill="none"
        stroke="url(#ram)" stroke-width="{RAM_WIDTH}" stroke-linecap="round"/>
</svg>
"""


def main() -> None:
    img = build_image()
    img.save(ASSETS / "icon.png", optimize=True)
    img.save(ASSETS / "icon.ico", sizes=[(s, s) for s in ICO_SIZES])
    (ASSETS / "icon.svg").write_text(build_svg(), encoding="utf-8", newline="\n")
    print("готово:", ", ".join(p.name for p in sorted(ASSETS.glob("icon.*"))))


if __name__ == "__main__":
    main()
