#!/usr/bin/env python3
"""Generate antialiased boot labels from the repository's OFL fonts."""
from itertools import groupby
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
FONTS = HERE.parents[1] / "assets" / "fonts"
LABELS = {
    "brand": ("ASTRO CITY MINI", 24),
    "checking": ("Checking for USB", 68),
    "waiting": ("Waiting for the USB drive", 60),
    "arcade": ("Arcade menu", 78),
    "original": ("Original menu", 78),
    "starting": ("Starting up", 78),
    "fallback": ("Starts the original menu if no drive is found.", 30),
    "detected": ("Drive detected. Waiting for it to mount.", 30),
    "loading": ("Loading from USB. Leave the drive connected.", 30),
    "timeout": ("The USB drive did not become ready.", 30),
    "stock": ("Starting the built-in game collection.", 30),
    "seconds": ("SEC", 22),
}


def emit(lines, name, text, size, font_file):
    font = ImageFont.truetype(str(FONTS / font_file), size)
    x0, y0, x1, y1 = font.getbbox(text, anchor="lt")
    image = Image.new("L", (x1 - x0, y1 - y0))
    ImageDraw.Draw(image).text((-x0, -y0), text, fill=255, font=font, anchor="lt")
    data = []
    for alpha, run in groupby((pixel + 42) // 85 for pixel in image.tobytes()):
        count = sum(1 for _ in run)
        while count:
            length = min(count, 256 if not alpha else 64)
            if alpha:
                data.append((alpha << 6) | (length - 1))
            else:
                data.extend((0, length - 1))
            count -= length
    lines.append(f"static const unsigned char pixels_{name}[] = {{")
    for start in range(0, len(data), 20):
        lines.append("    " + ", ".join(f"0x{b:02x}" for b in data[start:start + 20]) + ",")
    lines.append("};")
    lines.append(f"static const struct boot_label boot_{name} = {{ {image.width}, {image.height}, pixels_{name} }};")


def main():
    lines = ["/* Generated from Barlow Condensed and JetBrains Mono.",
             " * See assets/fonts/OFL.txt and OFL-JetBrainsMono.txt. */",
             "struct boot_label { unsigned short width, height; const unsigned char *pixels; };"]
    for name, (text, size) in LABELS.items():
        emit(lines, name, text, size, "BarlowCondensed-SemiBold.ttf")
    for digit in range(10):
        emit(lines, f"digit_{digit}", str(digit), 46, "JetBrainsMono-SemiBold.ttf")
    lines.extend(("static const struct boot_label *const boot_digits[] = {",
                  "    " + ", ".join(f"&boot_digit_{digit}" for digit in range(10)),
                  "};"))
    (HERE / "acm-bootstatus-type.h").write_text("\n".join(lines) + "\n", encoding="ascii")


if __name__ == "__main__":
    main()
