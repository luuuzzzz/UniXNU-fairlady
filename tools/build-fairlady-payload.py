#!/usr/bin/env python3
"""Stage a real fairlady kernel.macho and pack an oem-ramdisk payload image.

Run this after the fairlady kernel is built (or, for the v13 diagnostic route, after
selecting the explicitly labelled lafa-ci-build diagnostic kernel):

    python3 tools/build-fairlady-payload.py --kernel path/to/kernel.macho \
        --output ../Mu-fairlady-payload-v13.img --manifest v13-manifest.json

What it does, in order (all inside payload-root/ except the output image):

  1. refuses anything that is not a thin 64-bit Mach-O (gzip, ELF, FAT, Android boot images);
  2. copies the kernel to payload-root/EFI/UniXNU/Payloads/kernel.macho;
  2a. optionally validates a DarwinBoot version-2 trust-cache bundle, copies it to
     payload-root/EFI/UniXNU/Payloads/kernel.macho.trustcache, and passes
     --trust-cache to scripts/make-fairlady-adt.py so /chosen/memory-map/TrustCache
     is emitted as a 16-byte zero placeholder (mutual sidecar/ADT contract);
  3. optionally validates a dense ramdisk, copies it to
     payload-root/EFI/UniXNU/Payloads/<ramdisk-name> (default scratch-data.img),
     and passes --ramdisk to scripts/make-fairlady-adt.py so
     /chosen/memory-map/RAMDisk is emitted as a 16-byte zero placeholder. Without
     --ramdisk no RAMDisk placeholder is allowed;
  4. runs scripts/make-fairlady-adt.py with --board board.toml so
     [payload.adt.defaults.u32] vmm-present=1 and [payload.adt.chosen.u32]
     kernel-ctrr-to-be-enabled=0 are merged into /defaults and /chosen, then decodes
     the ADT and verifies the exact u32 values and RAMDisk placeholder;
  5. checks payload-root/EFI/UniXNU/unixnu.toml: xnu entry -> Payloads/kernel.macho,
     DarwinBoot.efi driver present, and the ramdisk contract: with --ramdisk require
     initrd = "Payloads/<ramdisk-name>" plus rd=md0 in args; without --ramdisk refuse
     both initrd and rd=md0 (v12 had no initrd-backed root);
  6. rewrites payload-root/SHA256SUMS.txt over every file under payload-root/EFI;
  7. packs the FAT16 volume with tools/mkfat16-image.py and reports size, SHA-256 and the
     capacity verdict: fastboot download limit is FB_MAX_DOWNLOAD = SIZE_256MB in
     FairladyFastboot.c; board.toml [payload].size_mib (180) is the UniXNU builder's
     own ceiling and is reported when exceeded.
"""
import argparse
import hashlib
import json
import re
import shutil
import struct
import subprocess
import sys
import tomllib
import uuid
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
import packed_ramdisk
# FairladyFastboot.c: #define FB_MAX_DOWNLOAD SIZE_256MB  -> "getvar:max-download-size" 0x10000000
FASTBOOT_MAX_BYTES = 256 * 1024 * 1024
# v38 hard ceiling: the final FAT payload image and its staged content must each stay <=180 MiB.
ABSOLUTE_PAYLOAD_MAX_BYTES = 180 * 1024 * 1024
# Standard FAT16 image buckets; the smallest one with 5 % headroom over the staged content wins.
BUCKETS_MIB = (4, 8, 16, 32, 64, 96, 128, 160, 180)
RAMDISK_PAGE_SIZE = 4096
DEFAULT_RAMDISK_NAME = "scratch-data.img"


def fail(message):
    print(f"error: {message}", file=sys.stderr)
    raise SystemExit(1)


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def decode_adt(data):
    """Decode the flattened ADT node format into {path: {property: bytes}}."""
    nodes = {}

    def parse(at, parent):
        if at + 8 > len(data):
            fail("ADT is truncated before a node header")
        prop_count, child_count = struct.unpack_from("<II", data, at)
        at += 8
        props = {}
        for _ in range(prop_count):
            if at + 36 > len(data):
                fail("ADT is truncated inside a property header")
            name, size = struct.unpack_from("<32sI", data, at)
            at += 36
            if at + size > len(data):
                fail("ADT is truncated inside a property value")
            key = name.rstrip(b"\0").decode("ascii", errors="replace")
            if key in props:
                fail(f"ADT has duplicate property {key!r}")
            props[key] = data[at:at + size]
            at += (size + 3) & ~3
        if "name" not in props:
            fail("ADT node has no name property")
        path = parent + "/" + props["name"].rstrip(b"\0").decode("ascii", errors="replace")
        nodes[path] = props
        for _ in range(child_count):
            at = parse(at, path)
        return at

    if parse(0, "") != len(data):
        fail("ADT has trailing bytes after the root node")
    return nodes


