"""Helpers for the ACM boot images: u-boot headers, cpio, and FAT12.

The ACM-CFW boot partition (nandc) is a FAT12 image holding UIMAGE and
URAMDISK. These helpers rebuild a uImage while preserving every header field,
repack a cpio archive while preserving each entry's header, and replace one
file in a FAT12 image while leaving the boot sector, directory entries of
other files, and their data untouched.
"""
import gzip
import hashlib
import struct
import zlib

MAGIC = b"\x27\x05\x19\x56"
UIMAGE_FMT = ">IIIIIIIBBBB32s"


def crc32(blob):
    return zlib.crc32(blob) & 0xFFFFFFFF


def sha256(blob):
    return hashlib.sha256(blob).hexdigest()


def parse_uimage(blob, label):
    if blob[:4] != MAGIC:
        raise SystemExit(f"{label} is not a u-boot image")
    fields = struct.unpack(UIMAGE_FMT, blob[:64])
    (_magic, _hcrc, _time, size, _load, _ep, dcrc, _os, _arch,
     image_type, comp, name) = fields
    if 64 + size > len(blob):
        raise SystemExit(f"{label} header size {size} exceeds the file")
    payload = blob[64:64 + size]
    if crc32(payload) != dcrc:
        raise SystemExit(f"{label} data CRC mismatch")
    check = bytearray(blob[:64])
    struct.pack_into(">I", check, 4, 0)
    return {
        "header": blob[:64],
        "payload": payload,
        "time": fields[2],
        "load": fields[4],
        "ep": fields[5],
        "os": fields[7],
        "arch": fields[8],
        "type": image_type,
        "comp": comp,
        "name": name.rstrip(b"\0").decode(errors="replace"),
        "header_crc_ok": crc32(check) == fields[1],
    }


def build_uimage(template, payload):
    """Rebuild a uImage with new data, keeping the source header fields."""
    hdr = bytearray(template["header"])
    struct.pack_into(">I", hdr, 4, 0)
    struct.pack_into(">I", hdr, 12, len(payload))
    struct.pack_into(">I", hdr, 24, crc32(payload))
    struct.pack_into(">I", hdr, 4, crc32(hdr))
    return bytes(hdr) + payload


def gunzip_first(blob):
    d = zlib.decompressobj(31)
    return d.decompress(blob) + d.flush()


def parse_cpio(blob):
    entries = []
    pos = 0
    while pos + 110 <= len(blob):
        hdr = blob[pos:pos + 110]
        if hdr[:6] != b"070701":
            raise SystemExit(f"bad cpio magic at {pos}: {hdr[:6]!r}")
        f = [int(hdr[6 + i * 8:14 + i * 8], 16) for i in range(13)]
        namesize = f[11]
        name = blob[pos + 110:pos + 110 + namesize - 1].decode()
        start = (pos + 110 + namesize + 3) & ~3
        data = blob[start:start + f[6]]
        pos = (start + f[6] + 3) & ~3
        if name == "TRAILER!!!":
            break
        entries.append({
            "ino": f[0], "mode": f[1], "uid": f[2], "gid": f[3],
            "nlink": f[4], "mtime": f[5], "devmajor": f[7],
            "devminor": f[8], "rdevmajor": f[9], "rdevminor": f[10],
            "name": name, "data": data,
        })
    return entries


def pack_cpio(entries):
    out = bytearray()

    def emit(ino, mode, uid, gid, nlink, mtime, data, name,
             devmajor=0, devminor=0, rdevmajor=0, rdevminor=0):
        namebytes = name.encode() + b"\0"
        fields = [ino, mode, uid, gid, nlink, mtime, len(data),
                  devmajor, devminor, rdevmajor, rdevminor, len(namebytes), 0]
        out.extend(b"070701" + "".join(f"{x:08x}" for x in fields).encode()
                   + namebytes)
        out.extend(b"\0" * (-len(out) % 4))
        out.extend(data)
        out.extend(b"\0" * (-len(out) % 4))

    for e in entries:
        emit(e["ino"], e["mode"], e["uid"], e["gid"], e["nlink"], e["mtime"],
             e["data"], e["name"], e["devmajor"], e["devminor"],
             e["rdevmajor"], e["rdevminor"])
    emit(0, 0, 0, 0, 1, 0, b"", "TRAILER!!!", 0, 0, 0, 0)
    return bytes(out)


