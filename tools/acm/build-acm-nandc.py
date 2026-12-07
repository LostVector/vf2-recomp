"""Build the persistent ACM-CFW boot partition fix.

Takes the installed nandc.img (FAT12 with UIMAGE and URAMDISK), replaces the
URAMDISK's /init with one that waits up to 30 seconds for /dev/sda1, and keeps
everything else byte-for-byte: the UIMAGE file, the other cpio entries, and
the FAT boot sector. No NAND write happens here; the output is an image file.

Usage:
  build-acm-nandc.py --nandc <installed nandc.img> --init acm-init-30.sh \
      --out <directory>
"""
import argparse
import gzip
import json
import pathlib

import acmimg


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--nandc", type=pathlib.Path, required=True,
                    help="installed ACM-CFW nandc.img to use as the base")
    ap.add_argument("--init", type=pathlib.Path, required=True,
                    help="replacement /init (acm-init-30.sh)")
    ap.add_argument("--out", type=pathlib.Path, required=True)
    args = ap.parse_args()

    args.out.mkdir(parents=True, exist_ok=True)
    base = args.nandc.read_bytes()
    init = args.init.read_bytes().replace(b"\r\n", b"\n")
    if b"if [[ $i -eq 30 ]];" not in init or b"acm-diag.log" in init:
        raise SystemExit("init is not the production 30-attempt init")

    fat = acmimg.Fat12(base)
    uramdisk_blob = fat.read_file("URAMDISK")
    uimage_blob = fat.read_file("UIMAGE")
    template = acmimg.parse_uimage(uramdisk_blob, "URAMDISK")
    if template["type"] != 3 or template["comp"] != 1:
        raise SystemExit("URAMDISK is not a gzip RAMDisk uImage")

    original = acmimg.parse_cpio(acmimg.gunzip_first(template["payload"]))
    names = [e["name"] for e in original]
    if names.count("init") != 1:
        raise SystemExit("URAMDISK must contain exactly one /init")
    old_init = next(e for e in original if e["name"] == "init")
    (args.out / "acm_init.orig").write_bytes(old_init["data"])

    patched = []
    for entry in original:
        if entry["name"] == "init":
            entry = dict(entry, data=init, mode=0o100755)
        patched.append(entry)

    payload = gzip.compress(acmimg.pack_cpio(patched), compresslevel=9, mtime=0)
    new_uramdisk = acmimg.build_uimage(template, payload)

    fat.replace_file("URAMDISK", new_uramdisk)
    out_path = args.out / "nandc.img"
    out_path.write_bytes(fat.image)

    # Read the output back the way the console will.
    check = acmimg.Fat12(out_path.read_bytes())
    check.verify("URAMDISK", new_uramdisk)
    if check.read_file("UIMAGE") != uimage_blob:
        raise SystemExit("UIMAGE changed while rebuilding nandc.img")
    check_uramdisk = acmimg.parse_uimage(check.read_file("URAMDISK"), "URAMDISK")
    check_cpio = acmimg.parse_cpio(acmimg.gunzip_first(check_uramdisk["payload"]))
    check_init = [e for e in check_cpio if e["name"] == "init"]
    if len(check_init) != 1 or check_init[0]["data"] != init:
        raise SystemExit("rebuilt nandc.img does not contain the expected init")
    for old, new in zip(original, check_cpio):
        if old["name"] != new["name"] or old["mode"] != new["mode"]:
            raise SystemExit(f"cpio entry changed: {old['name']}")
        if old["name"] != "init" and old["data"] != new["data"]:
            raise SystemExit(f"cpio data changed: {old['name']}")

    manifest = {
        "base_nandc": {"size": len(base), "sha256": acmimg.sha256(base)},
        "output_nandc": {"size": out_path.stat().st_size,
                         "sha256": acmimg.sha256(out_path.read_bytes())},
        "uimage": {"size": len(uimage_blob), "sha256": acmimg.sha256(uimage_blob)},
        "uramdisk": {
            "old_size": len(uramdisk_blob), "old_sha256": acmimg.sha256(uramdisk_blob),
            "new_size": len(new_uramdisk), "new_sha256": acmimg.sha256(new_uramdisk),
        },
        "init": {"old_size": len(old_init["data"]),
                 "old_sha256": acmimg.sha256(old_init["data"]),
                 "new_size": len(init), "new_sha256": acmimg.sha256(init)},
        "usb_attempts": 30,
    }
    (args.out / "nandc-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    main()
