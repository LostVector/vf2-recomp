#!/usr/bin/env python3
"""Generate the placeholder ID 50 art for the stock Astro City Mini menu.

The real cabinet art is not redistributed. These images only reserve the
ROM ID 50 slots with the game's plain name, at the exact pixel sizes and PNG
format (RGBA) the stock menu uses. The file set mirrors the stock per-game
set: list banner and control panel per language, plus the detail/overview
images.

Measured from the stock set (ID 1 and friends):

* The list banner (lang/N/title_NN.png, 528x44) is cut-out art on a fully
  transparent background. The name is black, its cap height is 26 px, and the
  cap top sits at y=9 (baseline y=35). The stock row starts with a 40 px red
  genre badge at x=3, y=2 and the name starts at x=46, so our text stays at
  x=46 and x=0..45 stays transparent. The badge is not shipped: the device
  copies the unit's own badge out of title_01.png into that gap at boot
  (tools/acm/usb-boot/compose-icon.c).
* The font is Source Han Sans JP Bold, the font the menu itself loads
  (usr/astro/datas/SourceHanSansJP-Bold.otf). Rendering "VIRTUA FIGHTER"
  with it and comparing the ink masks to stock title_01.png gives an IoU of
  0.81, versus 0.58 for Arial Bold. The stock advance is 262 px where the
  font gives 288, so the row is condensed to 0.91 horizontally.
* The detail text block (lang/N/game_details_low_NN.png) is white text with
  a blue (0,90,255) glow on transparent; four lines, first cap top y=28,
  26 px Source Han Sans JP Bold, with a 36 px line pitch. Native labels
  start at x=105 in English and x=156 in the other languages. A fixed colon
  and value column start at x=261 and x=278. The panel has four fields.
* Everything else is a screenshot or hardware diagram, also transparent.

The screenshot and control-panel slots cannot be reproduced without copying
artwork, so they carry the game name as a centred title card in the same
white-and-blue style as the detail text.

Run from this directory, pointing at the stock font extracted from a nandd
image or the running console:

    python3 make-art.py --font /path/to/SourceHanSansJP-Bold.otf

Requires Pillow. The generated files are committed under images/.
"""
from __future__ import annotations

import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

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
    # List banner. The menu formats this name with %02d, so ID 50 is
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

TRANSPARENT = (0, 0, 0, 0)
INK = (0, 0, 0, 255)
PAPER = (255, 255, 255, 255)
GLOW = (0, 90, 255, 255)

LABEL = "VIRTUA FIGHTER 2"

# Stock list-row metrics (see the module docstring). The stock row starts
# with a 40 px genre badge at x=3, y=2; the name starts at x=46. The badge is
# not shipped: the device composes the unit's own title_01.png badge into the
# transparent gap at boot (tools/acm/usb-boot/compose-icon.c).
ROW_CAP = 26
ROW_LEFT = 46
ROW_TOP = 9
ROW_CONDENSE = 0.91

# Language IDs and the detail panel's four fixed fields.
DETAIL_LABELS = (
    ("著作", "稼働", "基板", "ジャンル"),
    ("Copyright", "Release", "PCB", "Game genre"),
    ("版權", "發行", "系統", "遊戲類型"),
    ("版权", "发行", "系统", "游戏类型"),
)
FIGHTING = ("格闘", "Fighting", "格鬥", "格斗")
RACING = ("レース", "Race", "競速", "竞速")

FONT_CANDIDATES = [
    Path("usr/astro/datas/SourceHanSansJP-Bold.otf"),
    Path(r"C:\Windows\Fonts\arialbd.ttf"),
]


def find_font(explicit: str | None) -> Path:
    if explicit:
        path = Path(explicit)
        if not path.is_file():
            raise SystemExit(f"font not found: {path}")
        return path
    for candidate in FONT_CANDIDATES:
        if candidate.is_file():
            return candidate
    raise SystemExit(
        "stock font not found; pass --font /path/to/SourceHanSansJP-Bold.otf"
    )


_cache: dict[tuple[str, int], ImageFont.FreeTypeFont] = {}


