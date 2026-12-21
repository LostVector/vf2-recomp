#!/usr/bin/env python3
"""Reject isolated grass flashes in the left road during the Beginner replay."""
import argparse
from pathlib import Path

from PIL import Image


def green_fraction(path: Path) -> float:
    with Image.open(path) as source:
        rgb = source.convert("RGB")
        width, height = rgb.size
        region = rgb.crop((int(width * 0.05), int(height * 0.66),
                           int(width * 0.35), int(height * 0.94)))
        pixels = region.tobytes()
        rgb = zip(pixels[0::3], pixels[1::3], pixels[2::3])
        green = sum(g - r > 10 and g - b > 15 for r, g, b in rgb)
        return green / (region.width * region.height)


def main() -> bool:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefix", type=Path, help="Path given to --capture")
    args = parser.parse_args()
    frames = {frame: green_fraction(Path(f"{args.prefix}.{frame:06d}.png"))
              for frame in range(1497, 1520)}
    failures = [
        frame for frame in range(1498, 1519)
        if frames[frame] >= 0.45
        and max(frames[frame - 1], frames[frame + 1]) <= 0.15
    ]
    for frame in failures:
        print(f"frame {frame}: left road green coverage "
              f"{frames[frame - 1]:.1%}, {frames[frame]:.1%}, "
              f"{frames[frame + 1]:.1%}")
    if not failures:
        print("No isolated grass flash in frames 1498-1518")
    return bool(failures)


if __name__ == "__main__":
    raise SystemExit(main())
