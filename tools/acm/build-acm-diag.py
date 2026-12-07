"""Build a RAM-only ACM-CFW diagnostic uRamdisk.

Inputs come from the ACM-CFW installer package:
  data/install_uRamdisk -> contains data/nandc.img (FAT12)
  nandc.img             -> UIMAGE (kernel) and URAMDISK (initramfs)

Outputs:
  acm_uimage.bin        ACM-CFW kernel, written to 0x43800000
  acm-diag-uramdisk     patched URAMDISK, written to 0x48000000

The patch only replaces /init: 30 one-second USB attempts plus a step log on
the stick. No NAND image is produced or written.
"""
import argparse
import gzip
import hashlib
import json
import pathlib
import struct
import zlib

MAGIC = b"\x27\x05\x19\x56"


def crc32(blob):
    return zlib.crc32(blob) & 0xFFFFFFFF


def sha256(blob):
    return hashlib.sha256(blob).hexdigest()


def uimage_candidates(blob):
    pos = 0
    while True:
        start = blob.find(MAGIC, pos)
        if start < 0:
            return
        if start + 64 <= len(blob):
            hdr = blob[start:start + 64]
            (_magic, hcrc, _time, size, _load, _ep, dcrc, os_, arch,
             image_type, comp, name) = struct.unpack(">IIIIIIIBBBB32s", hdr)
            if start + 64 + size <= len(blob):
                payload = blob[start + 64:start + 64 + size]
                if crc32(payload) == dcrc:
                    check = bytearray(hdr)
                    struct.pack_into(">I", check, 4, 0)
                    yield {
                        "offset": start,
                        "header": hdr,
                        "payload": payload,
                        "type": image_type,
                        "comp": comp,
                        "os": os_,
                        "arch": arch,
                        "name": name.rstrip(b"\0").decode(errors="replace"),
                        "header_crc_ok": crc32(check) == hcrc,
                    }
        pos = start + 1


def parse_cpio(blob):
    entries = []
    pos = 0
    while pos + 110 <= len(blob):
        hdr = blob[pos:pos + 110]
        if hdr[:6] != b"070701":
            raise ValueError(f"bad cpio magic at {pos}: {hdr[:6]!r}")
        fields = [int(hdr[6 + i * 8:14 + i * 8], 16) for i in range(13)]
        mode, size, ns = fields[1], fields[6], fields[11]
        name = blob[pos + 110:pos + 110 + ns - 1].decode()
        data_start = (pos + 110 + ns + 3) & ~3
        data = blob[data_start:data_start + size]
        pos = (data_start + size + 3) & ~3
        if name == "TRAILER!!!":
            break
        entries.append((name, mode, data))
    return entries


def pack_cpio(entries):
    out = bytearray()
    for ino, (name, mode, data) in enumerate(entries + [("TRAILER!!!", 0, b"")], 1):
        namebytes = name.encode() + b"\0"
        fields = [ino, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(namebytes), 0]
        out += b"070701" + "".join(f"{x:08x}" for x in fields).encode() + namebytes
        out += b"\0" * (-len(out) % 4)
        out += data
        out += b"\0" * (-len(out) % 4)
    return bytes(out)


def gunzip_first(blob):
    d = zlib.decompressobj(31)
    return d.decompress(blob) + d.flush()


