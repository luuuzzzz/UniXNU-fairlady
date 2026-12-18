#!/usr/bin/env python3
"""Build a small MBR + FAT16 volume image from a directory tree.

Used to stage the UniXNU payload tree inside FVMAIN_COMPACT as a RAM disk, so
the loader can be reached without any USB/SSD volume. No external tools
(mkfs.vfat/mtools) are required.
"""
import argparse
import os
import struct
import sys

SEC = 512
RESERVED = 1
NUM_FATS = 2
ROOT_ENTRIES = 512


def short_name(name, used):
    base, ext = os.path.splitext(name)
    ext = ext.lstrip('.')
    clean = ''.join(c for c in base.upper() if c.isalnum() or c in "_-~")
    clean = clean or "FILE"
    ext = ''.join(c for c in ext.upper() if c.isalnum())[:3]
    cand = clean[:8]
    if cand != clean or any(n == (cand, ext) for n in used):
        suffix = 1
        while True:
            tail = "~%d" % suffix
            cand = clean[:8 - len(tail)] + tail
            if not any(n == (cand, ext) for n in used):
                break
            suffix += 1
    used.append((cand, ext))
    return cand.ljust(8) + ext.ljust(3)


def lfn_checksum(short11):
    s = 0
    for b in short11:
        s = (((s & 1) << 7) + (s >> 1) + b) & 0xFF
    return s


def lfn_entries(long_name, short11):
    chk = lfn_checksum(short11)
    u = long_name.encode('utf-16-le')
    chars = [u[i:i + 2] for i in range(0, len(u), 2)]
    if len(chars) % 13:
        chars.append(b'\x00\x00')
    while len(chars) % 13:
        chars.append(b'\xff\xff')
    n = len(chars) // 13
    out = []
    for i in range(n):
        part = chars[i * 13:(i + 1) * 13]
        seq = i + 1
        if i == n - 1:
            seq |= 0x40
        e = bytearray(32)
        e[0] = seq
        e[1:11] = b''.join(part[0:5])
        e[11] = 0x0F
        e[12] = 0
        e[13] = chk
        e[14:26] = b''.join(part[5:11])
        e[26:28] = b'\x00\x00'
        e[28:32] = b''.join(part[11:13])
        out.append(bytes(e))
    return list(reversed(out))


def _layout(total_sectors, spc, root_sec):
    """Return (fat_sectors, clusters) for a volume, mirroring the original
    arithmetic so existing small images stay byte identical."""
    geom = total_sectors - RESERVED - root_sec
    fatsz = 1
    while True:
        clusters = (geom - NUM_FATS * fatsz) // spc
        need = ((clusters + 2) * 2 + SEC - 1) // SEC
        if need <= fatsz:
            break
        fatsz = need
    return fatsz, (geom - NUM_FATS * fatsz - root_sec) // spc


