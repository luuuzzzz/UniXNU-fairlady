#!/usr/bin/env python3
"""Repack Mu-fairlady boot.img with an optional UniXNU payload ramdisk.

v10 puts the payload tree in the boot.img ramdisk, because FVMAIN_COMPACT only
has 1,586,208 bytes of free space left and a real XNU kernel does not fit
there. The UEFI side reads the ramdisk through the BootShim handoff plus the
/chosen linux,initrd-start / linux,initrd-end properties (see
uefi-overlay/Platforms/OnePlus/fairladyPkg/Drivers/PayloadRamDisk), and falls
back to the in-FV payload when the ramdisk route is unavailable.

Usage:
  # 1. stage the payload tree (EFI/UniXNU/... including kernel.macho once it exists)
  python3 scripts/pack-fairlady-bootimg.py --ramdisk-dir payload-root \
      --out Mu-fairlady-diag-v10.img

  # 2. without --ramdisk-dir the stock Mu-Silicium dummy ramdisk is used
  python3 scripts/pack-fairlady-bootimg.py --out Mu-fairlady-check.img

Nothing is written to a device: this only produces a .img file that is later
handed to `fastboot boot`.

Header note: boot.img header_version 3 and 4 carry no load addresses at all
(mkbootimg writes magic, kernel_size, ramdisk_size, os_version, header_size,
reserved[4], header_version, cmdline and, for v4, signature_size). The ramdisk
load address is therefore ABL's decision, and the only way for UEFI to learn it
is the device tree ABL passes in x0. Older revisions of this script printed
"ramdisk_addr=0x0" by reading the cmdline area as if it were a v0/v2 header;
that reading was wrong and is gone.
"""
import argparse
import hashlib
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

BOOT_A_LIMIT = 0x6000000        # 96 MiB, both OnePlus 15T slots
MIB = 1024 * 1024
BOOT_ARGS_SIZE = 512
BOOT_EXTRA_ARGS_SIZE = 1024
BOOT_IMAGE_HEADER_V3_PAGESIZE = 4096


def payload_bytes(root: Path) -> int:
    total = 0
    for dirpath, _dirnames, filenames in os.walk(root):
        for name in filenames:
            total += os.path.getsize(os.path.join(dirpath, name))
    return total


def build_ramdisk(payload_root: Path, out: Path, size_mib: int | None, title_suffix: str) -> None:
    src = payload_root / 'EFI'
    if not src.is_dir():
        raise SystemExit(f'{src} not found: payload root must contain EFI/')

    # tools/ is the maintained copy (auto cluster size for large payloads);
    # scripts/ carries a mirror for the workflow checkouts.
    maker = Path(__file__).resolve().parent.parent / 'tools' / 'mkfat16-image.py'
    if not maker.is_file():
        maker = Path(__file__).resolve().parent / 'mkfat16-image.py'

    with tempfile.TemporaryDirectory() as tmp:
        staged = Path(tmp) / 'EFI'
        shutil.copytree(src, staged)

        if title_suffix:
            # On-screen route marker: UniXNU prints the entry title, so the
            # ramdisk volume is distinguishable from the in-FV fallback.
            toml = staged / 'UniXNU' / 'unixnu.toml'
            if toml.is_file():
                text = toml.read_text()
                patched, count = re.subn(r'(?m)^title = "(.*)"$',
                                         lambda m: f'title = "{m.group(1)} {title_suffix}"',
                                         text, count=1)
                if count:
                    toml.write_text(patched)
                    print(f'  ramdisk title marked with {title_suffix!r}')
                else:
                    print('  warning: no title line in unixnu.toml, route marker not applied')

        if size_mib is None:
            need = payload_bytes(staged)
            size_mib = max(4, math.ceil((need * 1.2) / MIB) + 2)
            # boot_a is 96 MiB and the kernel blob is ~3.3 MiB
            size_mib = min(size_mib, 88)
            print(f'  auto ramdisk size {size_mib} MiB for {need} payload bytes')

        subprocess.run([sys.executable, str(maker), '--source', str(staged),
                        '--output', str(out), '--size-mib', str(size_mib)], check=True)