def read_fat_file(image, wanted):
    """Read one 8.3 file from a FAT12 image (the ACM-CFW nandc boot image)."""
    bps = struct.unpack_from("<H", image, 11)[0]
    spc = image[13]
    reserved = struct.unpack_from("<H", image, 14)[0]
    nfats = image[16]
    root_entries = struct.unpack_from("<H", image, 17)[0]
    fat_size = struct.unpack_from("<H", image, 22)[0]
    total = struct.unpack_from("<H", image, 19)[0] or struct.unpack_from("<I", image, 32)[0]
    root_dir_sectors = (root_entries * 32 + bps - 1) // bps
    first_data = reserved + nfats * fat_size + root_dir_sectors
    fat_start = reserved * bps
    root_start = (reserved + nfats * fat_size) * bps
    if total * bps > len(image):
        raise SystemExit("nandc.img is smaller than its FAT boot sector claims")

    def fat_entry(cluster):
        off = fat_start + cluster + cluster // 2
        value = struct.unpack_from("<H", image, off)[0]
        return (value >> 4) if (cluster & 1) else (value & 0x0FFF)

    for index in range(root_entries):
        entry = image[root_start + index * 32:root_start + index * 32 + 32]
        if len(entry) < 32 or entry[0] == 0:
            break
        if entry[0] == 0xE5 or entry[11] & 0x0F == 0x0F:
            continue
        base = entry[0:8].decode("ascii", "replace").rstrip()
        ext = entry[8:11].decode("ascii", "replace").rstrip()
        name = f"{base}.{ext}" if ext else base
        if name.upper() != wanted.upper():
            continue
        cluster = struct.unpack_from("<H", entry, 26)[0]
        size = struct.unpack_from("<I", entry, 28)[0]
        data = bytearray()
        seen = set()
        while 2 <= cluster < 0xFF8 and len(data) < size:
            if cluster in seen:
                raise SystemExit(f"FAT loop reading {wanted}")
            seen.add(cluster)
            off = (first_data + (cluster - 2) * spc) * bps
            data += image[off:off + spc * bps]
            cluster = fat_entry(cluster)
        return bytes(data[:size])
    raise SystemExit(f"{wanted} not found in the nandc FAT image")


def parse_uimage(blob, label):
    if blob[:4] != MAGIC:
        raise SystemExit(f"{label} is not a u-boot image")
    hdr = blob[:64]
    (_magic, hcrc, _time, size, _load, _ep, dcrc, os_, arch,
     image_type, comp, name) = struct.unpack(">IIIIIIIBBBB32s", hdr)
    if 64 + size > len(blob):
        raise SystemExit(f"{label} header size {size} exceeds file")
    payload = blob[64:64 + size]
    if crc32(payload) != dcrc:
        raise SystemExit(f"{label} data CRC mismatch")
    check = bytearray(hdr)
    struct.pack_into(">I", check, 4, 0)
    return {
        "header": hdr,
        "payload": payload,
        "type": image_type,
        "comp": comp,
        "os": os_,
        "arch": arch,
        "name": name.rstrip(b"\0").decode(errors="replace"),
        "header_crc_ok": crc32(check) == hcrc,
    }


