#!/usr/bin/env python3
"""Generate the placeholder ID 50 art for the stock Astro City Mini menu.

The real cabinet art is not redistributed. These images only reserve the
ROM ID 50 slots with the game's plain name, at the exact pixel sizes and PNG
format (RGBA) the stock menu uses. The file set mirrors the stock per-game
set: title banner and control panel per language, plus the detail/overview
images.

Run from this directory:

    python3 make-art.py

Requires Pillow. The generated files are committed under images/.
"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

SIZES = {
    # Detail images.
    "images/game_details_hi_050_1.png": (414, 306),
    "images/game_details_hi_050_2.png": (414, 306),
    "images/game_details_hi_050_3.png": (414, 306),
    "images/new_game_050.png": (362, 282),
    "images/lang/0/game_details_low_050.png": (558, 196),
    "images/lang/1/game_details_low_050.png": (558, 196),
    "images/lang/2/game_details_low_050.png": (558, 196),
    "images/lang/3/game_details_low_050.png": (558, 196),
    "images/lang/0/game_overview_050.png": (499, 272),
    "images/lang/1/game_overview_050.png": (499, 272),
    "images/lang/2/game_overview_050.png": (499, 272),
    "images/lang/3/game_overview_050.png": (499, 272),
    # List title banner. The menu formats this name with %02d, so ID 50 is
    # title_50.png.
    "images/lang/0/title_50.png": (528, 44),
    "images/lang/1/title_50.png": (528, 44),
    "images/lang/2/title_50.png": (528, 44),
    "images/lang/3/title_50.png": (528, 44),
    # Control panel diagram shown on the details page.
    "images/lang/0/control_panel_050.png": (647, 272),
    "images/lang/1/control_panel_050.png": (647, 272),
    "images/lang/2/control_panel_050.png": (647, 272),
    "images/lang/3/control_panel_050.png": (647, 272),
}

BACKGROUND = (27, 36, 48, 255)
TEXT = (245, 245, 245, 255)
BORDER = (78, 96, 120, 255)
FONT = Path(r"C:\Windows\Fonts\arialbd.ttf")
LABEL = "Virtua Fighter 2"


def make(path: Path, size: tuple[int, int]) -> None:
    width, height = size
    image = Image.new("RGBA", size, BACKGROUND)
    draw = ImageDraw.Draw(image)
    draw.rectangle((0, 0, width - 1, height - 1), outline=BORDER, width=3)

    # Start near the stock text proportion, then shrink until the label fits
    # both the width and the height of the slot.
    font_size = max(10, min(int(width / 10.5), int(height * 0.55)))
    while font_size > 9:
        font = ImageFont.truetype(str(FONT), font_size)
        box = draw.textbbox((0, 0), LABEL, font=font)
        if box[2] - box[0] <= width * 0.88 and box[3] - box[1] <= height * 0.55:
            break
        font_size -= 1
    box = draw.textbbox((0, 0), LABEL, font=font)
    x = (width - (box[2] - box[0])) / 2 - box[0]
    y = (height - (box[3] - box[1])) / 2 - box[1]
    draw.text((x, y), LABEL, font=font, fill=TEXT)

    path.parent.mkdir(parents=True, exist_ok=True)
    image.save(path, "PNG")


def main() -> None:
    here = Path(__file__).resolve().parent
    for name, size in SIZES.items():
        make(here / name, size)
        print(name, size)


if __name__ == "__main__":
    main()
