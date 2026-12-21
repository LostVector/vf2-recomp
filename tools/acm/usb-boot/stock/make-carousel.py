#!/usr/bin/env python3
"""Capture owned ROMs with local native frontends and package carousel panels."""
import argparse
import math
from pathlib import Path
import subprocess

from PIL import Image, ImageChops, ImageDraw, ImageEnhance, ImageFilter, ImageOps

SIZE = (414, 306)
VIEW = (29, 17, 385, 283)
RESAMPLE = Image.Resampling.LANCZOS


def capture(binary, rom, folder, name, frames, script=None):
    prefix = folder / name
    args = [binary, rom, "--headless", "--mute", "--no-sound-board", "--uncapped",
            "--frames", str(max(frames)), "--capture", prefix,
            "--capture-frames", ",".join(map(str, frames))]
    if script:
        args += ["--script", script]
    with (folder / f"{name}.log").open("wb") as log:
        subprocess.run(args, check=True, stdout=log, stderr=subprocess.STDOUT)


def blend(a, b, fraction):
    return tuple(round(x + (y - x) * fraction) for x, y in zip(a, b))


def frame():
    image = Image.new("RGBA", SIZE)
    pixels = image.load()
    for y in range(SIZE[1]):
        vertical = max(15 - y, y - 284, 0)
        if y > 284:
            color = blend((80, 187, 255), (0, 12, 255), min(1.0, vertical / 17))
            vertical /= 22
        else:
            color = (80, 187, 255)
            vertical /= 17
        for x in range(SIZE[0]):
            horizontal = max(27 - x, x - 386, 0) / 17
            if not (horizontal or vertical):
                continue
            alpha = round(255 * max(0, 1 - math.hypot(horizontal, vertical)) ** 2)
            if alpha:
                pixels[x, y] = (*color, alpha)
    ImageDraw.Draw(image).rectangle((27, 15, 386, 284), outline=(157, 252, 255, 255), width=2)
    return image


def game_logo(path, bounds, background, add_edge=False):
    image = Image.open(path).convert("RGB").crop(bounds)
    diff = ImageChops.difference(image, Image.new("RGB", image.size, background))
    red, green, blue = diff.split()
    alpha = ImageChops.lighter(ImageChops.lighter(red, green), blue)
    alpha = alpha.point(lambda distance: min(255, max(0, distance - 2) * 24))
    image.putalpha(alpha)
    image.thumbnail((324, 154), RESAMPLE)
    if add_edge:
        card = Image.new("RGBA", (image.width + 4, image.height + 4))
        edge = Image.new("L", card.size)
        edge.paste(image.getchannel("A"), (2, 2))
        card.paste((245, 247, 250, 255), (0, 0, *card.size), edge.filter(ImageFilter.MaxFilter(5)))
        card.alpha_composite(image, (2, 2))
        image = card
    return image


def panel(path, logo=None, crop=None):
    image = frame()
    shot = Image.open(path).convert("RGB")
    if crop:
        shot = shot.crop(crop)
    view = ImageOps.fit(shot, (VIEW[2] - VIEW[0], VIEW[3] - VIEW[1]), RESAMPLE)
    if logo is not None:
        view = ImageEnhance.Brightness(view).enhance(0.24)
    image.paste(view, VIEW[:2])
    if logo is not None:
        position = ((VIEW[0] + VIEW[2] - logo.width) // 2,
                    (VIEW[1] + VIEW[3] - logo.height) // 2)
        image.alpha_composite(logo, position)
    return image


def compose(folder, output):
    def shot(sequence, tick):
        return folder / f"{sequence}.{tick:06d}.png"

    vf2_logo = game_logo(shot("vf2", 4100), (4, 73, 493, 276), (184, 184, 184), add_edge=True)
    daytona_logo = game_logo(shot("daytona", 3200), (3, 65, 496, 311),
                             (255, 255, 255), add_edge=True)
    cards = (
        (50, panel(folder / "vf2-backdrop.png", vf2_logo),
         panel(shot("vf2-credited", 1400)), panel(shot("vf2-credited", 1190), crop=(0, 0, 496, 356))),
        (51, panel(shot("expert", 2150), daytona_logo, (0, 91, 386, 384)), panel(shot("expert", 2150)),
         panel(shot("beginner", 3770))),
    )
    output.mkdir(parents=True, exist_ok=True)
    for game, *images in cards:
        for slot, image in enumerate(images, 1):
            image.save(output / f"game_details_hi_{game:03d}_{slot}.png")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture_dir", type=Path)
    parser.add_argument("output_dir", type=Path)
    parser.add_argument("--vf2-bin", type=Path)
    parser.add_argument("--vf2-rom", type=Path)
    parser.add_argument("--vf2-backdrop", type=Path, help="upright, HUD-free VF2 fight capture")
    parser.add_argument("--daytona-bin", type=Path)
    parser.add_argument("--daytona-rom", type=Path)
    parser.add_argument("--beginner-script", type=Path)
    parser.add_argument("--expert-script", type=Path)
    parser.add_argument("--compose-only", action="store_true")
    args = parser.parse_args()
    folder = args.capture_dir.resolve()
    folder.mkdir(parents=True, exist_ok=True)
    if not args.compose_only:
        if not all([args.vf2_bin, args.vf2_rom, args.daytona_bin, args.daytona_rom,
                    args.beginner_script, args.expert_script, args.vf2_backdrop]):
            parser.error("capture requires both binaries, both ROMs, both Daytona replays, and a VF2 backdrop")
        credits = "at 1020\npress coin1 4\nat 1040\npress coin1 4\nat 1060\npress coin1 4\nat 1090\npress start1 6\n"
        credited = folder / "vf2-credited.txt"
        credited.write_text(credits + "at 1200\npress p1right 5\nat 1250\npress p1punch 5\n")
        with Image.open(args.vf2_backdrop) as backdrop:
            backdrop.save(folder / "vf2-backdrop.png")
        capture(args.vf2_bin.resolve(), args.vf2_rom, folder, "vf2", (4100,))
        capture(args.vf2_bin.resolve(), args.vf2_rom, folder, "vf2-credited", (1190, 1400), credited)
        capture(args.daytona_bin.resolve(), args.daytona_rom, folder, "daytona", (3200,))
        capture(args.daytona_bin.resolve(), args.daytona_rom, folder, "beginner", (3770,),
                args.beginner_script)
        capture(args.daytona_bin.resolve(), args.daytona_rom, folder, "expert", (2150,),
                args.expert_script)
    compose(folder, args.output_dir)


if __name__ == "__main__":
    main()
