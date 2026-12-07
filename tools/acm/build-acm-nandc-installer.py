"""Build a RAM-only installer that writes only the nandc boot partition.

The source is the stock ACM-CFW install_uRamdisk. Its /init is replaced with
one that skips the nandb (env) write, its embedded data/nandc.img is replaced
with the rebuilt boot image, and data/nandb.img is dropped. Everything else
(tools, splash images, backup loop) is kept as-is.

Usage:
  build-acm-nandc-installer.py --install-uramdisk <data/install_uRamdisk> \
      --nandc <nandc.img> --init acm-install-nandc-init.sh --out <dir>
"""
import argparse
import gzip
import json
import pathlib

import acmimg


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--install-uramdisk", type=pathlib.Path, required=True)
    ap.add_argument("--nandc", type=pathlib.Path, required=True)
    ap.add_argument("--init", type=pathlib.Path, required=True)
    ap.add_argument("--out", type=pathlib.Path, required=True)
    args = ap.parse_args()

    args.out.mkdir(parents=True, exist_ok=True)
    source = args.install_uramdisk.read_bytes()
    nandc = args.nandc.read_bytes()
    init = args.init.read_bytes().replace(b"\r\n", b"\n")
    if b"cat /data/nandb.img" in init or b"> /dev/nandb" in init:
        raise SystemExit("installer init still writes nandb")
    if b"cat /data/nandc.img > /dev/nandc" not in init:
        raise SystemExit("installer init does not write nandc")

    template = acmimg.parse_uimage(source, "install_uRamdisk")
    if template["type"] != 3 or template["comp"] != 1:
        raise SystemExit("install_uRamdisk is not a gzip RAMDisk uImage")
    original = acmimg.parse_cpio(acmimg.gunzip_first(template["payload"]))
    names = [e["name"] for e in original]
    for required in ("init", "data/nandc.img", "data/nandb.img"):
        if names.count(required) != 1:
            raise SystemExit(f"source install_uRamdisk must contain one {required}")

    rebuilt = []
    for entry in original:
        if entry["name"] == "init":
            entry = dict(entry, data=init, mode=0o100755)
        elif entry["name"] == "data/nandc.img":
            entry = dict(entry, data=nandc)
        elif entry["name"] == "data/nandb.img":
            continue
        rebuilt.append(entry)

    payload = gzip.compress(acmimg.pack_cpio(rebuilt), compresslevel=9, mtime=0)
    image = acmimg.build_uimage(template, payload)
    out_path = args.out / "install_nandc_uRamdisk"
    out_path.write_bytes(image)

    # Read the output back the way the console will.
    check_image = acmimg.parse_uimage(out_path.read_bytes(), "install_nandc_uRamdisk")
    if not check_image["header_crc_ok"]:
        raise SystemExit("rebuilt installer header CRC is wrong")
    check = acmimg.parse_cpio(acmimg.gunzip_first(check_image["payload"]))
    check_names = [e["name"] for e in check]
    if "data/nandb.img" in check_names:
        raise SystemExit("rebuilt installer still contains data/nandb.img")
    got_nandc = next(e["data"] for e in check if e["name"] == "data/nandc.img")
    got_init = next(e["data"] for e in check if e["name"] == "init")
    if got_nandc != nandc:
        raise SystemExit("embedded nandc.img does not match")
    if got_init != init:
        raise SystemExit("embedded init does not match")
    for old, new in zip([e for e in original if e["name"] != "data/nandb.img"], check):
        if old["name"] != new["name"] or old["mode"] != new["mode"]:
            raise SystemExit(f"installer entry changed: {old['name']}")
        if old["name"] not in ("init", "data/nandc.img") and old["data"] != new["data"]:
            raise SystemExit(f"installer data changed: {old['name']}")

    manifest = {
        "source_install_uramdisk": {"size": len(source), "sha256": acmimg.sha256(source)},
        "nandc": {"size": len(nandc), "sha256": acmimg.sha256(nandc)},
        "init": {"size": len(init), "sha256": acmimg.sha256(init)},
        "output_install_uramdisk": {"size": len(image), "sha256": acmimg.sha256(image)},
        "writes": ["nandc"],
        "drops": ["data/nandb.img"],
    }
    (args.out / "installer-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    main()