class Fat12:
    def __init__(self, image):
        self.image = bytearray(image)
        self.bps = struct.unpack_from("<H", self.image, 11)[0]
        self.spc = self.image[13]
        self.reserved = struct.unpack_from("<H", self.image, 14)[0]
        self.nfats = self.image[16]
        self.root_entries = struct.unpack_from("<H", self.image, 17)[0]
        total16 = struct.unpack_from("<H", self.image, 19)[0]
        total32 = struct.unpack_from("<I", self.image, 32)[0]
        self.fat_size = struct.unpack_from("<H", self.image, 22)[0]
        self.total = total16 or total32
        if self.fat_size == 0:
            raise SystemExit("FAT32 images are not supported")
        root_dir_sectors = (self.root_entries * 32 + self.bps - 1) // self.bps
        self.fat_start = self.reserved * self.bps
        self.root_start = (self.reserved + self.nfats * self.fat_size) * self.bps
        self.first_data = self.reserved + self.nfats * self.fat_size + root_dir_sectors
        if self.total * self.bps > len(self.image):
            raise SystemExit("FAT image is smaller than its boot sector claims")
        self.num_clusters = (self.total - self.first_data) // self.spc

    def _fat_off(self, cluster):
        return self.fat_start + cluster + cluster // 2

    def fat_get(self, cluster):
        off = self._fat_off(cluster)
        value = struct.unpack_from("<H", self.image, off)[0]
        return (value >> 4) if (cluster & 1) else (value & 0x0FFF)

    def fat_set(self, cluster, value):
        value &= 0x0FFF
        for fat in range(self.nfats):
            off = self._fat_off(cluster) + fat * self.fat_size * self.bps
            old = struct.unpack_from("<H", self.image, off)[0]
            if cluster & 1:
                new = (old & 0x000F) | (value << 4)
            else:
                new = (old & 0xF000) | value
            struct.pack_into("<H", self.image, off, new)

    def root_entry_offset(self, wanted):
        target = wanted.upper()
        for index in range(self.root_entries):
            off = self.root_start + index * 32
            entry = self.image[off:off + 32]
            if entry[0] == 0:
                break
            if entry[0] == 0xE5 or entry[11] & 0x0F == 0x0F:
                continue
            base = entry[0:8].decode("ascii", "replace").rstrip()
            ext = entry[8:11].decode("ascii", "replace").rstrip()
            name = f"{base}.{ext}" if ext else base
            if name.upper() == target:
                return off
        raise SystemExit(f"{wanted} not found in the FAT image")

    def cluster_offset(self, cluster):
        return (self.first_data + (cluster - 2) * self.spc) * self.bps

    def read_file(self, wanted):
        off = self.root_entry_offset(wanted)
        cluster = struct.unpack_from("<H", self.image, off + 26)[0]
        size = struct.unpack_from("<I", self.image, off + 28)[0]
        data = bytearray()
        seen = set()
        while 2 <= cluster < 0xFF8 and len(data) < size:
            if cluster in seen:
                raise SystemExit(f"FAT loop reading {wanted}")
            seen.add(cluster)
            start = self.cluster_offset(cluster)
            data += self.image[start:start + self.spc * self.bps]
            cluster = self.fat_get(cluster)
        if len(data) < size:
            raise SystemExit(f"{wanted} cluster chain is shorter than its size")
        return bytes(data[:size])

    def replace_file(self, wanted, data):
        off = self.root_entry_offset(wanted)
        old_cluster = struct.unpack_from("<H", self.image, off + 26)[0]
        cluster_bytes = self.spc * self.bps
        needed = (len(data) + cluster_bytes - 1) // cluster_bytes
        if needed == 0:
            raise SystemExit("refusing to replace a file with no data")

        chain = []
        cluster = old_cluster
        seen = set()
        while 2 <= cluster < 0xFF8:
            if cluster in seen:
                raise SystemExit(f"FAT loop reading {wanted}")
            seen.add(cluster)
            chain.append(cluster)
            cluster = self.fat_get(cluster)

        for cluster in chain:
            self.fat_set(cluster, 0)

        allocated = []
        for cluster in range(2, self.num_clusters + 2):
            if len(allocated) == needed:
                break
            if self.fat_get(cluster) == 0:
                allocated.append(cluster)
        if len(allocated) < needed:
            raise SystemExit(f"not enough free clusters for {wanted}")

        for index, cluster in enumerate(allocated):
            self.fat_set(cluster, allocated[index + 1] if index + 1 < len(allocated) else 0xFFF)
            start = self.cluster_offset(cluster)
            chunk = data[index * cluster_bytes:(index + 1) * cluster_bytes]
            self.image[start:start + cluster_bytes] = chunk.ljust(cluster_bytes, b"\0")

        struct.pack_into("<H", self.image, off + 26, allocated[0])
        struct.pack_into("<I", self.image, off + 28, len(data))

    def verify(self, wanted, expected):
        if self.read_file(wanted) != expected:
            raise SystemExit(f"read-back of {wanted} does not match")
