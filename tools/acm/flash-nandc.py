"""Install a verified Astro City Mini nandc image through the Windows FEL helper."""

import argparse
import hashlib
from datetime import datetime
from pathlib import Path
import subprocess
import sys


def note(log, message):
    line = f"{datetime.now().isoformat(timespec='milliseconds')} {message}"
    print(line, flush=True)
    log.write(line.encode("utf-8") + b"\n")


def verify(path, expected, log):
    actual = hashlib.sha256(path.read_bytes()).hexdigest()
    if actual != expected:
        raise ValueError(f"SHA-256 mismatch for {path}: {actual}")
    note(log, f"SHA-256 {actual}  {path}")


def flash(installer, expected, tools, log, run=subprocess.run):
    package = tools / "package/acm-install_20221203"
    fel = package / "data/sunxi-fel.exe"
    helper = package / "data/sunxi-fel-handshake.exe"
    uboot = tools / "vf2-recomp/build/acm/u-boot-acm-lcd.bin"
    verify(installer, expected, log)
    verify(uboot, "425f5f15dee05516e30e10eeddb19e43f81387186ac830633d1da2518dfc1e96", log)
    for path in (fel, helper, package / "data/fes1.bin", package / "data/uImage"):
        if not path.is_file():
            raise FileNotFoundError(path)

    while True:
        note(log, "Listening for FEL")
        result = run([str(helper)], cwd=package, stdout=log, stderr=subprocess.STDOUT)
        helper_status = result.returncode & 0xFFFFFFFF
        note(log, f"Handshake exit {result.returncode} (0x{helper_status:08X})")
        devices = run(
            ["pnputil.exe", "/enum-devices", "/connected", "/deviceid", r"USB\VID_1F3A&PID_EFE8"],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        )
        log.write(devices.stdout)
        if devices.returncode:
            raise RuntimeError(f"FEL enumeration failed with exit {devices.returncode}")
        fel_present = b"VID_1F3A&PID_EFE8" in devices.stdout.upper()
        if helper_status == 0xC0000005:
            if fel_present:
                note(log, "Handshake access violation after FEL enumerated (VID_1F3A&PID_EFE8)")
            else:
                note(log, "Handshake access violation without FEL enumeration; retrying")
        if fel_present:
            break

    steps = [
        ["write", "0x2000", r"data\fes1.bin"],
        ["exe", "0x2000"],
        ["write", "0x43800000", r"data\uImage"],
        ["write", "0x48000000", str(installer)],
        ["write", "0x47000000", str(uboot)],
        ["exe", "0x47000000"],
    ]
    for step, arguments in enumerate(steps, 1):
        if step == 4:
            verify(installer, expected, log)
        command = [str(fel), "-v", "-p", *arguments]
        note(log, f"Step {step} {subprocess.list2cmdline(command)}")
        result = run(command, cwd=package, stdout=log, stderr=subprocess.STDOUT)
        note(log, f"Step {step} exit {result.returncode}")
        if result.returncode:
            return result.returncode
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("installer", type=Path)
    parser.add_argument("sha256")
    args = parser.parse_args()
    installer = args.installer.resolve()
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S-%f")
    log_path = installer.parent / f"flash-nandc-{stamp}.log"
    with log_path.open("xb", buffering=0) as log:
        note(log, f"Log {log_path}")
        try:
            return flash(installer, args.sha256.lower(), Path.home() / "Downloads/astro-city-mini-tools", log)
        except (OSError, ValueError, RuntimeError) as error:
            note(log, str(error))
            return 1
        except KeyboardInterrupt:
            note(log, "Interrupted")
            return 130


if __name__ == "__main__":
    sys.exit(main())
