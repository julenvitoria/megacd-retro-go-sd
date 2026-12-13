#!/usr/bin/env python3
"""A FAT32 SD-card image for gwemu, without mtools.

    python3 tools/fat32img.py OUT.img --size-mb 256 DIR

Writes an MBR with one FAT32 partition at 1 MiB (as the firmware's
make_sdcard_image.py does) and copies DIR's tree into it. Names are 8.3 and
upper case (no long names): FatFs on the console reads them as they are.
One sector per cluster, so a small image still has the cluster count FAT32
needs.
"""
import argparse
import os
import struct

SECTOR = 512
PART_LBA = 2048


def lfn_checksum(n11):
    c = 0
    for b in n11:
        c = (((c & 1) << 7) + (c >> 1) + b) & 0xFF
    return c


def dir_entries(name, attr, cluster, size, used):
    """The entries for one name: an 8.3 entry, with long-name entries in front
    when the name is not a plain upper-case 8.3 one. `used` holds the short
    names already in the directory."""
    try:
        short = name83(name)
        if name != name.upper():
            raise SystemExit
    except SystemExit:
        stem = "".join(c for c in name.upper().rsplit(".", 1)[0] if c.isalnum())[:6] or "X"
        ext = name.rsplit(".", 1)[1].upper()[:3] if "." in name else ""
        k = 1
        while True:
            short = (stem + "~" + str(k)).ljust(8).encode()[:8] + ext.ljust(3).encode()
            if short not in used:
                break
            k += 1
        used.add(short)
        u = name.encode("utf-16-le") + b"\0\0"
        u = u.ljust(((len(u) + 25) // 26) * 26, b"\xff")
        parts = [u[i:i + 26] for i in range(0, len(u), 26)]
        cs = lfn_checksum(short)
        out = []
        for i in range(len(parts), 0, -1):
            p = parts[i - 1]
            out.append(struct.pack("<B10sBBB12sH4s", i | (0x40 if i == len(parts) else 0),
                                   p[0:10], 0x0F, 0, cs, p[10:22], 0, p[22:26]))
        return out + [Fat32.entry(short, attr, cluster, size)]
    used.add(short)
    return [Fat32.entry(short, attr, cluster, size)]


def name83(name):
    base, _, ext = name.upper().rpartition(".") if "." in name else (name.upper(), "", "")
    if not base:
        base, ext = ext, ""
    if len(base) > 8 or len(ext) > 3:
        raise SystemExit(f"not an 8.3 name: {name}")
    return base.ljust(8).encode() + ext.ljust(3).encode()


class Fat32:
    def __init__(self, sectors):
        self.total = sectors
        self.rsv = 32
        fs = 1
        while True:
            clusters = (sectors - self.rsv - 2 * fs)
            need = (clusters + 2) * 4 // SECTOR + 1
            if need <= fs:
                break
            fs = need
        self.fs = fs
        self.clusters = sectors - self.rsv - 2 * fs
        self.data = self.rsv + 2 * fs
        self.fat = [0x0FFFFFF8, 0x0FFFFFFF]
        self.blobs = {}                       # cluster -> bytes (one sector)
        self.next = 2

    def alloc(self, n):
        first = self.next
        for i in range(n):
            c = first + i
            self.fat.append(c + 1 if i < n - 1 else 0x0FFFFFFF)
        self.next += n
        return first

    def put(self, data):
        n = max(1, (len(data) + SECTOR - 1) // SECTOR)
        first = self.alloc(n)
        data = data.ljust(n * SECTOR, b"\0")
        for i in range(n):
            self.blobs[first + i] = data[i * SECTOR:(i + 1) * SECTOR]
        return first

    @staticmethod
    def entry(name11, attr, cluster, size):
        return struct.pack("<11sBBBHHHHHHHI", name11, attr, 0, 0, 0, 0, 0,
                           cluster >> 16, 0x0000, 0x5A21, cluster & 0xFFFF, size)

    def add_dir(self, path, parent, is_root=False):
        entries = []
        used = set()
        files = sorted(os.listdir(path))
        children = []
        for f in files:
            full = os.path.join(path, f)
            if os.path.isdir(full):
                children.append((f, full))
            else:
                data = open(full, "rb").read()
                c = self.put(data) if data else 0
                entries += dir_entries(f, 0x20, c, len(data), used)
        # the directory itself: reserve its clusters first (size known)
        n_entries = len(entries) + 4 * len(children) + (0 if is_root else 2) + 1
        n_sec = max(1, (n_entries * 32 + SECTOR - 1) // SECTOR)
        me = 2 if is_root else self.alloc(n_sec)
        if is_root:
            pass
        dot = [] if is_root else [self.entry(b".          ", 0x10, me, 0),
                                  self.entry(b"..         ", 0x10, 0 if parent == 2 else parent, 0)]
        for name, full in children:
            c = self.add_dir(full, me)
            entries += dir_entries(name, 0x10, c, 0, used)
        blob = b"".join(dot + entries)
        blob = blob.ljust(n_sec * SECTOR, b"\0")
        for i in range(n_sec):
            self.blobs[me + i] = blob[i * SECTOR:(i + 1) * SECTOR]
        return me

    def build(self, root_dir):
        # root: cluster 2, sized generously (8 sectors = 128 entries)
        self.fat_root = self.alloc(8)
        assert self.fat_root == 2
        entries = []
        used = set()
        for f in sorted(os.listdir(root_dir)):
            full = os.path.join(root_dir, f)
            if os.path.isdir(full):
                c = self.add_dir(full, 2)
                entries += dir_entries(f, 0x10, c, 0, used)
            else:
                data = open(full, "rb").read()
                c = self.put(data) if data else 0
                entries += dir_entries(f, 0x20, c, len(data), used)
        blob = (self.entry(b"RETROGO    ", 0x08, 0, 0) + b"".join(entries)).ljust(8 * SECTOR, b"\0")
        for i in range(8):
            self.blobs[2 + i] = blob[i * SECTOR:(i + 1) * SECTOR]

    def write(self, f, base):
        bs = bytearray(SECTOR)
        bs[0:3] = b"\xEB\x58\x90"
        bs[3:11] = b"MSWIN4.1"
        struct.pack_into("<HBHBHHBHHHII", bs, 11, SECTOR, 1, self.rsv, 2, 0, 0, 0xF8, 0,
                         63, 255, PART_LBA, self.total)
        struct.pack_into("<IHHIHH", bs, 36, self.fs, 0, 0, 2, 1, 6)
        bs[64] = 0x80; bs[66] = 0x29
        struct.pack_into("<I", bs, 67, 0x12345678)
        bs[71:82] = b"RETROGO    "; bs[82:90] = b"FAT32   "
        bs[510:512] = b"\x55\xAA"
        fsi = bytearray(SECTOR)
        struct.pack_into("<I", fsi, 0, 0x41615252)
        struct.pack_into("<I", fsi, 484, 0x61417272)
        struct.pack_into("<II", fsi, 488, self.clusters - (self.next - 2), self.next)
        fsi[510:512] = b"\x55\xAA"
        for s, blob in ((0, bs), (1, fsi), (6, bs), (7, fsi)):
            f.seek(base + s * SECTOR); f.write(blob)
        fat = b"".join(struct.pack("<I", v) for v in self.fat)
        for k in range(2):
            f.seek(base + (self.rsv + k * self.fs) * SECTOR); f.write(fat)
        for c, blob in self.blobs.items():
            f.seek(base + (self.data + c - 2) * SECTOR); f.write(blob)


def read_file(img, path):
    """A file's bytes from a FAT32 image (long names matched without case)."""
    f = open(img, "rb")
    base = PART_LBA * SECTOR
    f.seek(base)
    bs = f.read(SECTOR)
    spc = bs[13]
    rsv, nfat = struct.unpack_from("<HB", bs, 14)
    fs = struct.unpack_from("<I", bs, 36)[0]
    root = struct.unpack_from("<I", bs, 44)[0]
    data = rsv + nfat * fs
    csize = spc * SECTOR

    def chain(c):
        while 2 <= c < 0x0FFFFFF8:
            yield c
            f.seek(base + rsv * SECTOR + c * 4)
            c = struct.unpack("<I", f.read(4))[0] & 0x0FFFFFFF

    def read_chain(c, size=None):
        out = b""
        for k in chain(c):
            f.seek(base + (data + (k - 2) * spc) * SECTOR)
            out += f.read(csize)
        return out if size is None else out[:size]

    def entries(c):
        raw, lfn = read_chain(c), []
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5:
                lfn = []
                continue
            if e[11] == 0x0F:
                lfn.insert(0, e[1:11] + e[14:26] + e[28:32])
                continue
            short = e[0:8].decode("latin1").rstrip() + ("." + e[8:11].decode("latin1").rstrip() if e[8:11].strip() else "")
            name = b"".join(lfn).decode("utf-16-le", "ignore").split("\0")[0] if lfn else short
            lfn = []
            cl = (struct.unpack_from("<H", e, 20)[0] << 16) | struct.unpack_from("<H", e, 26)[0]
            yield name, e[11], cl, struct.unpack_from("<I", e, 28)[0]

    c = root
    parts = [p for p in path.split("/") if p]
    for i, part in enumerate(parts):
        for name, attr, cl, size in entries(c):
            if name.lower() == part.lower():
                if i == len(parts) - 1:
                    return read_chain(cl, size)
                c = cl
                break
        else:
            raise SystemExit(f"{path}: not found")


def main():
    import sys
    if len(sys.argv) == 4 and sys.argv[1] == "--read":
        sys.stdout.buffer.write(read_file(sys.argv[2], sys.argv[3]))
        return
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("out"); ap.add_argument("dir")
    ap.add_argument("--size-mb", type=int, default=256)
    a = ap.parse_args()
    total = a.size_mb * 2048
    sectors = total - PART_LBA
    with open(a.out, "wb") as f:
        f.truncate(total * SECTOR)
        mbr = bytearray(SECTOR)
        struct.pack_into("<B3sB3sII", mbr, 446, 0, b"\xfe\xff\xff", 0x0C, b"\xfe\xff\xff",
                         PART_LBA, sectors)
        mbr[510:512] = b"\x55\xAA"
        f.write(mbr)
        fs = Fat32(sectors)
        fs.build(a.dir)
        fs.write(f, PART_LBA * SECTOR)
    print(f"{a.out}: FAT32, {fs.clusters} clusters, {fs.next - 2} used")


if __name__ == "__main__":
    main()
