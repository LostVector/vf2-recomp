"""Train the instrumented Daytona build and retrieve its own device profiles."""
import argparse
from pathlib import Path
import re
import shlex
import time
import zlib

from usb_client import Client


ROOT = Path(__file__).resolve().parents[2]
DAYTONA = "/run/daytona"
PROFILE = f"{DAYTONA}/trial/pgo"
BUSYBOX = "/stock/bin/busybox"
COURSES = {
    "beginner": (4700, "daytona-race.txt"),
    "intermediate": (5150, "daytona-race-intermediate-corrected.txt"),
    "expert": (4386, "daytona-race-expert-corrected.txt"),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("course", choices=COURSES)
    parser.add_argument("--binary", type=Path, default=ROOT / "build/daytona/pgo/daytona-pgo-generate-acm")
    parser.add_argument("--rom", type=Path, default=ROOT / "roms/daytona.zip")
    args = parser.parse_args()
    frames, script = COURSES[args.course]
    output = ROOT / f"build/daytona/pgo/training-{args.course}"
    if output.exists():
        parser.error(f"move the existing training directory before retrying: {output}")
    files = [args.binary, args.rom, ROOT / "tools/acm" / script]
    launcher = ROOT / "tools/acm/run-daytona-on-device.sh"
    atlas = "export VF2_ATLAS_LIMIT_MB=16"
    layout = launcher.read_text(encoding="utf-8")
    if layout.count(atlas) != 1:
        parser.error("expected one atlas limit in the Daytona launcher")
    for file in files:
        if not file.is_file():
            parser.error(f"missing input: {file}")

    device = Client(timeout=8000)
    home = f"{DAYTONA}/trial/pgo-stage"
    output.mkdir(parents=True)
    training_launcher = output / "run-game"
    training_launcher.write_text(layout.replace(atlas, "export VF2_ATLAS_LIMIT_MB=8"),
                                 encoding="utf-8", newline="\n")
    scratch = []
    started = False
    completed = False

    def command(line):
        exit_code, payload = device.execute(line)
        if exit_code:
            raise RuntimeError(f"{line} returned {exit_code}: {payload.decode(errors='replace')}")
        return payload.decode(errors="replace").strip()

    def upload(local, remote, executable=False):
        scratch.append(remote)
        _, upload_crc = device.upload(local, remote)
        expected = f"{zlib.crc32(local.read_bytes()):08x}"
        if f"{upload_crc:08x}" != expected or command(f"/bin/crc32 {remote}").split()[0] != expected:
            raise RuntimeError(f"CRC mismatch for {remote}")
        if executable:
            device.chmod(remote)

    try:
        command(f"test ! -e {PROFILE} && test ! -e {home}")
        command(f"{BUSYBOX} mkdir {PROFILE} {home}")
        for local, name in zip(files, ("daytona-acm", "daytona.zip", "replay"), strict=True):
            upload(local, f"{home}/{name}", name == "daytona-acm")
        upload(training_launcher, f"{home}/run-game", executable=True)
        log, status, nvram = (f"{home}/{name}" for name in ("run.log", "exit", "cabinet.nv"))
        scratch.extend((log, status, nvram))
        launch = (
            f"DAYTONA_HOME={home} DAYTONA_FULL_DRAW=1 DAYTONA_RMP_FIFO=1 "
            f"{home}/run-game --frames {frames} --script {home}/replay --release-rom"
        )
        (output / "command.txt").write_text(launch + "\n", encoding="utf-8")
        command(f"( {launch} >{log} 2>&1; echo $? >{status} ) </dev/null >/dev/null 2>&1 &")
        started = True
        deadline = time.monotonic() + 600
        while time.monotonic() < deadline:
            rc, value = device.execute(f"cat {status} 2>/dev/null")
            if rc == 0:
                completed = True
                break
            time.sleep(2)
        if not completed:
            raise TimeoutError(f"Training continues on the Mini. Inspect {status} before retrying.")
        device.download(log, output / "run.log")
        if value.strip() != b"0":
            raise RuntimeError(f"training exited {value.decode().strip()}. See {output / 'run.log'}")
        if f"{frames} frames," not in (output / "run.log").read_text(errors="replace"):
            raise RuntimeError("training log lacks the requested frame count")
        names = command(f"{BUSYBOX} ls -1 {PROFILE}").splitlines()
        if len(names) != 7 or not all(re.fullmatch(r"[A-Za-z0-9_.#-]+\.gcda", name) for name in names):
            raise RuntimeError(f"unexpected profile files: {names}")
        for name in names:
            remote = f"{PROFILE}/{name}"
            scratch.append(remote)
            device.download(remote, output / name)
        print(f"Saved {len(names)} profile files for {args.course} in {output.relative_to(ROOT)}")
    finally:
        try:
            if scratch and (completed or not started):
                command(f"{BUSYBOX} rm -f " + " ".join(shlex.quote(path) for path in scratch))
                command(f"{BUSYBOX} rmdir {home} {PROFILE}")
        finally:
            device.close()


if __name__ == "__main__":
    main()
