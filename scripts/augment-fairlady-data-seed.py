#!/usr/bin/env python3
"""Add the real iOS 26.6.2 ExclaveOS SILManager asset tree to the packed 44 GiB
RAM-only Data seed on macOS, preserving the seed's APFS container/volume UUID.

The existing v37 seed is unpacked to a sparse raw image, attached with hdiutil,
the verified assets tar is copied under System/ExclaveKit/... at the volume root,
the volume is detached, and the sparse image is packed again as DBRDISK1.
This only rewrites a local build artifact; nothing is written to the phone/UFS.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tarfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import packed_ramdisk  # noqa: E402

EXPECTED_BASE_SHA256 = "de31befd12830db2f712dd5a7b6ffefb4f52795bd7588ce90c16dfe04bc1f6ed"
EXPECTED_ASSETS_SHA256 = "d1d21424c4ed800b582fa1db70ec84c2864176ae4149e9b436ec5fa03ce47f9a"
EXPECTED_VOLUME_UUID = "84B04338-2588-44B8-BDA2-55C4059A3D60"
EXPECTED_BYTES = 44 * 1024**3
EXPECTED_FILES = 16
ASSET_PREFIX = ("System", "ExclaveKit")


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def run(*args: str) -> str:
    p = subprocess.run(args, check=True, capture_output=True, text=True)
    return p.stdout + p.stderr


def copy_assets(assets_tar: Path, mount: Path) -> list[dict]:
    records: list[dict] = []
    with tarfile.open(assets_tar, "r:gz") as tf:
        for m in tf.getmembers():
            parts = Path(m.name).parts
            if any(p in ("", ".", "..") for p in parts) or Path(m.name).is_absolute():
                raise SystemExit(f"unsafe asset path: {m.name!r}")
            if len(parts) < len(ASSET_PREFIX) or parts[:len(ASSET_PREFIX)] != ASSET_PREFIX:
                raise SystemExit(f"unexpected asset path outside System/ExclaveKit: {m.name!r}")
            dst = mount.joinpath(*parts)
            if m.isdir():
                dst.mkdir(parents=True, exist_ok=True)
                os.chmod(dst, 0o755)
            elif m.isfile():
                dst.parent.mkdir(parents=True, exist_ok=True)
                src = tf.extractfile(m)
                if src is None:
                    raise SystemExit(f"cannot read asset {m.name}")
                with dst.open("wb") as out:
                    shutil.copyfileobj(src, out, 1024 * 1024)
                os.chmod(dst, 0o644)
                digest = sha256(dst)
                records.append({"path": "/" + "/".join(parts), "bytes": dst.stat().st_size, "sha256": digest})
            else:
                raise SystemExit(f"unsupported asset member type: {m.name!r}")
    records.sort(key=lambda r: r["path"])
    if len(records) != EXPECTED_FILES:
        raise SystemExit(f"asset COUNT mismatch: {len(records)} != {EXPECTED_FILES}")
    return records


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base-dbr", type=Path, required=True)
    ap.add_argument("--base-sha256", default=EXPECTED_BASE_SHA256)
    ap.add_argument("--assets-tar", type=Path, required=True)
    ap.add_argument("--assets-sha256", default=EXPECTED_ASSETS_SHA256)
    ap.add_argument("--output-dir", type=Path, default=ROOT / "build/fairlady-data-seed-exclave")
    args = ap.parse_args()

    base_sha = sha256(args.base_dbr)
    assets_sha = sha256(args.assets_tar)
    if base_sha != args.base_sha256:
        raise SystemExit(f"base DBR sha256 mismatch: {base_sha} != {args.base_sha256}")
    if assets_sha != args.assets_sha256:
        raise SystemExit(f"assets tar sha256 mismatch: {assets_sha} != {args.assets_sha256}")

    blob = args.base_dbr.read_bytes()
    logical, extents = packed_ramdisk.regions(blob)
    if logical != EXPECTED_BYTES:
        raise SystemExit(f"base Data seed logical size {logical} != {EXPECTED_BYTES}")

    out = args.output_dir.resolve()
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    raw = out / "owner-data-44gib-exclave.raw"
    with raw.open("wb") as handle:
        handle.truncate(logical)
        for offset, data in extents:
            handle.seek(offset)
            handle.write(data)

    mount = out / "mount"
    mount.mkdir()
    attached = plistlib.loads(subprocess.check_output([
        "hdiutil", "attach", "-imagekey", "diskimage-class=CRawDiskImage",
        "-nobrowse", "-mountpoint", str(mount), "-plist", str(raw),
    ]))
    entities = attached["system-entities"]
    whole_device = entities[0].get("dev-entry")
    if not whole_device or not any(e.get("mount-point") == str(mount) for e in entities):
        raise SystemExit("newly attached Data seed was not mounted")
    volumes = [e for e in entities if e.get("mount-point") == str(mount)]
    info = plistlib.loads(subprocess.check_output(["diskutil", "info", "-plist", volumes[0]["dev-entry"]]))
    volume_uuid = info.get("VolumeUUID")
    if volume_uuid != EXPECTED_VOLUME_UUID:
        subprocess.run(["hdiutil", "detach", whole_device, "-force"], check=False)
        raise SystemExit(f"unexpected Data seed volume UUID: {volume_uuid}")
    records: list[dict] = []
    try:
        if (mount / "System/ExclaveKit").exists():
            raise SystemExit("base seed already contains System/ExclaveKit")
        records = copy_assets(args.assets_tar, mount)
        for key, rel in (
            ("cam_mic.plist", "System/ExclaveKit/System/Library/PrivateFrameworks/SILManagerAssets.framework/cam_mic.plist"),
            ("cursor.plist", "System/ExclaveKit/System/Library/Frameworks/SILManagerComponent.framework/secureindicatorassets/cursor.plist"),
            ("cam_mic.bin", "System/ExclaveKit/System/Library/PrivateFrameworks/SILManagerAssets.framework/cam_mic.bin"),
            ("cursor.bin", "System/ExclaveKit/System/Library/Frameworks/SILManagerComponent.framework/secureindicatorassets/cursor.bin"),
        ):
            if not (mount / rel).is_file() or (mount / rel).stat().st_size == 0:
                raise SystemExit(f"required ExclaveOS asset missing after copy: {key}")
    finally:
        subprocess.run(["hdiutil", "detach", whole_device, "-force"], check=True)

    header = raw.open("rb").read(4096)
    if header[32:36] != b"NXSB":
        raise SystemExit("augmented image does not start with NXSB")
    packed_path = out / "owner-data-44gib-exclave-v70.dbr"
    meta = packed_ramdisk.pack(raw, packed_path)
    inspected, packed_header = packed_ramdisk.inspect(packed_path)
    if not inspected["packed"] or inspected["bytes"] != EXPECTED_BYTES or packed_header[32:36] != b"NXSB":
        raise SystemExit(f"packed verification failed: {inspected}")
    report = {
        "schema": "fairlady-data-seed-exclave-v70",
        "base_dbr_sha256": base_sha,
        "assets_tar_sha256": assets_sha,
        "volume_uuid_preserved": volume_uuid,
        "logical_bytes": logical,
        "asset_files": records,
        "packed": inspected,
        "packed_sha256": sha256(packed_path),
        "guest_mutable": True,
        "written_to_ufs": False,
    }
    (out / "seed-44gib-exclave-v70.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())