def font_for_cap(path: Path, cap: int) -> ImageFont.FreeTypeFont:
    """Return the size whose capital H is exactly `cap` pixels tall."""
    key = (str(path), cap)
    if key in _cache:
        return _cache[key]
    probe = Image.new("L", (64, 64), 0)
    draw = ImageDraw.Draw(probe)
    best = None
    for size in range(max(6, cap // 2), cap * 3):
        font = ImageFont.truetype(str(path), size)
        box = draw.textbbox((0, 0), "H", font=font)
        height = box[3] - box[1]
        if best is None or abs(height - cap) < abs(best[0] - cap):
            best = (height, size)
        if height > cap + 2:
            break
    font = ImageFont.truetype(str(path), best[1])
    _cache[key] = font
    return font


def ink(text: str, path: Path, cap: int, colour) -> Image.Image:
    """Render `text` and crop it to its ink box on a transparent tile."""
    font = font_for_cap(path, cap)
    tile = Image.new("RGBA", (max(8, len(text) * cap * 3), cap * 4), TRANSPARENT)
    draw = ImageDraw.Draw(tile)
    # Anchor at the baseline so every call puts the cap top at the same place.
    draw.text((0, cap * 2), text, font=font, fill=colour, anchor="ls")
    box = tile.getbbox()
    return tile.crop(box)


def place(canvas: Image.Image, stamp: Image.Image, left: int, top: int,
          condense: float = 1.0) -> None:
    if condense != 1.0:
        stamp = stamp.resize(
            (max(1, round(stamp.width * condense)), stamp.height),
            Image.LANCZOS,
        )
    canvas.alpha_composite(stamp, (left, top))


def glow_text(canvas: Image.Image, text: str, path: Path, cap: int,
              left: int, top: int, condense: float = 1.0) -> None:
    """White text with the stock blue halo."""
    body = ink(text, path, cap, (255, 255, 255, 255))
    if condense != 1.0:
        body = body.resize(
            (max(1, round(body.width * condense)), body.height), Image.LANCZOS
        )

    pad = 12
    halo = Image.new("RGBA", (body.width + pad * 2, body.height + pad * 2),
                     TRANSPARENT)
    tint = Image.new("RGBA", body.size, (0, 90, 255, 255))
    tint.putalpha(body.getchannel("A").point(lambda a: min(255, int(a * 0.75))))
    halo.alpha_composite(tint, (pad, pad))
    halo = halo.filter(ImageFilter.GaussianBlur(4))

    stroke = Image.new("RGBA", body.size, TRANSPARENT)
    mask = body.getchannel("A").filter(ImageFilter.MaxFilter(3))
    stroke.paste((0, 90, 255, 255), (0, 0), mask)
    stroke.putalpha(mask)

    layer = Image.new("RGBA", halo.size, TRANSPARENT)
    layer.alpha_composite(halo, (0, 0))
    layer.alpha_composite(stroke, (pad, pad))
    layer.alpha_composite(body, (pad, pad))
    canvas.alpha_composite(layer, (left - pad, top - pad))


def title_row(path: Path, size: tuple[int, int], font: Path) -> None:
    canvas = Image.new("RGBA", size, TRANSPARENT)
    place(canvas, ink(LABEL, font, ROW_CAP, INK), ROW_LEFT, ROW_TOP,
          ROW_CONDENSE)
    path.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(path, "PNG")


def detail_block(
    size: tuple[int, int], font: Path, language: int, values: tuple[str, ...]
) -> Image.Image:
    """Render the four native detail fields in their fixed columns."""
    mask = Image.new("L", size)
    text = ImageDraw.Draw(mask)
    face = ImageFont.truetype(str(font), 26)
    label_left = 105 if language == 1 else 156
    # The stock JP font does not contain these Simplified Chinese glyphs.
    # Noto Sans CJK is the corresponding Source Han Sans design.
    fallback = None
    if language == 3:
        fonts = Path(__file__).resolve().parents[4] / "assets" / "fonts"
        fallback = ImageFont.truetype(str(fonts / "NotoSansSC-Bold.ttf"), 26)

    def draw_line(x: int, baseline: int, word: str) -> None:
        if fallback is None or not any(c in "发统戏竞" for c in word):
            text.text((x, baseline), word, fill=255, font=face, anchor="ls")
            return
        for character in word:
            glyph_font = fallback if character in "发统戏竞" else face
            text.text((x, baseline), character, fill=255, font=glyph_font, anchor="ls")
            x += round(glyph_font.getlength(character))

    for row, (label, value) in enumerate(zip(DETAIL_LABELS[language], values, strict=True)):
        baseline = 50 + 36 * row
        draw_line(label_left, baseline, label)
        text.text((261, baseline + 1), ":", fill=255, font=face, anchor="ls")
        draw_line(279 if row == 1 else 278, baseline, value)

    outline = mask.filter(ImageFilter.MaxFilter(3))
    halo = Image.new("RGBA", size, GLOW)
    halo.putalpha(outline.filter(ImageFilter.GaussianBlur(6)))
    edge = Image.new("RGBA", size, (0, 102, 255, 255))
    edge.putalpha(outline)
    ink = Image.new("RGBA", size, PAPER)
    ink.putalpha(mask)
    halo.alpha_composite(edge)
    halo.alpha_composite(ink)
    return halo


def title_card(path: Path, size: tuple[int, int], font: Path) -> None:
    width, height = size
    canvas = Image.new("RGBA", size, TRANSPARENT)
    cap = max(18, min(30, round(height * 0.1)))
    body = ink(LABEL, font, cap, PAPER)
    # Leave room for the halo on both sides.
    while cap > 12 and body.width + 28 > width * 0.94:
        cap -= 1
        body = ink(LABEL, font, cap, PAPER)
    left = max(14, (width - body.width) // 2)
    glow_text(canvas, LABEL, font, cap, left, max(12, (height - cap) // 2))
    path.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(path, "PNG")


def main() -> None:
    global LABEL
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--font", help="path to SourceHanSansJP-Bold.otf")
    parser.add_argument("--daytona", action="store_true", help="generate the Daytona ID 51 placeholders")
    parser.add_argument("--details-only", action="store_true", help="regenerate only the text panels")
    args = parser.parse_args()
    if args.daytona:
        LABEL = "DAYTONA USA"

    font = find_font(args.font)
    print("font:", font)

    here = Path(__file__).resolve().parent
    for name, size in SIZES.items():
        if args.daytona:
            name = name.replace("_050", "_051").replace("title_50.png", "title_51.png")
        if args.details_only and "game_details_low" not in name:
            continue
        target = here / name
        if name.endswith(("title_50.png", "title_51.png")):
            title_row(target, size, font)
        elif "game_details_low" in name:
            language = int(target.parent.name)
            pcb = "MODEL2" if args.daytona else "MODEL2A"
            genre = (RACING if args.daytona else FIGHTING)[language]
            detail_block(size, font, language, ("©SEGA", "1994", pcb, genre)).save(target)
        else:
            title_card(target, size, font)
        print(name, size)


if __name__ == "__main__":
    main()