class Fat16:
    def __init__(self, total_sectors, part_lba, spc=None):
        self.part_lba = part_lba
        self.root_sec = ROOT_ENTRIES * 32 // SEC
        if spc is None:
            # FAT16 needs 4085..65524 clusters. 512-byte clusters top out near
            # 32 MiB, so larger volumes (a real kernel.macho payload) need bigger
            # clusters; pick the smallest power of two that still fits.
            for cand in (1, 2, 4, 8, 16, 32, 64, 128):
                fatsz, clusters = _layout(total_sectors, cand, self.root_sec)
                if 4085 <= clusters < 65525:
                    spc = cand
                    break
            else:
                raise SystemExit("no cluster size fits FAT16 for %d sectors" % total_sectors)
        self.spc = spc
        fatsz, self.clusters = _layout(total_sectors, spc, self.root_sec)
        if not (4085 <= self.clusters < 65525):
            raise SystemExit("cluster count %d does not fit FAT16" % self.clusters)
        self.fatsz = fatsz
        self.data_start = RESERVED + NUM_FATS * fatsz + self.root_sec
        self.total_sectors = total_sectors
        self.image = bytearray(total_sectors * SEC)
        self.fat = bytearray(fatsz * SEC)
        struct.pack_into('<HH', self.fat, 0, 0xFFF8, 0xFFFF)
        self.next_cluster = 2
        self.root = bytearray(self.root_sec * SEC)

    def alloc(self, count):
        first = self.next_cluster
        for c in range(first, first + count):
            nxt = c + 1 if c < first + count - 1 else 0xFFFF
            struct.pack_into('<H', self.fat, c * 2, nxt)
        self.next_cluster += count
        if self.next_cluster > self.clusters + 2:
            raise SystemExit("payload does not fit in volume")
        return first

    def write_chain(self, data):
        count = max(1, (len(data) + SEC * self.spc - 1) // (SEC * self.spc))
        first = self.alloc(count)
        off = (self.data_start + (first - 2) * self.spc) * SEC
        self.image[off:off + len(data)] = data
        return first

    def add_dir(self, entries):
        """entries: list of (name, attr, first_cluster, size)"""
        raw = bytearray()
        for name, attr, first, size in entries:
            if name in ('.', '..'):
                e = bytearray(32)
                e[0:11] = name.ljust(11).encode()
                e[11] = 0x10
                raw += e
                continue
            short11 = name
            e = bytearray(32)
            e[0:11] = short11
            e[11] = attr
            struct.pack_into('<H', e, 20, (first >> 16) & 0xFFFF)
            struct.pack_into('<H', e, 26, first & 0xFFFF)
            struct.pack_into('<I', e, 28, size)
            raw += e
        if not raw:
            raw = bytearray(32)
        first = self.write_chain(bytes(raw))
        return first

    def finalize(self, fs_type=b'FAT16   '):
        bs = bytearray(SEC)
        bs[0:3] = b'\xEB\x3C\x90'
        bs[3:11] = b'UNIXNU  '
        struct.pack_into('<H', bs, 11, SEC)
        bs[13] = self.spc
        struct.pack_into('<H', bs, 14, RESERVED)
        bs[16] = NUM_FATS
        struct.pack_into('<H', bs, 17, ROOT_ENTRIES)
        struct.pack_into('<H', bs, 19, self.total_sectors if self.total_sectors < 65536 else 0)
        bs[21] = 0xF8
        struct.pack_into('<H', bs, 22, self.fatsz)
        struct.pack_into('<H', bs, 24, 32)
        struct.pack_into('<H', bs, 26, 64)
        struct.pack_into('<I', bs, 28, self.part_lba)
        struct.pack_into('<I', bs, 32, self.total_sectors if self.total_sectors >= 65536 else 0)
        bs[36] = 0x80
        bs[38] = 0x29
        struct.pack_into('<I', bs, 39, 0x554E4958)
        bs[43:54] = b'UNIXNU     '
        bs[54:62] = fs_type
        bs[510:512] = b'\x55\xAA'
        self.image[0:SEC] = bs
        for i in range(NUM_FATS):
            off = (RESERVED + i * self.fatsz) * SEC
            self.image[off:off + len(self.fat)] = self.fat
        off = (RESERVED + NUM_FATS * self.fatsz) * SEC
        self.image[off:off + len(self.root)] = self.root


def build(src, out, size_mib, spc=None):
    part_lba = 2048
    total = size_mib * 1024 * 1024 // SEC
    fs = Fat16(total - part_lba, part_lba, spc)

    def add_tree(path, is_root):
        entries = []
        if not is_root:
            entries.append(('.', 0x10, 0, 0))
            entries.append(('..', 0x10, 0, 0))
        used = []
        items = sorted(os.listdir(path))
        lfn_blob = []
        for name in items:
            full = os.path.join(path, name)
            short11 = short_name(name, used).encode()
            if os.path.isdir(full):
                sub_first = add_tree(full, False)
                entries.append((short11.decode(), 0x10, sub_first, 0))
            else:
                data = open(full, 'rb').read()
                first = fs.write_chain(data)
                entries.append((short11.decode(), 0x20, first, len(data)))
            if name.upper() != short11.decode().strip():
                lfn_blob.append((name, short11))
        return entries, lfn_blob

    # Two-pass: build LFN entries inline with the short entries in one dir block.
    def write_dir(path, is_root, parent_cluster):
        raw = bytearray()
        if not is_root:
            for nm in ('.', '..'):
                e = bytearray(32)
                e[0:11] = nm.ljust(11).encode()
                e[11] = 0x10
                struct.pack_into('<H', e, 26, parent_cluster & 0xFFFF)
                raw += e
        used = []
        for name in sorted(os.listdir(path)):
            full = os.path.join(path, name)
            short = short_name(name, used)
            short11 = short.encode()
            is_dir = os.path.isdir(full)
            size = 0
            if is_dir:
                first = 0  # patched later
            else:
                data = open(full, 'rb').read()
                size = len(data)
                first = fs.write_chain(data)
            if name.upper() != short.rstrip():
                for e in lfn_entries(name, short11):
                    raw += e
            e = bytearray(32)
            e[0:11] = short11
            e[11] = 0x10 if is_dir else 0x20
            struct.pack_into('<H', e, 20, (first >> 16) & 0xFFFF)
            struct.pack_into('<H', e, 26, first & 0xFFFF)
            struct.pack_into('<I', e, 28, size)
            raw += e
            if is_dir:
                # recursive write, then patch this entry in place
                child_first = write_dir(full, False, 0)
                patch = len(raw) - 32
                struct.pack_into('<H', raw, patch + 20, (child_first >> 16) & 0xFFFF)
                struct.pack_into('<H', raw, patch + 26, child_first & 0xFFFF)
                raw[0:0] = b''
        # fix '.'/'..' parent pointer for non-root
        first = fs.write_chain(bytes(raw))
        return first

    first = write_dir(src, True, 0)
    # root directory entries: one DIR entry pointing at the tree
    root_raw = bytearray()
    used = [('EFI', '')]
    e = bytearray(32)
    e[0:11] = b'EFI        '
    e[11] = 0x10
    struct.pack_into('<H', e, 20, (first >> 16) & 0xFFFF)
    struct.pack_into('<H', e, 26, first & 0xFFFF)
    root_raw += e
    fs.root[0:len(root_raw)] = root_raw

    fs.finalize()
    mbr = bytearray(SEC)
    p = bytearray(16)
    p[0] = 0x00
    p[4] = 0x0E
    struct.pack_into('<I', p, 8, part_lba)
    struct.pack_into('<I', p, 12, total - part_lba)
    mbr[446:462] = p
    mbr[510:512] = b'\x55\xAA'
    image = bytearray(mbr) + bytearray(part_lba * SEC - SEC) + bytes(fs.image)
    open(out, 'wb').write(bytes(image))
    print("wrote %s: %d bytes, %d clusters, fatsz=%d, spc=%d" % (out, len(image), fs.clusters, fs.fatsz, fs.spc))


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--source', required=True)
    ap.add_argument('--output', required=True)
    ap.add_argument('--size-mib', type=int, default=3)
    ap.add_argument('--spc', type=int, default=None,
                    help='sectors per cluster; default picks the smallest power of two that fits FAT16')
    a = ap.parse_args()
    build(a.source, a.output, a.size_mib, a.spc)