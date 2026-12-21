import gzip
import hashlib
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import acmimg

here = Path(__file__).resolve().parent
if len(sys.argv) != 3:
    raise SystemExit("Usage: build.py <archived-install-staging> <output-directory>")
stage = Path(sys.argv[1])
output = Path(sys.argv[2])
output.mkdir(parents=True, exist_ok=True)
old = stage / "install-xz-fixed/install_nandc_status_uRamdisk"
template = acmimg.parse_uimage(old.read_bytes(), str(old))
entries = acmimg.parse_cpio(acmimg.gunzip_first(template["payload"]))
by_name = {entry["name"]: entry for entry in entries}
for name, source, expected in (
    ("data/nandc.img", stage / "boot-screen-release-candidates/R1b/candidate-nandc.img",
     "01f2ab79bf7dac48c118de90b2cba62ffcc6aa81d61616a9d0c34fbfb355d877"),
    ("data/prior.img", stage / "candidate-nandc-xz-fixed.img",
     "da8256abfa3178e2f494a57075b5d937d659022a60911b3d45eff611c8615f54"),
):
    data = source.read_bytes()
    assert len(data) == 8388608 and hashlib.sha256(data).hexdigest() == expected
    print(expected, source.name)
    by_name[name] = dict(by_name["data/nandc.img"], name=name, data=data)

recovery_file = stage / "nandc-read/backup-read-uRamdisk"
recovery = acmimg.parse_uimage(recovery_file.read_bytes(), str(recovery_file))
for entry in acmimg.parse_cpio(acmimg.gunzip_first(recovery["payload"])):
    if entry["name"] in {"ramtest", "ramtest/lcd-stage", "bin/busybox"}:
        if entry["name"] == "bin/busybox":
            by_name["bin/recovery"] = dict(entry, name="bin/recovery")
        else:
            by_name[entry["name"]] = entry
by_name["init"]["data"] = (here / "init").read_bytes().replace(b"\r\n", b"\n").replace(
    b'/bin/busybox', b'/bin/recovery'
)
by_name["ramtest/io"] = dict(by_name["init"], name="ramtest/io",
                            data=(here / "io").read_bytes().replace(b"\r\n", b"\n"))
# BusyBox selects an applet from its executable name. Keep both binaries named busybox.
by_name["bin/recovery"]["name"] = "ramtest/busybox"
by_name["init"]["data"] = by_name["init"]["data"].replace(b"/bin/recovery", b"/ramtest/busybox")
keep = (
    ".", "bin", "bin/busybox", "bin/sh", "lib", "lib/libc.so.6",
    "lib/libm.so.6", "lib/ld-linux-armhf.so.3", "ramtest", "bin/recovery",
    "ramtest/lcd-stage", "ramtest/io", "data", "data/nandc.img", "data/prior.img", "init",
)
packed = acmimg.pack_cpio([dict(by_name[name], ino=i) for i, name in enumerate(keep, 1)])
(output / "installer.cpio").write_bytes(packed)
image = acmimg.build_uimage(template, gzip.compress(packed, mtime=0))
dest = output / "install-r1b-uRamdisk"
expected = "9887bfa6e924c763ab67cbdae8893e0ed1af28e8bc671b21e07be8d28a613237"
assert hashlib.sha256(image).hexdigest() == expected
dest.write_bytes(image)
check = acmimg.parse_uimage(dest.read_bytes(), str(dest))
assert check["header_crc_ok"] and acmimg.gunzip_first(check["payload"]) == packed
print(hashlib.sha256(image).hexdigest(), dest.name)