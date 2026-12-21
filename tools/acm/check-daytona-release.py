#!/usr/bin/env python3
"""Offline ARM release gate for Daytona's original and alternate selectors."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import struct
import subprocess
import zlib

COURSE_IDS = (0, 2, 1)  # Guest order is Beginner, Intermediate, Expert.
LEFT, RIGHT, COIN, START, ACCEL = 105, 106, 60, 59, 30


def cases():
    for late in (False, True):
        route = "late" if late else "early"
        coin = 9372 if late else 340
        first = 9460 if late else 400
        for course in range(3):
            for mission in range(2):
                events = []

                def tap(tick, key, duration=6):
                    events.extend(((tick, key, 1), (tick + duration, key, 0)))

                tap(coin, COIN, 8)
                if not late:
                    tap(380, START, 8)
                for i, key in enumerate([RIGHT, RIGHT, LEFT, LEFT] + [RIGHT] * course):
                    tap(first + 13 * i, key)
                tap(9910 if late else 550, ACCEL, 8)
                start = 10200 if late else 760
                for i, key in enumerate([RIGHT, LEFT] + [RIGHT] * mission):
                    tap(start + 18 * i, key)
                tap(10300 if late else 840, ACCEL, 8)
                yield f"{route}-{course}-{mission}", 10600 if late else 1200, events
        yield f"{route}-repeat", (9800 if late else 650), [
            (coin, COIN, 1), (coin + 8, COIN, 0), (first, RIGHT, 1), (first + 90, RIGHT, 0)
        ]
        yield f"{route}-held", (9800 if late else 650), [
            (coin - 5, RIGHT, 1), (coin, COIN, 1), (coin + 8, COIN, 0),
            (first + 25, RIGHT, 0), (first + 27, RIGHT, 1), (first + 42, RIGHT, 0),
            (first + 50, RIGHT, 1), (first + 56, RIGHT, 0)
        ]


def load_trace(path):
    return [
        {key: int(value) for key, value in re.findall(r"(\w+)=(-?\d+)", line)}
        for line in path.read_text().splitlines() if line.startswith("ACM_STEER ")
    ]


def contains_order(values, expected):
    iterator = iter(values)
    return all(value in iterator for value in expected)


def committed(path):
    data = path.read_bytes()
    magic, version, bits, _, core_size, geometry_size, crc, _ = struct.unpack_from("<8sIIQIIII", data)
    assert (magic, version, bits) == (b"VF2ACM1\0", 1, 32), path
    assert len(data) == 40 + core_size + geometry_size and zlib.crc32(data[40:]) == crc, path
    # acm_checkpoint::header, model2a state_header, then 256 KiB of RAM 200.
    work = 40 + 24 + 0x40000
    return data[work + 0x1460], data[work + 0x1464]


def verify(root, prefix, name):
    route, test, *target = name.split("-")
    rows = load_trace(root / f"{prefix}-{name}.trace")
    late = route == "late"
    first = 9460 if late else 400
    course = [r for r in rows if r["live"] == 1]

    if target:
        transmission = [r for r in rows if r["live"] == 2
                        and r["tick"] >= (10200 if late else 760)]
        course_index, mission_index = int(test), int(target[0])
        assert contains_order((r["cursor"] for r in course), (0, 1, 2, 1, 0)), name
        assert contains_order((r["cursor"] for r in transmission), (0, 1, 0)), name
        assert course[-1]["cursor"] == course_index and transmission[-1]["cursor"] == mission_index, name
        assert any(r["tick"] > transmission[-1]["tick"] and r["live"] == 0 for r in rows), name
        assert committed(root / f"{prefix}-{name}.checkpoint") == (
            COURSE_IDS[course_index], mission_index
        ), name
    else:
        ticks = {row["tick"]: row for row in course}
        if test == "repeat":
            assert [(ticks[first + offset]["adc_out"], ticks[first + offset]["repeat"])
                    for offset in (0, 47, 48, 71, 72)] == [
                        (160, 48), (160, 1), (224, 24), (224, 1), (224, 24)
                    ], name
        else:
            assert course[0]["panel"] == 2 and course[0]["repeat"] == 0, name
            assert all(row["adc_out"] == 128 for row in course if row["tick"] < first + 50), name
            assert ticks[first + 45]["centered"] == 4 and ticks[first + 50]["adc_out"] == 160, name
    print(f"PASS {name}")


def run(args, fixture, case):
    name, limit, events = case
    prefix = args.binary.name
    stem = args.output / f"{prefix}-{name}"
    event_file = stem.with_suffix(".events")
    event_file.write_text("".join(f"{t} {k} {v}\n" for t, k, v in sorted(events)))
    # Source the same unmodified Daytona environment that the release launches.
    command = [
        "sh", "-c", '. "$1"; shift; exec "$@"', "selector-gate", str(args.daytona_env),
        args.qemu, "-E", f"LD_PRELOAD={fixture}", "-E", f"PANEL_EVENTS={event_file}",
        "-E", "DAYTONA_STOCK_OVERLAY=1", "-E", "ACM_STICK_CONTROLS=1",
        "-E", f"ACM_STEER_RECEIPT={stem.with_suffix('.trace')}",
        str(args.loader), "--library-path", args.libraries, str(args.binary), str(args.rom),
        "--headless", "--simulation-only", "--no-sound-board", "--frames", str(limit),
        "--nvram", str(stem.with_suffix(".nv")), "--save-state", str(stem.with_suffix(".checkpoint")),
    ]
    if stem.with_suffix(".nv").exists():
        raise FileExistsError(f"Use a fresh output directory: {stem}")
    with stem.with_suffix(".log").open("wb") as log:
        subprocess.run(command, check=True, stdout=log, stderr=subprocess.STDOUT)
    verify(args.output, prefix, name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=lambda p: Path(p).resolve())
    parser.add_argument("--binary", type=lambda p: Path(p).resolve())
    parser.add_argument("--rom", type=lambda p: Path(p).resolve())
    parser.add_argument("--loader", type=lambda p: Path(p).resolve())
    parser.add_argument("--libraries", help="Colon-separated ARM loader library paths")
    parser.add_argument("--daytona-env", type=lambda p: Path(p).resolve())
    parser.add_argument("--qemu", default="qemu-arm-static")
    parser.add_argument("--cc", default="arm-linux-gnueabihf-gcc")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--verify-only", metavar="BINARY_NAME")
    args = parser.parse_args()
    if args.verify_only:
        for name, _, _ in cases():
            verify(args.output, args.verify_only, name)
        return
    if not all((args.binary, args.rom, args.loader, args.libraries, args.daytona_env)):
        parser.error("--binary, --rom, --loader, --libraries and --daytona-env are required")
    args.output.mkdir(parents=True, exist_ok=True)
    fixture = args.output / "daytona-evdev.so"
    subprocess.run([args.cc, "-shared", "-fPIC", "-O2",
                    str(Path(__file__).with_name("check-daytona-evdev.c")),
                    "-ldl", "-o", str(fixture)], check=True)
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        list(pool.map(lambda case: run(args, fixture, case), cases()))


if __name__ == "__main__":
    main()