def report(out: Path, data: bytes) -> int:
    kernel_size, ramdisk_size, os_version, header_size = struct.unpack_from('<4I', data, 8)
    header_version = struct.unpack_from('<I', data, 40)[0]
    print(f'{out}: {len(data)} bytes (boot_a limit {BOOT_A_LIMIT}, {BOOT_A_LIMIT - len(data)} spare)')
    print(f'  header_version={header_version} header_size={header_size}')
    print(f'  kernel_size={kernel_size} ramdisk_size={ramdisk_size} os_version=0x{os_version:x}')
    if header_version >= 3:
        cmdline = data[44:44 + BOOT_ARGS_SIZE + BOOT_EXTRA_ARGS_SIZE].split(b'\0', 1)[0]
        signature_size = struct.unpack_from('<I', data, 44 + BOOT_ARGS_SIZE + BOOT_EXTRA_ARGS_SIZE)[0] \
            if header_version >= 4 else None
        print('  v3/v4 header carries no kernel/ramdisk load address; ABL decides,')
        print('  UEFI learns the ramdisk from the device tree passed in x0 (/chosen initrd).')
        print(f'  cmdline={cmdline.decode(errors="replace")!r}')
        if signature_size is not None:
            print(f'  signature_size={signature_size}')
        ramdisk_offset = BOOT_IMAGE_HEADER_V3_PAGESIZE + \
            ((kernel_size + BOOT_IMAGE_HEADER_V3_PAGESIZE - 1) // BOOT_IMAGE_HEADER_V3_PAGESIZE) * \
            BOOT_IMAGE_HEADER_V3_PAGESIZE
        print(f'  ramdisk file offset={ramdisk_offset}')
    else:
        kernel_addr, ramdisk_addr, page_size = struct.unpack_from('<I', data, 12)[0], \
            struct.unpack_from('<I', data, 20)[0], struct.unpack_from('<I', data, 36)[0]
        print(f'  legacy header: kernel_addr=0x{kernel_addr:x} ramdisk_addr=0x{ramdisk_addr:x} page_size={page_size}')
    print(f'  sha256={hashlib.sha256(data).hexdigest()}')
    if len(data) > BOOT_A_LIMIT:
        print('ERROR: image exceeds boot_a (0x6000000)', file=sys.stderr)
        return 1
    return 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('--mu-silicium', default=None, help='Mu-Silicium checkout (default: ../uefi)')
    ap.add_argument('--kernel', help='gzip payload (SILICIUM_UEFI.fd-bootshim.gz); default: build output')
    ap.add_argument('--dtb', help='device DTB; default: Resources/DTBs/fairlady.dtb')
    ap.add_argument('--ramdisk-dir', help='payload root containing EFI/UniXNU/...')
    ap.add_argument('--ramdisk-size-mib', type=int, default=None,
                    help='payload FAT size; default: fit the tree with slack, capped at 88 MiB')
    ap.add_argument('--ramdisk-title-suffix', default='[ramdisk]',
                    help='appended to the unixnu.toml entry title so the route is visible on screen')
    ap.add_argument('--out', required=True)
    ap.add_argument('--base', default=None)
    ap.add_argument('--cmdline', default=None)
    args = ap.parse_args()

    root = Path(args.mu_silicium) if args.mu_silicium else Path(__file__).resolve().parent.parent / 'uefi'
    fv = root / 'Build/fairladyPkg/DEBUG_CLANGPDB/FV'
    kernel = Path(args.kernel) if args.kernel else fv / 'SILICIUM_UEFI.fd-bootshim.gz'
    dtb = Path(args.dtb) if args.dtb else root / 'Resources/DTBs/fairlady.dtb'
    mkbootimg = root / 'Resources/Scripts/mkbootimg.py'

    for p in (kernel, dtb, mkbootimg):
        if not p.is_file():
            raise SystemExit(f'missing input: {p}')

    ramdisk = fv / 'payload-ramdisk.fat'
    if args.ramdisk_dir:
        build_ramdisk(Path(args.ramdisk_dir), ramdisk, args.ramdisk_size_mib, args.ramdisk_title_suffix)
    else:
        ramdisk = root / 'Resources/ramdisk'

    # build_uefi.py appends the DTB to the compressed FD (append_dtb = true),
    # so the kernel blob is gz + dtb and --dtb is not passed separately.
    combined = Path(args.out).with_suffix('.kernel')
    combined.write_bytes(kernel.read_bytes() + dtb.read_bytes())

    cmd = [sys.executable, str(mkbootimg),
           '--kernel', str(combined),
           '--ramdisk', str(ramdisk),
           '--header_version', '4',
           '-o', args.out]
    if args.base:
        cmd += ['--base', args.base]
    if args.cmdline:
        cmd += ['--cmdline', args.cmdline]
    subprocess.run(cmd, check=True)

    data = Path(args.out).read_bytes()
    rc = report(Path(args.out), data)
    combined.unlink(missing_ok=True)
    ramdisk_size = struct.unpack_from('<I', data, 12)[0]   # v3/v4: offset 12 is ramdisk_size
    if ramdisk_size == 5:
        print('  note: dummy 5-byte ramdisk; no payload tree was packed')
    return rc


if __name__ == '__main__':
    raise SystemExit(main())
