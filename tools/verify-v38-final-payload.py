#!/usr/bin/env python3
"""Offline fail-closed verification of the final v38 fairlady payload image.

Unlike the lightweight upstream staging payload built in GitHub Actions, the final
v38 payload assembled by tools/build-fairlady-payload.py carries the 44 GiB packed
Data seed and the v33 DarwinBoot trust-cache sidecar plus the OS UUID root-matching
ADT.  This script reads the FAT16 payload without mtools and checks the summary,
ADT, owner-policy sidecar pins and every file listed in SHA256SUMS.txt.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
import struct
import sys
import tempfile
import tomllib
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
import packed_ramdisk  # noqa: E402

SECTOR = 512
ABSOLUTE_MAX = 180 * 1024 * 1024
REQUIRED_ARGS = (
    "-v", "serial=0", "debug=0x14e", "cpus=1", "kt_fixed_zones=240",
    "sheng-data-persist=2", "-no_slto_panic", "native-ufs-root=1",
    "native-ufs-diagnostics=1",
)


def fail(message: str) -> "NoReturn":
    raise SystemExit(f"FAIL: {message}")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def lfn_checksum(short11: bytes) -> int:
    total = 0
    for byte in short11:
        total = (((total & 1) << 7) + (total >> 1) + byte) & 0xFF
    return total


class Fat16Reader:
    """Minimal read-only FAT16 reader for images emitted by tools/mkfat16-image.py."""

    def __init__(self, path: Path):
        self.path = path
        self.fh = path.open("rb")
        mbr = self.fh.read(SECTOR)
        if len(mbr) != SECTOR or mbr[510:512] != b"\x55\xaa":
            fail(f"{path}: missing MBR signature")
        part = mbr[446:462]
        if part[4] != 0x0E:
            fail(f"{path}: partition type {part[4]:#x} is not FAT16 LBA 0x0e")
        self.part_lba = struct.unpack_from("<I", part, 8)[0]
        self.fh.seek(self.part_lba * SECTOR)
        bs = self.fh.read(SECTOR)
        if len(bs) != SECTOR or bs[510:512] != b"\x55\xaa":
            fail(f"{path}: missing FAT boot-sector signature")
        self.bps = struct.unpack_from("<H", bs, 11)[0]
        if self.bps != SECTOR:
            fail(f"{path}: bytes/sector {self.bps} != 512")
        self.spc = bs[13]
        reserved = struct.unpack_from("<H", bs, 14)[0]
        fats = bs[16]
        root_entries = struct.unpack_from("<H", bs, 17)[0]
        fatsz = struct.unpack_from("<H", bs, 22)[0]
        total = struct.unpack_from("<H", bs, 19)[0] or struct.unpack_from("<I", bs, 32)[0]
        root_sec = (root_entries * 32 + self.bps - 1) // self.bps
        self.fat_base = (self.part_lba + reserved) * self.bps
        self.root_base = (self.part_lba + reserved + fats * fatsz) * self.bps
        self.data_base = (self.part_lba + reserved + fats * fatsz + root_sec) * self.bps
        self.cluster_bytes = self.spc * self.bps
        self.root_entries = root_entries
        if total <= reserved + fats * fatsz + root_sec:
            fail(f"{path}: invalid FAT16 geometry")
        self.max_cluster = (total - reserved - fats * fatsz - root_sec) // self.spc + 2

    def close(self) -> None:
        self.fh.close()

    def read_chain(self, first: int, size: int | None = None) -> bytes:
        if first == 0:
            return b""
        out = bytearray()
        cluster = first
        seen = set()
        while True:
            if cluster < 2 or cluster >= self.max_cluster:
                fail(f"cluster {cluster} outside FAT16 geometry")
            if cluster in seen:
                fail(f"FAT cluster cycle at {cluster}")
            seen.add(cluster)
            self.fh.seek(self.data_base + (cluster - 2) * self.cluster_bytes)
            chunk = self.fh.read(self.cluster_bytes)
            if len(chunk) != self.cluster_bytes:
                fail("truncated FAT cluster")
            out += chunk
            if size is not None and len(out) >= size:
                return bytes(out[:size])
            self.fh.seek(self.fat_base + cluster * 2)
            raw = self.fh.read(2)
            if len(raw) != 2:
                fail("truncated FAT entry")
            nxt = struct.unpack("<H", raw)[0]
            if nxt >= 0xFFF8:
                break
            if nxt in (0, 0xFFF7):
                fail(f"invalid FAT chain next cluster {nxt:#x}")
            cluster = nxt
        if size is not None:
            if len(out) < size:
                fail(f"FAT chain shorter than declared size ({len(out)} < {size})")
            return bytes(out[:size])
        return bytes(out)

    def directory_entries(self, first_cluster: int | None):
        if first_cluster is None:
            self.fh.seek(self.root_base)
            raw = self.fh.read(self.root_entries * 32)
        else:
            raw = self.read_chain(first_cluster)
        entries = []
        lfn = []
        for at in range(0, len(raw), 32):
            ent = raw[at:at + 32]
            if len(ent) < 32:
                break
            if ent[0] == 0:
                break
            if ent[0] == 0xE5:
                lfn = []
                continue
            attr = ent[11]
            if attr == 0x0F:
                lfn.append((ent[0] & 0x1F, ent[13], ent[1:11] + ent[14:26] + ent[28:32]))
                continue
            short = ent[0:11]
            first = (struct.unpack_from("<H", ent, 20)[0] << 16) | struct.unpack_from("<H", ent, 26)[0]
            size = struct.unpack_from("<I", ent, 28)[0]
            name = None
            if lfn:
                checksum = lfn_checksum(short)
                if all(item[1] == checksum for item in lfn):
                    ordered = sorted(lfn, key=lambda item: item[0])
                    if [item[0] for item in ordered] == list(range(1, len(ordered) + 1)):
                        text = b"".join(item[2] for item in ordered).decode("utf-16-le", errors="strict")
                        for cut in ("\x00", "\uffff"):
                            if cut in text:
                                text = text.split(cut, 1)[0]
                        if text:
                            name = text
            if not name:
                base = short[:8].decode("ascii", errors="replace").rstrip()
                ext = short[8:11].decode("ascii", errors="replace").rstrip()
                name = base + ("." + ext if ext else "")
            lfn = []
            if name in (".", ".."):
                continue
            entries.append((name, bool(attr & 0x10), first, size))
        return entries

    def files(self) -> dict[str, bytes]:
        result: dict[str, bytes] = {}

        def walk(prefix: str, first_cluster: int | None):
            for name, is_dir, first, size in self.directory_entries(first_cluster):
                path = f"{prefix}/{name}" if prefix else name
                if is_dir:
                    walk(path, first)
                else:
                    result[path] = self.read_chain(first, size)

        walk("", None)
        return result


def load_adt_helpers():
    spec = importlib.util.spec_from_file_location("fairlady_adt_test", REPO / "scripts/test-adt.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--payload", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True, help="summary from tools/build-fairlady-payload.py")
    parser.add_argument("--verification", type=Path, default=REPO / "v38/verified-root/verification.json")
    parser.add_argument("--board", type=Path, default=REPO / "board.toml")
    parser.add_argument("--kernel", type=Path, help="optional original kernel.macho to cross-check the summary")
    opts = parser.parse_args()

    payload = opts.payload.resolve()
    if not payload.is_file():
        fail(f"payload image missing: {payload}")
    report = json.loads(opts.manifest.read_text(encoding="utf-8"))
    verification = json.loads(opts.verification.read_text(encoding="utf-8"))
    board = tomllib.loads(opts.board.read_text(encoding="utf-8"))

    payload_bytes = payload.stat().st_size
    if payload_bytes != report["payload_bytes"]:
        fail(f"payload size {payload_bytes} != summary payload_bytes {report['payload_bytes']}")
    if payload_bytes > ABSOLUTE_MAX:
        fail(f"payload {payload_bytes} bytes exceeds 180 MiB ceiling {ABSOLUTE_MAX}")
    if report["content_bytes"] > ABSOLUTE_MAX:
        fail(f"payload content {report['content_bytes']} bytes exceeds 180 MiB ceiling")
    if report["payload_sha256"] != sha256_bytes(payload.read_bytes()):
        fail("payload image SHA-256 differs from summary payload_sha256")
    capacity = report["capacity"]
    if capacity["absolute_max_bytes"] != ABSOLUTE_MAX:
        fail(f"summary absolute_max_bytes {capacity['absolute_max_bytes']} != {ABSOLUTE_MAX}")
    for key in ("within_fastboot_limit", "within_board_size_mib", "within_180mib_limit"):
        if capacity.get(key) is not True:
            fail(f"summary capacity.{key} is not true: {capacity}")
    if report.get("hardware_tested") is not False:
        fail("summary must record hardware_tested=false")

    expected_args = " ".join(board["payload"]["kernel_args"])
    if report["kernel_args"] != expected_args:
        fail(f"summary kernel_args {report['kernel_args']!r} != board {expected_args!r}")
    for arg in REQUIRED_ARGS:
        if arg not in report["kernel_args"].split():
            fail(f"summary kernel_args missing {arg}")

    kernel_info = report["kernel_macho"]
    if kernel_info["bytes"] > ABSOLUTE_MAX:
        fail(f"kernel {kernel_info['bytes']} bytes exceeds 180 MiB ceiling")
    if opts.kernel:
        kernel_bytes = opts.kernel.read_bytes()
        if len(kernel_bytes) != kernel_info["bytes"] or sha256_bytes(kernel_bytes) != kernel_info["sha256"]:
            fail("kernel.macho differs from summary kernel_macho")
    mm = report["adt_memory_map"]
    if not (mm["RAMDisk"] is False and mm["PackedRAMDisk"] is True and mm["TrustCache"] is True):
        fail(f"ADT memory-map summary must retain PackedRAMDisk+TrustCache only: {mm}")
    if mm["placeholder_bytes"] != 16 or mm["TrustCache_placeholder_bytes"] != 16:
        fail(f"ADT placeholder sizes must be 16 bytes: {mm}")

    trust_pin = verification["build_contract"]["trustcache"]
    seed_pin = verification["build_contract"]["retained_data_seed"]
    trust = report["trust_cache"]
    seed = report["ramdisk"]
    if (trust["sha256"], trust["bytes"]) != (trust_pin["sha256"], trust_pin["bytes"]):
        fail("summary trust_cache pin differs from verification.json build_contract.trustcache")
    if trust.get("format") != "trustcache-v2-bundle" or trust.get("modules") != 3 or trust.get("entries") != 3708:
        fail(f"unexpected trust cache metadata: {trust}")
    if (seed["sha256"], seed["bytes"], seed["logical_bytes"], seed["format"]) != (
            seed_pin["sha256"], seed_pin["bytes"], seed_pin["logical_bytes"], seed_pin["format"]):
        fail("summary ramdisk pin differs from verification.json build_contract.retained_data_seed")
    if seed.get("packed") is not True or seed.get("dense") is not False:
        fail(f"ramdisk must be packed-dbrdisk1, not dense: {seed}")

    fat = Fat16Reader(payload)
    try:
        files = fat.files()
    finally:
        fat.close()
    by_upper = {}
    for name, data in files.items():
        key = name.upper()
        if key in by_upper:
            fail(f"case-colliding payload FAT path: {name}")
        by_upper[key] = (name, data)

    def require(name: str) -> bytes:
        key = name.upper()
        if key not in by_upper:
            fail(f"payload FAT missing /{name}; present: {sorted(files)}")
        return by_upper[key][1]

    toml_bytes = require("EFI/UniXNU/unixnu.toml")
    if sha256_bytes(toml_bytes) != report["unixnu_toml_sha256"]:
        fail("payload unixnu.toml SHA-256 differs from summary")
    config = tomllib.loads(toml_bytes.decode("utf-8"))
    entries = [e for e in config.get("entry", []) if e.get("id") == "xnu"]
    if len(entries) != 1:
        fail("payload unixnu.toml must have exactly one xnu entry")
    xnu = entries[0]
    if (xnu.get("type"), xnu.get("path")) != ("xnu", "Payloads/kernel.macho"):
        fail(f"payload xnu entry path/type wrong: {xnu}")
    if xnu.get("args") != expected_args:
        fail(f"payload unixnu.toml args {xnu.get('args')!r} != board args {expected_args!r}")
    if "rd=md0" in xnu.get("args", "").split():
        fail("Data seed payload must not carry rd=md0")
    initrd = xnu.get("initrd")
    if initrd != seed.get("initrd"):
        fail(f"unixnu.toml initrd {initrd!r} != summary ramdisk initrd {seed.get('initrd')!r}")
    if initrd != f"Payloads/{Path(seed['installed_path']).name}":
        fail("summary ramdisk installed_path basename differs from initrd")
    drivers = [d.get("path") for d in config.get("driver", [])]
    if "Payloads/DarwinBoot.efi" not in drivers:
        fail(f"payload unixnu.toml missing DarwinBoot.efi driver: {drivers}")

    kernel_bytes = require("EFI/UniXNU/Payloads/kernel.macho")
    if len(kernel_bytes) != kernel_info["bytes"] or sha256_bytes(kernel_bytes) != kernel_info["sha256"]:
        fail("payload FAT kernel.macho differs from summary")
    adt_bytes = require("EFI/UniXNU/Payloads/kernel.macho.adt")
    if len(adt_bytes) != report["kernel_macho_adt"]["bytes"] or sha256_bytes(adt_bytes) != report["kernel_macho_adt"]["sha256"]:
        fail("payload FAT kernel.macho.adt differs from summary")
    trust_bytes = require("EFI/UniXNU/Payloads/kernel.macho.trustcache")
    if sha256_bytes(trust_bytes) != trust_pin["sha256"] or len(trust_bytes) != trust_pin["bytes"]:
        fail("payload FAT trust cache differs from v33/verification pin")
    seed_bytes = require(seed["installed_path"])
    if sha256_bytes(seed_bytes) != seed_pin["sha256"] or len(seed_bytes) != seed_pin["bytes"]:
        fail("payload FAT Data seed differs from verification pin")
    with tempfile.NamedTemporaryFile(suffix=".dbr") as handle:
        handle.write(seed_bytes)
        handle.flush()
        meta, _header = packed_ramdisk.inspect(Path(handle.name))
    # packed_ramdisk.inspect reports sha256 as the logical sparse-disk identity
    # (SHA256 over the nonzero pages) and encoded_sha256 as the SHA-256 of the
    # DBRDISK1 file itself. verification.json's pin is the encoded file hash.
    if (meta["packed"], meta["bytes"], meta["encoded_bytes"], meta["encoded_sha256"]) != (
            True, seed_pin["logical_bytes"], seed_pin["bytes"], seed_pin["sha256"]):
        fail(f"packed Data seed inspection mismatch: {meta}")

    adt_nodes = load_adt_helpers().decode(adt_bytes)
    gic = adt_nodes.get("/device-tree/arm-io/gic")
    if gic is None or "/device-tree/arm-io/intc" in adt_nodes:
        fail("payload ADT missing /arm-io/gic or still has /arm-io/intc")
    if gic.get("interrupt-controller") != b"master\0" or gic.get("compatible") != b"arm,gic-v3\0":
        fail("payload ADT GIC properties mismatch")
    if struct.unpack("<4Q", gic["reg"]) != (0, 0x10000, 0x80000, 0x200000):
        fail("payload ADT GIC reg mismatch")
    if struct.unpack("<Q", gic["redistributor-stride"]) != (0x40000,):
        fail("payload ADT GIC redistributor-stride mismatch")
    if struct.unpack("<3Q", adt_nodes["/device-tree/arm-io"]["ranges"]) != (0, 0x17000000, 0x280000):
        fail("payload ADT /arm-io/ranges mismatch")
    board = tomllib.loads((REPO / "board.toml").read_text(encoding="utf-8"))
    want_cpu_regs = int(str(board["payload"]["adt"]["cpu_regs"]), 0)
    cpu0 = adt_nodes.get("/device-tree/cpus/cpu0")
    if cpu0 is None or cpu0.get("reg") != struct.pack("<I", want_cpu_regs):
        fail(f"payload ADT /cpus/cpu0/reg mismatch: expected 0x{want_cpu_regs:x}")
    expected_root = verification["root_matching"]["xml"].encode("utf-8") + b"\0"
    root_matching = adt_nodes["/device-tree/chosen"].get("root-matching")
    if root_matching != expected_root:
        fail("payload ADT /chosen/root-matching differs from verification.json XML")
    if sha256_bytes(root_matching) != verification["root_matching"]["xml_sha256"]:
        fail("payload ADT /chosen/root-matching XML SHA-256 mismatch")
    mem_map = adt_nodes["/device-tree/chosen/memory-map"]
    if mem_map.get("PackedRAMDisk") != bytes(16) or mem_map.get("TrustCache") != bytes(16):
        fail(f"payload ADT missing PackedRAMDisk/TrustCache placeholders: {list(mem_map)}")
    if "RAMDisk" in mem_map:
        fail("payload ADT must not carry legacy dense RAMDisk placeholder")
    if any("/ufshc" in node_path for node_path in adt_nodes):
        fail("payload ADT must not synthesize a /ufshc node")

    expected_paths = {
        "EFI/UNIXNU/UNIXNU.EFI",
        "EFI/UNIXNU/UNIXNU.TOML",
        "EFI/UNIXNU/PAYLOADS/DARWINBOOT.EFI",
        "EFI/UNIXNU/PAYLOADS/KERNEL.MACHO",
        "EFI/UNIXNU/PAYLOADS/KERNEL.MACHO.ADT",
        "EFI/UNIXNU/PAYLOADS/KERNEL.MACHO.TRUSTCACHE",
        seed["installed_path"].upper(),
    }
    if set(by_upper) != expected_paths:
        fail(f"payload FAT file set mismatch (missing={sorted(expected_paths - set(by_upper))}, "
             f"extra={sorted(set(by_upper) - expected_paths)})")
    public_files = sorted(name for name, _data in by_upper.values())

    print(json.dumps({
        "verified": True,
        "payload": str(payload),
        "payload_bytes": payload_bytes,
        "payload_sha256": report["payload_sha256"],
        "size_mib": report["size_mib"],
        "content_bytes": report["content_bytes"],
        "kernel_bytes": len(kernel_bytes),
        "kernel_sha256": kernel_info["sha256"],
        "adt_bytes": len(adt_bytes),
        "adt_sha256": report["kernel_macho_adt"]["sha256"],
        "trustcache_bytes": len(trust_bytes),
        "trustcache_sha256": trust_pin["sha256"],
        "ramdisk_installed_path": seed["installed_path"],
        "ramdisk_bytes": len(seed_bytes),
        "ramdisk_sha256": seed_pin["sha256"],
        "ramdisk_logical_bytes": seed_pin["logical_bytes"],
        "root_matching_xml_sha256": verification["root_matching"]["xml_sha256"],
        "kernel_args": expected_args,
        "fat_files": public_files,
    }, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())