def check_kernel(path):
    """Accept only a thin 64-bit Mach-O; return (size, sha256, cputype, filetype)."""
    if not path.is_file():
        fail(f"kernel not found: {path}")
    size = path.stat().st_size
    if size == 0:
        fail(f"kernel is empty: {path}")
    with open(path, "rb") as handle:
        head = handle.read(32)
    magic = head[:4]
    if magic in (b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca"):
        fail(f"{path} is a FAT/universal binary ({magic.hex()}), not a thin kernel.macho")
    if head[:2] == b"\x1f\x8b":
        fail(f"{path} is gzip data, not a Mach-O kernel")
    if head[:4] == b"\x7fELF":
        fail(f"{path} is an ELF file, not a Mach-O kernel")
    if head[:8] == b"ANDROID!":
        fail(f"{path} is an Android boot image, not a Mach-O kernel (fake kernels are not accepted)")
    if magic == b"\xcf\xfa\xed\xfe":
        cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags, _reserved = struct.unpack("<IIIIIII", head[4:32])
    elif magic == b"\xfe\xed\xfa\xcf":
        cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags, _reserved = struct.unpack(">IIIIIII", head[4:32])
    else:
        fail(f"{path} is not a Mach-O file (first bytes {head[:8].hex()})")
    if cputype != 0x0100000C:
        print(f"warning: cputype is 0x{cputype:08x}, expected ARM64 0x0100000c", file=sys.stderr)
    if filetype not in (2, 6):  # MH_EXECUTE or MH_DYLIB
        print(f"warning: Mach-O filetype is {filetype}, expected MH_EXECUTE (2)", file=sys.stderr)
    print(f"kernel: {path} {size} bytes sha256 {sha256(path)} cputype=0x{cputype:x} filetype={filetype} ncmds={ncmds}")
    return size, sha256(path), cputype, filetype


def check_ramdisk(path):
    """Validate a dense raw ramdisk for DarwinBoot's RAMDisk placeholder.

    Besides HFS+/HFSX/APFS, recognise the two upstream mockfs executable-root layouts:
    a legacy single thin Mach-O (md0 itself is /sbin/launchd) and the N4KROOT two-file
    container (4 KiB header + launchd Mach-O + probe payload). mockfs does not parse
    HFS+/APFS; these formats are for the source-built CONFIG_XNU_SOURCE_MOCKFS=y kernel.
    """
    if not path.is_file():
        fail(f"ramdisk not found: {path}")
    size = path.stat().st_size
    if size == 0:
        fail(f"ramdisk is empty: {path}")
    if size > FASTBOOT_MAX_BYTES:
        fail(f"ramdisk is {size} bytes, larger than DarwinBoot's 256 MiB RAMDisk input bound")
    with open(path, "rb") as handle:
        head = handle.read(RAMDISK_PAGE_SIZE)
    page_aligned = size % RAMDISK_PAGE_SIZE == 0
    if head[:8] == b"DBRDISK1":
        try:
            meta, _header = packed_ramdisk.inspect(path)
        except Exception as error:
            fail(f"{path} is an invalid DBRDISK1 packed seed: {error}")
        if not meta.get("packed") or meta.get("bytes", 0) <= 0 or meta["bytes"] % RAMDISK_PAGE_SIZE:
            fail(f"{path} packed seed metadata is invalid: {meta}")
        digest = sha256(path)
        print(f"ramdisk: {path} {size} bytes sha256 {digest} format=packed-dbrdisk1 logical_bytes={meta['bytes']} encoded_bytes={meta.get('encoded_bytes')}")
        return {
            "source": str(path), "bytes": size, "sha256": digest, "format": "packed-dbrdisk1",
            "dense": False, "packed": True, "logical_bytes": meta["bytes"],
            "logical_gib": round(meta["bytes"] / 1024**3, 9), "encoded_bytes": meta.get("encoded_bytes"),
            "page_aligned": page_aligned,
        }
    if head[:8] == b"N4KROOT\0":
        if len(head) < 48:
            fail(f"{path} has a truncated N4KROOT header")
        _magic, version, count, launchd_off, launchd_size, test_off, test_size = struct.unpack_from("<8sII4Q", head, 0)
        if version != 1 or count != 2:
            fail(f"{path} N4KROOT version/count {version}/{count}, expected 1/2")
        if launchd_off < RAMDISK_PAGE_SIZE or launchd_off % RAMDISK_PAGE_SIZE or launchd_size == 0:
            fail(f"{path} N4KROOT launchd range offset={launchd_off} size={launchd_size} is invalid")
        if test_off < launchd_off + launchd_size or test_off % RAMDISK_PAGE_SIZE or test_size == 0:
            fail(f"{path} N4KROOT test range offset={test_off} size={test_size} is invalid")
        if test_off + test_size > size:
            fail(f"{path} N4KROOT ranges exceed the file size {size}")
        format_name = "mockfs-n4kroot"
        detail = (f", launchd_offset={launchd_off}, launchd_size={launchd_size}, "
                  f"test_offset={test_off}, test_size={test_size}")
    elif size >= 32 and head[:4] in (b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf"):
        endian = "<" if head[:4] == b"\xcf\xfa\xed\xfe" else ">"
        cputype, _sub, filetype = struct.unpack_from(endian + "III", head, 4)
        if cputype != 0x0100000C:
            fail(f"{path} mockfs Mach-O cputype is 0x{cputype:08x}, expected ARM64 0x0100000c")
        format_name = "mockfs-macho"
        detail = f", filetype={filetype}, single_file=launchd"
        if not page_aligned:
            print(f"note: {path} mockfs Mach-O is {size} bytes (not 4 KiB aligned); DarwinBoot still page-aligns the md0 allocation", file=sys.stderr)
    else:
        if not page_aligned:
            fail(f"ramdisk is {size} bytes, not aligned to {RAMDISK_PAGE_SIZE}-byte pages")
        if len(head) >= 1028 and head[1024:1026] in (b"H+", b"HX"):
            format_name = "hfsplus" if head[1024:1026] == b"H+" else "hfsx"
            block_size, total_blocks = struct.unpack_from(">II", head, 1024 + 40)
            if block_size == 0 or block_size & (block_size - 1):
                fail(f"{path} HFS volume header has invalid block size {block_size}")
            if total_blocks * block_size > size:
                fail(f"{path} HFS volume blocks ({total_blocks} x {block_size}) exceed the file size {size}")
            detail = f", block_size={block_size}, total_blocks={total_blocks}"
        elif len(head) >= 36 and head[32:36] == b"NXSB":
            format_name = "apfs"
            detail = ""
        else:
            format_name = "raw"
            detail = ""
            print(f"warning: {path} is neither HFS+/HFSX, APFS, mockfs Mach-O nor N4KROOT; recorded as raw", file=sys.stderr)
    digest = sha256(path)
    print(f"ramdisk: {path} {size} bytes sha256 {digest} format={format_name}{detail}")
    return {
        "source": str(path),
        "bytes": size,
        "sha256": digest,
        "format": format_name,
        "dense": True,
        "packed": False,
        "page_aligned": page_aligned,
    }


def check_trustcache(path):
    """Validate a DarwinBoot version-2 trust-cache bundle (<=16 MiB sidecar)."""
    if not path.is_file():
        fail(f"trust cache not found: {path}")
    data = path.read_bytes()
    size = len(data)
    if size < 8:
        fail(f"{path} is too small for a DarwinBoot trust-cache bundle")
    if size > 16 * 1024 * 1024:
        fail(f"{path} is {size} bytes, larger than DarwinBoot's 16 MiB trust-cache bound")
    count = struct.unpack_from("<I", data, 0)[0]
    if count < 1 or count > 128 or count > (size - 4) // 4:
        fail(f"{path} trust-cache module count {count} is invalid")
    entries_total = 0
    for index in range(count):
        start = struct.unpack_from("<I", data, 4 + index * 4)[0]
        end = struct.unpack_from("<I", data, 8 + index * 4)[0] if index + 1 < count else size
        if start < 4 + count * 4 or (start & 3) or end > size or end < start or end - start < 24:
            fail(f"{path} trust-cache module {index} has invalid range {start}..{end}")
        version, _module_uuid, entries = struct.unpack_from("<I16sI", data, start)
        if version != 2:
            fail(f"{path} trust-cache module {index} version is {version}, expected 2")
        if end - start != 24 + entries * 24:
            fail(f"{path} trust-cache module {index} length does not match {entries} entries")
        entries_total += entries
        for entry in range(entries):
            at = start + 24 + entry * 24
            if entry and data[at - 24:at - 4] >= data[at:at + 20]:
                fail(f"{path} trust-cache hashes are not strictly ascending")
            if not 1 <= data[at + 20] <= 4:
                fail(f"{path} trust-cache entry {entry} has invalid hash type {data[at + 20]}")
    digest = sha256(path)
    print(f"trustcache: {path} {size} bytes sha256 {digest} format=trustcache-v2-bundle modules={count} entries={entries_total}")
    return {
        "source": str(path),
        "bytes": size,
        "sha256": digest,
        "format": "trustcache-v2-bundle",
        "modules": count,
        "entries": entries_total,
        "installed_path": "EFI/UniXNU/Payloads/kernel.macho.trustcache",
    }


def regenerate_adt(board_path, adt_path, ramdisk=False, trust_cache=False):
    board = tomllib.loads(board_path.read_text(encoding="utf-8"))
    payload = board.get("payload", {})
    adt = payload.get("adt", {})
    if "dram_size" not in payload:
        fail("board.toml has no payload.dram_size")
    command = [sys.executable, str(REPO / "scripts/make-fairlady-adt.py"), "--output", str(adt_path),
               "--dram-size", str(payload["dram_size"]), "--board", str(board_path)]
    if adt.get("owned_memory_size") is not None:
        command += ["--owned-memory-size", str(adt["owned_memory_size"])]
    if adt.get("cpu_regs") is not None:
        command += ["--cpu-regs", str(adt["cpu_regs"])]
    if adt.get("dram_base") is not None:
        command += ["--dram-base", str(adt["dram_base"])]
    want_root_match = adt.get("root_match_volume_uuid")
    if want_root_match is not None:
        # v34: forward the OS volume UUID (not container UUID) to the ADT
        # generator; it emits the upstream XML plist root-matching property.
        command += ["--root-match-volume-uuid", str(want_root_match)]
    if ramdisk:
        if bool(adt.get("packed_data_ramdisk")):
            command.append("--packed-data-ramdisk")
        else:
            command.append("--ramdisk")
    if trust_cache:
        command.append("--trust-cache")
    print("run:", " ".join(command))
    subprocess.run(command, check=True)

    # Decode the emitted ADT and verify both the board u32 tables and RAMDisk placeholder.
    data = adt_path.read_bytes()
    nodes = decode_adt(data)
    # v25: XNU generic GICv3 driver (annibale osfmk/arm64/gic_v3_irq.c) does
    # SecureDTLookupEntry(NULL, "/arm-io/gic", ...), then reads a 4x u64 reg
    # (GICD offset/size, GICR offset/size relative to pe_arm_get_soc_base_phys =
    # /arm-io/ranges[1]) and optional redistributor-stride.  Fail closed if the
    # generated ADT regresses to the v24 /arm-io/intc name or wrong geometry.
    gic = nodes.get("/device-tree/arm-io/gic")
    if gic is None or "/device-tree/arm-io/intc" in nodes:
        fail("ADT must expose /arm-io/gic (not /arm-io/intc) for XNU gic_v3_irq.c")
    if gic.get("compatible") != b"arm,gic-v3\0":
        fail(f"ADT /arm-io/gic compatible is {gic.get('compatible')!r}, expected arm,gic-v3")
    if gic.get("reg") != struct.pack("<4Q", 0, 0x10000, 0x80000, 0x200000):
        fail("ADT /arm-io/gic reg is not <0, 0x10000, 0x80000, 0x200000> (GICD/GICR relative to 0x17000000)")
    if gic.get("redistributor-stride") != struct.pack("<Q", 0x40000):
        fail("ADT /arm-io/gic redistributor-stride is not 0x40000")
    if gic.get("interrupt-controller") != b"master\0":
        fail("ADT /arm-io/gic must keep interrupt-controller=master for PE_init_platform")
    arm_io = nodes.get("/device-tree/arm-io")
    if arm_io is None or arm_io.get("ranges") != struct.pack("<3Q", 0, 0x17000000, 0x280000):
        fail("ADT /arm-io/ranges is not <0, 0x17000000, 0x280000>; GIC base would be wrong")
    print("ADT GIC node: /arm-io/gic compatible=arm,gic-v3 reg=<0,0x10000,0x80000,0x200000> stride=0x40000 (GICD=0x17000000 GICR=0x17080000)")
    cpu0 = nodes.get("/device-tree/cpus/cpu0")
    want_cpu_regs = int(str(adt.get("cpu_regs", "0")), 0)
    if cpu0 is None or cpu0.get("reg") != struct.pack("<I", want_cpu_regs):
        fail(f"ADT /cpus/cpu0/reg is {None if cpu0 is None else cpu0.get('reg')!r}, expected cpu_regs={want_cpu_regs:#x}")
    print(f"ADT cpu0/reg: 0x{want_cpu_regs:x} (v43 CPU4 XNU)")
    expected = []
    for table in ("defaults", "chosen"):
        properties = nodes.get(f"/device-tree/{table}")
        if properties is None:
            fail(f"ADT is missing /device-tree/{table}")
        for name in sorted((adt.get(table, {}).get("u32", {}) or {})):
            value = adt[table]["u32"][name]
            if not isinstance(value, int) or isinstance(value, bool) or not 0 <= value <= 0xFFFFFFFF:
                fail(f"board.toml [payload.adt.{table}.u32] {name} is not a u32: {value!r}")
            if properties.get(name) != struct.pack("<I", value):
                fail(f"ADT /{table} property {name} is missing or not {value}")
            expected.append(f"{table}.{name}={value}")
    chosen_props = nodes.get("/device-tree/chosen")
    if chosen_props is None:
        fail("ADT is missing /device-tree/chosen")
    for prop in ("dram-base", "dram-size"):
        if not isinstance(chosen_props.get(prop), bytes) or len(chosen_props[prop]) != 8:
            fail(f"ADT /chosen {prop} must be an 8-byte integer property")
    dram_base_value, dram_size_value = struct.unpack("<QQ", chosen_props["dram-base"] + chosen_props["dram-size"])
    want_dram_base = int(str(adt.get("dram_base", "0")), 0)
    want_dram_size = int(str(payload["dram_size"]), 0)
    if (dram_base_value == 0) != (dram_size_value == 0):
        fail(f"ADT /chosen dram-base={dram_base_value:#x} dram-size={dram_size_value:#x}: must both be zero "
             "(DarwinBoot rewrite sentinel) or both nonzero")
    if dram_base_value != want_dram_base or dram_size_value != want_dram_size:
        fail(f"ADT /chosen dram-base={dram_base_value:#x} dram-size={dram_size_value:#x} does not match "
             f"board.toml expected {want_dram_base:#x}/{want_dram_size:#x}")
    if dram_base_value == 0 and dram_size_value == 0:
        print("ADT dram window: 0x0/0x0 DarwinBoot rewrite sentinel (runtime Address/WindowSize); "
              "/memory/reg still pending real-device read-only verification")
    else:
        print(f"ADT dram window: explicit dram-base={dram_base_value:#x} dram-size={dram_size_value:#x} "
              "(must be read-only-confirmed on hardware)")
    want_root_match = adt.get("root_match_volume_uuid")
    root_matching = chosen_props.get("root-matching")
    if want_root_match:
        try:
            canonical_uuid = str(uuid.UUID(str(want_root_match))).upper()
        except (ValueError, AttributeError):
            fail(f"board.toml [payload.adt] root_match_volume_uuid is not a UUID: {want_root_match!r}")
        expected_root_matching = (
            '<dict><key>IOProviderClass</key><string>IOMedia</string>'
            '<key>IOPropertyMatch</key><dict><key>UUID</key><string>'
            + canonical_uuid + '</string></dict></dict>\0'
        ).encode("ascii")
        if root_matching != expected_root_matching:
            fail("ADT /chosen/root-matching is not the upstream XML plist with uppercase volume UUID")
        print(f"ADT root-matching: IOMedia UUID={canonical_uuid} (XML plist, {len(root_matching)} bytes)")
    elif root_matching is not None:
        fail("ADT has /chosen/root-matching but board.toml [payload.adt] root_match_volume_uuid is absent")
    memory_map = nodes.get("/device-tree/chosen/memory-map")
    if memory_map is None:
        fail("ADT is missing /device-tree/chosen/memory-map")
    has_dense = "RAMDisk" in memory_map
    has_packed = "PackedRAMDisk" in memory_map
    if has_dense and has_packed:
        fail("ADT memory-map has both RAMDisk and PackedRAMDisk")
    has_ramdisk = has_dense or has_packed
    for key in ("RAMDisk", "PackedRAMDisk"):
        if key in memory_map and memory_map[key] != bytes(16):
            fail(f"ADT {key} placeholder must be 16 zero bytes, got {len(memory_map[key])} bytes")
    packed_requested = bool(adt.get("packed_data_ramdisk"))
    if ramdisk and packed_requested and not has_packed:
        fail("ADT is missing /chosen/memory-map/PackedRAMDisk placeholder for packed data ramdisk")
    if ramdisk and not packed_requested and not has_dense:
        fail("ADT is missing /chosen/memory-map/RAMDisk placeholder for --ramdisk")
    if not ramdisk and has_ramdisk:
        fail("ADT has a RAMDisk placeholder but --ramdisk was not supplied")
    has_trust_cache = "TrustCache" in memory_map
    if has_trust_cache and memory_map["TrustCache"] != bytes(16):
        fail(f"ADT TrustCache placeholder must be 16 zero bytes, got {len(memory_map['TrustCache'])} bytes")
    if trust_cache and not has_trust_cache:
        fail("ADT is missing /chosen/memory-map/TrustCache placeholder for --trust-cache")
    if not trust_cache and has_trust_cache:
        fail("ADT has a TrustCache placeholder but --trust-cache was not supplied")
    kind = "PackedRAMDisk" if has_packed else ("RAMDisk" if has_dense else "absent")
    print(f"ADT u32 tables: {', '.join(expected) or 'none'}")
    print(f"ADT memory-map: {kind}={'16 zero bytes' if has_ramdisk else 'absent'}, TrustCache={'16 zero bytes' if has_trust_cache else 'absent'}")
    return adt_path.stat().st_size, sha256(adt_path), has_ramdisk, has_trust_cache, has_packed


def check_unixnu_toml(config_path, ramdisk_name=None, data_ramdisk=False):
    text = config_path.read_text(encoding="utf-8")
    try:
        config = tomllib.loads(text)
    except tomllib.TOMLDecodeError as error:
        fail(f"{config_path} is not valid TOML: {error}")
    entries = config.get("entry", [])
    xnu = [entry for entry in entries if entry.get("id") == "xnu"]
    if len(xnu) != 1:
        fail(f"{config_path}: expected exactly one [[entry]] id = \"xnu\", found {len(xnu)}")
    entry = xnu[0]
    if entry.get("path") != "Payloads/kernel.macho":
        fail(f"{config_path}: entry xnu path is {entry.get('path')!r}, expected 'Payloads/kernel.macho'")
    if entry.get("type") != "xnu":
        fail(f"{config_path}: entry xnu type is {entry.get('type')!r}, expected 'xnu'")
    args = entry.get("args", "")
    initrd = entry.get("initrd")
    if ramdisk_name:
        expected_initrd = f"Payloads/{ramdisk_name}"
        if initrd != expected_initrd:
            fail(f"{config_path}: entry xnu initrd is {initrd!r}, expected {expected_initrd!r} for --ramdisk")
        if data_ramdisk:
            # A Data seed is a secondary block device, not the root MD0: upstream
            # payload.py adds initrd only and keeps disk root matching by OS UUID.
            if "rd=md0" in args.split():
                fail(f"{config_path}: Data ramdisk must not carry rd=md0 (root is the UUID-matched OS volume): {args!r}")
        elif "rd=md0" not in args.split():
            fail(f"{config_path}: root --ramdisk requires rd=md0 in entry xnu args: {args!r}")
    else:
        if "rd=md0" in args.split():
            fail(f"{config_path}: args still carry rd=md0 without --ramdisk: {args!r}")
        if initrd is not None or "initrd" in text:
            fail(f"{config_path}: initrd is present without --ramdisk")
    drivers = [driver.get("path") for driver in config.get("driver", [])]
    if "Payloads/DarwinBoot.efi" not in drivers:
        fail(f"{config_path}: [[driver]] Payloads/DarwinBoot.efi is missing (drivers: {drivers})")
    if ramdisk_name and data_ramdisk:
        print(f"unixnu.toml: OK (entry path {entry['path']}, driver {drivers}, data initrd {initrd}, no rd=md0)")
    elif ramdisk_name:
        print(f"unixnu.toml: OK (entry path {entry['path']}, driver {drivers}, initrd {initrd}, rd=md0)")
    else:
        print(f"unixnu.toml: OK (entry path {entry['path']}, driver {drivers}, no initrd/rd=md0)")
    print(f"kernel args: {args}")
    return args, sha256(config_path)


def update_sha256sums(root, efi_dir):
    lines = []
    for path in sorted(p for p in efi_dir.rglob("*") if p.is_file()):
        lines.append(f"{sha256(path)}  {path.relative_to(root).as_posix()}")
    (root / "SHA256SUMS.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"SHA256SUMS.txt: {len(lines)} file(s)")
    for line in lines:
        print("  " + line)


def choose_size_mib(content_bytes, requested):
    if requested:
        return int(requested)
    for bucket in BUCKETS_MIB:
        if content_bytes * 1.05 <= bucket * 1024 * 1024:
            return bucket
    needed = int((content_bytes * 1.05) // (1024 * 1024)) + 1
    return needed


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--kernel", required=True, type=Path, help="kernel.macho from the fairlady-xnu-<run> artifact")
    parser.add_argument("--payload-root", type=Path, default=REPO / "payload-root")
    parser.add_argument("--output", type=Path, default=REPO.parent / "Mu-fairlady-payload-v13.img")
    parser.add_argument("--size-mib", type=int, default=None,
                        help="FAT volume size; default: smallest bucket in %s that fits with 5 percent headroom" % (BUCKETS_MIB,))
    parser.add_argument("--manifest", type=Path, default=None, help="write the JSON summary here")
    parser.add_argument("--ramdisk", type=Path, default=None,
                        help="dense raw root/Data ramdisk; installed as Payloads/<ramdisk-name> and ADT --ramdisk")
    parser.add_argument("--ramdisk-name", default=DEFAULT_RAMDISK_NAME,
                        help="basename under Payloads/ (default: scratch-data.img)")
    parser.add_argument("--trust-cache", type=Path, default=None,
                        help="DarwinBoot version-2 trust-cache bundle; installed as Payloads/kernel.macho.trustcache and ADT --trust-cache")
    parser.add_argument("--diagnostic-label", default=None,
                        help="mark the manifest as a diagnostic kernel with this exact label")
    parser.add_argument("--diagnostic-notice", default=None,
                        help="optional extra notice recorded in the diagnostic manifest")
    options = parser.parse_args()

    if not re.fullmatch(r"[A-Za-z0-9_.-]+", options.ramdisk_name) or options.ramdisk_name in (".", ".."):
        fail(f"invalid --ramdisk-name: {options.ramdisk_name!r}")

    root = options.payload_root.resolve()
    efi = root / "EFI"
    payloads = efi / "UniXNU/Payloads"
    for required in (efi / "UniXNU/UniXNU.efi", efi / "UniXNU/unixnu.toml", payloads / "DarwinBoot.efi"):
        if not required.is_file():
            fail(f"payload-root is incomplete: {required} missing")
    if not (REPO / "tools/mkfat16-image.py").is_file():
        fail("tools/mkfat16-image.py not found next to this script's repository")
    if options.ramdisk is None and (payloads / options.ramdisk_name).exists():
        fail(f"stale ramdisk exists at {payloads / options.ramdisk_name}; pass --ramdisk or clean payload-root")
    if options.trust_cache is None and (payloads / "kernel.macho.trustcache").exists():
        fail("stale kernel.macho.trustcache exists; pass --trust-cache or clean payload-root")

    # 1-2. validate and install the kernel
    size, kernel_sha, _cputype, _filetype = check_kernel(options.kernel.resolve())
    target = payloads / "kernel.macho"
    shutil.copyfile(options.kernel.resolve(), target)
    print(f"installed {target} ({size} bytes)")

    # 2a. validate and install the optional DarwinBoot trust-cache sidecar
    trust_cache_info = None
    if options.trust_cache is not None:
        trust_cache_info = check_trustcache(options.trust_cache.resolve())
        board_now = tomllib.loads((REPO / "board.toml").read_text(encoding="utf-8"))
        allowed_trust = board_now.get("payload", {}).get("trust_cache_sha256")
        if allowed_trust is not None:
            if not isinstance(allowed_trust, list) or not allowed_trust or not all(
                    isinstance(item, str) and re.fullmatch(r"[0-9a-f]{64}", item) for item in allowed_trust):
                fail("board.toml [payload].trust_cache_sha256 must be a non-empty list of lowercase SHA-256 strings")
            if trust_cache_info["sha256"] not in allowed_trust:
                fail(f"trustcache sha256 {trust_cache_info['sha256']} is not in board.toml [payload].trust_cache_sha256")
            print(f"trustcache: sha256 allowed by board.toml [payload].trust_cache_sha256 ({len(allowed_trust)} pin)")
        trust_target = payloads / "kernel.macho.trustcache"
        shutil.copyfile(options.trust_cache.resolve(), trust_target)
        print(f"installed {trust_target} ({trust_cache_info['bytes']} bytes)")

    # 2b. validate and install the optional dense ramdisk
    ramdisk_info = None
    if options.ramdisk is not None:
        ramdisk_info = check_ramdisk(options.ramdisk.resolve())
        ramdisk_target = payloads / options.ramdisk_name
        shutil.copyfile(options.ramdisk.resolve(), ramdisk_target)
        ramdisk_info["installed_path"] = f"EFI/UniXNU/Payloads/{options.ramdisk_name}"
        ramdisk_info["initrd"] = f"Payloads/{options.ramdisk_name}"
        print(f"installed {ramdisk_target} ({ramdisk_info['bytes']} bytes)")

    board_now = tomllib.loads((REPO / "board.toml").read_text(encoding="utf-8"))
    packed_requested = bool(board_now.get("payload", {}).get("adt", {}).get("packed_data_ramdisk"))
    if options.ramdisk is not None and bool(ramdisk_info.get("packed")) != packed_requested:
        fail(f"board.toml [payload.adt].packed_data_ramdisk={packed_requested} does not match --ramdisk format {ramdisk_info.get('format')}")
    if options.ramdisk is None and packed_requested:
        fail("board.toml [payload.adt].packed_data_ramdisk is true but no --ramdisk was supplied")

    # 3. regenerate the ADT sidecar
    adt_path = payloads / "kernel.macho.adt"
    adt_size, adt_sha, has_ramdisk_property, has_trust_cache_property, has_packed_ramdisk_property = regenerate_adt(
        REPO / "board.toml", adt_path, ramdisk=options.ramdisk is not None,
        trust_cache=options.trust_cache is not None)
    print(f"kernel.macho.adt: {adt_size} bytes sha256 {adt_sha}")

    # 4. unixnu.toml checks
    args, toml_sha = check_unixnu_toml(efi / "UniXNU/unixnu.toml",
                                       options.ramdisk_name if options.ramdisk is not None else None,
                                       data_ramdisk=packed_requested)

    # 5. checksum list
    update_sha256sums(root, efi)

    # 6. pack
    content_bytes = sum(p.stat().st_size for p in efi.rglob("*") if p.is_file())
    size_mib = choose_size_mib(content_bytes, options.size_mib)
    out = options.output.resolve()
    out.parent.mkdir(parents=True, exist_ok=True)
    print(f"packing {out} (content {content_bytes} bytes, size {size_mib} MiB)")
    subprocess.run([sys.executable, str(REPO / "tools/mkfat16-image.py"), "--source", str(efi),
                    "--output", str(out), "--size-mib", str(size_mib)], check=True)
    payload_bytes = out.stat().st_size
    payload_sha = sha256(out)

    board = tomllib.loads((REPO / "board.toml").read_text(encoding="utf-8"))
    board_size_mib = int(board.get("payload", {}).get("size_mib", 0)) or None
    within_fastboot = payload_bytes <= FASTBOOT_MAX_BYTES
    within_board = (board_size_mib is None) or (size_mib <= board_size_mib)
    within_180mib = (payload_bytes <= ABSOLUTE_PAYLOAD_MAX_BYTES and content_bytes <= ABSOLUTE_PAYLOAD_MAX_BYTES)

    summary = {
        "payload_image": str(out),
        "payload_bytes": payload_bytes,
        "payload_sha256": payload_sha,
        "size_mib": size_mib,
        "content_bytes": content_bytes,
        "capacity": {
            "fastboot_max_download_bytes": FASTBOOT_MAX_BYTES,
            "within_fastboot_limit": within_fastboot,
            "board_toml_size_mib": board_size_mib,
            "within_board_size_mib": within_board,
            "absolute_max_bytes": ABSOLUTE_PAYLOAD_MAX_BYTES,
            "within_180mib_limit": within_180mib,
        },
        "kernel_macho": {"bytes": size, "sha256": kernel_sha},
        "kernel_macho_adt": {"bytes": adt_size, "sha256": adt_sha},
        "adt_memory_map": {
            "RAMDisk": has_ramdisk_property and not has_packed_ramdisk_property,
            "placeholder_bytes": 16 if has_ramdisk_property else 0,
            "PackedRAMDisk": has_packed_ramdisk_property,
            "TrustCache": has_trust_cache_property,
            "TrustCache_placeholder_bytes": 16 if has_trust_cache_property else 0,
        },
        "unixnu_toml_sha256": toml_sha,
        "kernel_args": args,
        "hardware_tested": False,
    }
    if ramdisk_info is not None:
        summary["ramdisk"] = ramdisk_info
    if trust_cache_info is not None:
        summary["trust_cache"] = trust_cache_info
    if options.diagnostic_label:
        summary["diagnostic_kernel"] = True
        summary["official_fairlady_build"] = False
        summary["label"] = options.diagnostic_label
        if options.diagnostic_notice:
            summary["diagnostic_notice"] = options.diagnostic_notice
    print(json.dumps(summary, indent=2, ensure_ascii=False))
    if options.manifest:
        options.manifest.write_text(json.dumps(summary, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        print(f"manifest: {options.manifest} sha256 {sha256(options.manifest)}")
    if not within_fastboot:
        fail(f"payload {payload_bytes} bytes exceeds FB_MAX_DOWNLOAD {FASTBOOT_MAX_BYTES}")
    if not within_board:
        fail(f"payload {payload_bytes} bytes / size_mib {size_mib} exceeds board.toml [payload].size_mib {board_size_mib}")
    if not within_180mib:
        fail(f"payload {payload_bytes} bytes / content {content_bytes} bytes exceeds the v38 180 MiB ceiling ({ABSOLUTE_PAYLOAD_MAX_BYTES} bytes)")


if __name__ == "__main__":
    main()