#!/usr/bin/env python3
"""Build the fairlady iOS 26.6.2 APFS Data seed on macOS (GitHub Actions).

This mirrors upstream scripts/prepare-owner-data-fixture.py and
scripts/seed-data-grow.py, but pins the plaintext fairlady OS launchd hash
(ea7e8675...) instead of pretending the upstream supplied-OS launchd pin
(8cec9a3c...) matches our decrypted fairlady OS image.

Steps:
  1. Create a 32 MiB UDTO APFS container ("OwnerData").
  2. Populate it with the real fairlady OS /private/var tree (tar members var/...).
  3. Verify the raw APFS container; pack it as DBRDISK1.
  4. Grow the APFS container to 44 GiB using upstream seed-data-grow.py.
  5. Verify the packed seed header/logical size and write seed-44gib.json.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import stat
import subprocess
import sys
import tarfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import packed_ramdisk  # noqa: E402

UPSTREAM_SUPPLIED_OS_LAUNCHD_SHA256 = "8cec9a3c44a443b08e977ccc5d577850316ad428c575dc01f09b018dbd5b6a25"
FAIRLADY_OS_LAUNCHD_SHA256 = "ea7e8675014ab69e0360ced7d8f03fe9593aaa3f446087d48162ef4e7749cf06"
EXPECTED_VAR_TAR_SHA256 = "e65ac08e2fbb6dfd5ecd6a7ad4c4effb6b9c5ed6e14a633184caf171c791dae6"


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def copy_var_tar(var_tar: Path, target: Path) -> tuple[int, int, int, int]:
    """Extract var/... from tar into target (Data volume root == /private/var)."""
    files = dirs = links = total = 0
    dir_modes: list[tuple[Path, int, int, int]] = []
    with tarfile.open(var_tar, "r:gz") as tf:
        for m in tf.getmembers():
            name = m.name.rstrip("/")
            if name == "var":
                rel = ""
            elif name.startswith("var/"):
                rel = name[4:]
            else:
                raise SystemExit(f"unexpected tar member outside var/: {m.name!r}")
            parts = Path(rel).parts if rel else ()
            if any(p in ("..", "") for p in parts) or Path(rel).is_absolute():
                raise SystemExit(f"unsafe tar member path: {m.name!r}")
            dst = target / rel if rel else target
            if m.isdir():
                dst.mkdir(parents=True, exist_ok=True)
                dir_modes.append((dst, stat.S_IMODE(m.mode), m.uid, m.gid))
                dirs += 1
            elif m.issym():
                dst.parent.mkdir(parents=True, exist_ok=True)
                if dst.is_symlink() or dst.exists():
                    dst.unlink()
                os.symlink(m.linkname, dst)
                if os.geteuid() == 0:
                    os.lchown(dst, m.uid, m.gid)
                links += 1
            elif m.islnk():
                link_target = target / m.linkname[4:] if m.linkname.startswith("var/") else target / m.linkname
                dst.parent.mkdir(parents=True, exist_ok=True)
                if dst.exists() or dst.is_symlink():
                    dst.unlink()
                os.link(link_target, dst)
                links += 1
            elif m.isfile():
                dst.parent.mkdir(parents=True, exist_ok=True)
                src = tf.extractfile(m)
                if src is None:
                    raise SystemExit(f"cannot read tar member {m.name}")
                with dst.open("wb") as out:
                    shutil.copyfileobj(src, out, 1024 * 1024)
                os.chmod(dst, stat.S_IMODE(m.mode))
                if os.geteuid() == 0:
                    os.chown(dst, m.uid, m.gid)
                files += 1
                total += m.size
            else:
                raise SystemExit(f"unsupported tar member type for {m.name!r}")
    # Apply directory modes deepest-first so restrictive parent modes do not block children.
    for dst, mode, uid, gid in sorted(dir_modes, key=lambda x: len(x[0].parts), reverse=True):
        os.chmod(dst, mode)
        if os.geteuid() == 0:
            os.chown(dst, uid, gid)
    for name in ("keybags", "mobile/tmp", "tmp", "run"):
        (target / name).mkdir(parents=True, exist_ok=True)
    os.chmod(target / "tmp", 0o1777)
    return files, dirs, links, total


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--var-tar", type=Path, required=True)
    ap.add_argument("--output-dir", type=Path, default=ROOT / "build/fairlady-data-seed")
    ap.add_argument("--grow-gib", type=int, default=44)
    ap.add_argument("--var-tar-sha256", default=EXPECTED_VAR_TAR_SHA256)
    ap.add_argument("--launchd-sha256", default=FAIRLADY_OS_LAUNCHD_SHA256)
    args = ap.parse_args()

    if not re.fullmatch(r"[0-9a-f]{64}", args.launchd_sha256):
        raise SystemExit("launchd sha256 must be lowercase hex")
    if args.var_tar_sha256:
        got = sha256(args.var_tar)
        if got != args.var_tar_sha256:
            raise SystemExit(f"var tar sha256 mismatch: {got} != {args.var_tar_sha256}")
    if args.launchd_sha256 == UPSTREAM_SUPPLIED_OS_LAUNCHD_SHA256:
        raise SystemExit("refuse to claim the upstream supplied-OS launchd pin matches fairlady")
    if args.launchd_sha256 != FAIRLADY_OS_LAUNCHD_SHA256:
        raise SystemExit(f"unexpected fairlady launchd pin {args.launchd_sha256}")

    out = args.output_dir.resolve()
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    raw = out / "owner-data-32.cdr"
    if raw.exists():
        raise SystemExit("refuse to overwrite existing raw seed")
    subprocess.run([
        "hdiutil", "create", "-size", "32m", "-layout", "NONE", "-fs", "APFS",
        "-volname", "OwnerData", "-type", "UDTO", str(raw),
    ], check=True)

    mount = out / "mount"
    mount.mkdir()
    attached = plistlib.loads(subprocess.check_output([
        "hdiutil", "attach", "-nobrowse", "-mountpoint", str(mount), "-plist", str(raw),
    ]))
    device = attached["system-entities"][0]["dev-entry"]
    volume_uuid = None
    files = dirs = links = total = 0
    try:
        vols = [e for e in attached["system-entities"] if e.get("mount-point") == str(mount)]
        if len(vols) != 1:
            raise SystemExit("require exactly one newly formatted APFS scratch volume")
        info = plistlib.loads(subprocess.check_output(["diskutil", "info", "-plist", vols[0]["dev-entry"]]))
        volume_uuid = info["VolumeUUID"]
        files, dirs, links, total = copy_var_tar(args.var_tar, mount)
    finally:
        subprocess.run(["hdiutil", "detach", device, "-force"], check=True)
    data = raw.read_bytes()
    if len(data) != 32 * 1024**2 or data[32:36] != b"NXSB":
        raise SystemExit("host formatting did not produce a 32 MiB raw APFS container")
    raw32 = dict(bytes=len(data), sha256=hashlib.sha256(data).hexdigest())

    base = out / "owner-data-32.dbr"
    base_meta = packed_ramdisk.pack(raw, base)
    grown = out / f"owner-data-{args.grow_gib}gib.dbr"
    grow_out = subprocess.check_output([
        sys.executable, str(ROOT / "tools/seed-data-grow.py"),
        "--gib", str(args.grow_gib), str(base), str(grown),
    ], text=True)
    grow_report = json.loads(grow_out)
    meta, header = packed_ramdisk.inspect(grown)
    if not meta["packed"] or meta["bytes"] != args.grow_gib * 1024**3:
        raise SystemExit(f"grown seed verification failed: {meta}")
    if header[32:36] != b"NXSB":
        raise SystemExit("grown seed does not start with NXSB")

    report = {
        "schema": "fairlady-data-seed-v37",
        "source_var_tar_sha256": sha256(args.var_tar),
        "source_regular_files": files,
        "source_dirs": dirs,
        "source_symlinks_and_links": links,
        "source_regular_bytes": total,
        "raw32_bytes": raw32["bytes"],
        "raw32_sha256": raw32["sha256"],
        "raw_seed_volume_uuid": volume_uuid,
        "launchd_pin": {
            "fairlady_os_launchd_sha256": args.launchd_sha256,
            "upstream_supplied_os_launchd_sha256": UPSTREAM_SUPPLIED_OS_LAUNCHD_SHA256,
            "upstream_guard_matches_fairlady": False,
            "policy": "fairlady-specific pin recorded; upstream supplied-OS provenance hash not duplicated or bypassed silently",
        },
        "packed_base": base_meta,
        "grow_gib": args.grow_gib,
        "grow_report": grow_report,
        "packed_grown": meta,
        "packed_grown_sha256": sha256(grown),
        "packed_grown_path": str(grown),
        "guest_mutable": True,
        "production_storage_qualified": False,
    }
    (out / "seed-44gib.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())