def extract_nandc(package, out):
    install = (package / "data" / "install_uRamdisk").read_bytes()
    if install[:4] != MAGIC:
        raise SystemExit("install_uRamdisk is not a u-boot image")
    cpio = gunzip_first(install[64:])
    for name, _mode, data in parse_cpio(cpio):
        if name == "data/nandc.img":
            out.write_bytes(data)
            return data
    raise SystemExit("data/nandc.img not found in install_uRamdisk")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--package", type=pathlib.Path,
                    help="acm-install_20221203 directory (needs data/install_uRamdisk)")
    ap.add_argument("--nandc", type=pathlib.Path, help="already-extracted nandc.img")
    ap.add_argument("--init", type=pathlib.Path, required=True,
                    help="replacement /init (acm-diag-init.sh)")
    ap.add_argument("--out", type=pathlib.Path, required=True)
    args = ap.parse_args()

    args.out.mkdir(parents=True, exist_ok=True)
    nandc_path = args.out / "nandc.img"
    if args.nandc:
        nandc = args.nandc.read_bytes()
        nandc_path.write_bytes(nandc)
    elif args.package:
        nandc = extract_nandc(args.package, nandc_path)
    else:
        raise SystemExit("pass --package or --nandc")

    kernel_blob = read_fat_file(nandc, "UIMAGE")
    ramdisk_blob = read_fat_file(nandc, "URAMDISK")
    kernel = parse_uimage(kernel_blob, "UIMAGE")
    ramdisk = parse_uimage(ramdisk_blob, "URAMDISK")
    if kernel["type"] != 2:
        raise SystemExit(f"UIMAGE is type {kernel['type']}, expected kernel (2)")
    if ramdisk["type"] != 3 or ramdisk["comp"] != 1:
        raise SystemExit("URAMDISK is not a gzip RAMDisk uImage")
    print(f"kernel  size={len(kernel_blob)} header_crc_ok={kernel['header_crc_ok']} "
          f"name={kernel['name']!r}")
    print(f"ramdisk size={len(ramdisk_blob)} header_crc_ok={ramdisk['header_crc_ok']} "
          f"name={ramdisk['name']!r}")

    (args.out / "acm_uimage.bin").write_bytes(kernel_blob)

    cpio = parse_cpio(gunzip_first(ramdisk["payload"]))
    names = [n for n, _m, _d in cpio]
    if "init" not in names:
        raise SystemExit("original URAMDISK has no /init")
    init = args.init.read_bytes().replace(b"\r\n", b"\n")
    if b"limit=30" not in init or b"acm-diag.log" not in init:
        raise SystemExit("replacement init does not look like the 30 s diagnostic init")

    patched = []
    for name, mode, data in cpio:
        if name == "init":
            patched.append((name, 0o100755, init))
        else:
            patched.append((name, mode, data))

    cpio_out = pack_cpio(patched)
    payload = gzip.compress(cpio_out, compresslevel=9, mtime=0)

    hdr = bytearray(ramdisk["header"])
    struct.pack_into(">I", hdr, 4, 0)            # header CRC placeholder
    struct.pack_into(">I", hdr, 8, 0)            # fixed timestamp
    struct.pack_into(">I", hdr, 12, len(payload))  # data size
    struct.pack_into(">I", hdr, 16, 0)           # load address
    struct.pack_into(">I", hdr, 20, 0)           # entry point
    struct.pack_into(">I", hdr, 24, crc32(payload))
    hdr[28] = ramdisk["os"]
    hdr[29] = ramdisk["arch"]
    hdr[30] = 3                                  # RAMDisk image
    hdr[31] = 1                                  # gzip
    hdr[32:64] = b"ACM USB DIAG ramdisk".ljust(32, b"\0")
    struct.pack_into(">I", hdr, 4, crc32(hdr))
    image = bytes(hdr) + payload
    (args.out / "acm-diag-uramdisk").write_bytes(image)

    # Read the output back the same way the loader will see it.
    check = [c for c in uimage_candidates(image) if c["type"] == 3 and c["comp"] == 1]
    if len(check) != 1 or check[0]["offset"] != 0 or not check[0]["header_crc_ok"]:
        raise SystemExit("rebuilt uRamdisk failed its own header/data CRC check")
    check_cpio = parse_cpio(gunzip_first(check[0]["payload"]))
    check_init = [d for n, _m, d in check_cpio if n == "init"]
    if len(check_init) != 1 or check_init[0] != init:
        raise SystemExit("rebuilt uRamdisk does not contain the expected init")

    manifest = {
        "source": {
            "nandc.img": {"size": len(nandc), "sha256": sha256(nandc)},
            "kernel": {"file_size": len(kernel_blob), "payload_size": len(kernel["payload"]),
                       "sha256": sha256(kernel_blob)},
            "ramdisk": {"file_size": len(ramdisk_blob), "payload_size": len(ramdisk["payload"]),
                        "sha256": sha256(ramdisk_blob)},
        },
        "output": {
            "acm_uimage.bin": {"size": (args.out / "acm_uimage.bin").stat().st_size,
                               "sha256": sha256((args.out / "acm_uimage.bin").read_bytes())},
            "acm-diag-uramdisk": {"size": len(image), "sha256": sha256(image)},
            "init": {"size": len(init), "sha256": sha256(init)},
        },
        "patched_init": True,
        "usb_attempts": 30,
    }
    (args.out / "acm-diag-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    (args.out / "acm-diag-manifest.sha256").write_text(
        f"{manifest['output']['acm_uimage.bin']['sha256']}  acm_uimage.bin\n"
        f"{manifest['output']['acm-diag-uramdisk']['sha256']}  acm-diag-uramdisk\n"
    )
    print(f"wrote {args.out / 'acm_uimage.bin'}")
    print(f"wrote {args.out / 'acm-diag-uramdisk'} ({len(image)} bytes)")
    print(f"sha256 {manifest['output']['acm-diag-uramdisk']['sha256']}")


if __name__ == "__main__":
    main()
