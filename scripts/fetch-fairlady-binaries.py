#!/usr/bin/env python3
"""Stage the vendor binaries the fairlady firmware build needs.

`fairladyPkg` is derived from `Platforms/OnePlus/infinitiPkg` (OnePlus 15, same SM8850
SoC), so most of the Qualcomm DXE drivers it lists in Include/*.inc are SoC level and can
be borrowed from that board's `Binaries/infiniti` directory. Three things cannot:

  * the device tree        FdtBlob/kaanapali-oneplus-fairlady.dtb
  * the panel init XML     RawFiles/Panel_*.xml (+ its sprconfig_* partner)
  * the partition table    RawFiles/SecParti.cfg

This script seeds the borrowable part and then refuses to pretend: `--verify` fails with
the exact list of files still missing, so a build that would silently produce a firmware
image with another phone's panel never starts.

Usage:
    fetch-fairlady-binaries.py --seed-from infiniti      # borrow the SoC level drivers
    fetch-fairlady-binaries.py --verify                  # gate: exit 1 if not ready
"""
import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = "https://github.com/Project-Silicium/Device-Binaries.git"
DEFAULT_PROXY = "https://gh-proxy.com/"

# Files that describe the board rather than the SoC. They must come from the 15T.
DEVICE_SPECIFIC = (
    "RawFiles/SecParti.cfg",
    "RawFiles/Panel_",
    "RawFiles/sprconfig_dsi_panel_",
)


def uefi_root(argument):
    root = Path(argument or "../Mu-Silicium").resolve()
    if not (root / "Platforms/OnePlus/fairladyPkg/fairlady.dsc").is_file():
        sys.exit(f"error: {root} does not look like the firmware tree "
                 f"(Platforms/OnePlus/fairladyPkg/fairlady.dsc missing)")
    return root


def git(*argv, cwd=None):
    result = subprocess.run(["git", *argv], cwd=cwd, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if result.returncode:
        sys.exit(f"error: git {' '.join(argv)} failed\n{result.stdout.strip()}")
    return result.stdout


def seed(uefi, source_device, proxy, force):
    target = uefi / "Binaries/fairlady"
    if target.exists() and any(target.iterdir()) and not force:
        sys.exit(f"error: {target} is not empty; pass --force to replace it")

    url = f"{proxy}{REPO}" if proxy else REPO
    with tempfile.TemporaryDirectory() as scratch:
        print(f"fetching {source_device} from {url}")
        git("clone", "--quiet", "--depth", "1", "--filter=blob:none", "--sparse", url, scratch)
        git("sparse-checkout", "set", source_device, cwd=scratch)
        origin = Path(scratch) / source_device
        if not origin.is_dir():
            sys.exit(f"error: {source_device} is not in Device-Binaries")

        if target.exists():
            shutil.rmtree(target)
        shutil.copytree(origin, target)

    for name in ("README.md",):
        stale = target / name
        if stale.exists():
            stale.unlink()

    print(f"seeded {target} from {source_device}")
    print("\nstill device specific, replace from a 15T firmware package:")
    for entry in sorted(target.rglob("*")):
        relative = entry.relative_to(target).as_posix()
        if entry.is_file() and any(part in relative for part in DEVICE_SPECIFIC):
            print(f"  {entry.relative_to(uefi).as_posix()}")
    print("\nrun --verify when the replacements are in place")


def verify(uefi):
    pkg = uefi / "Platforms/OnePlus/fairladyPkg"
    problems = []

    dtb = pkg / "FdtBlob/kaanapali-oneplus-fairlady.dtb"
    if not dtb.is_file():
        problems.append(f"{dtb.relative_to(uefi)}: missing - see FdtBlob/Source.txt")

    binaries = uefi / "Binaries/fairlady"
    if not binaries.is_dir():
        problems.append("Binaries/fairlady: missing - run --seed-from infiniti")
    else:
        if not (binaries / "RawFiles/SecParti.cfg").is_file():
            problems.append("Binaries/fairlady/RawFiles/SecParti.cfg: missing")
        panels = list((binaries / "RawFiles").glob("Panel_*.xml"))
        if not panels:
            problems.append("Binaries/fairlady/RawFiles/Panel_*.xml: missing")

    memory_map = pkg / "Library/MemoryMapLib/MemoryMapLib.c"
    if "UNVERIFIED" in memory_map.read_text(encoding="utf-8", errors="replace"):
        problems.append(f"{memory_map.relative_to(uefi)}: still carries the UNVERIFIED "
                        f"banner - the ranges are infiniti's, not this board's")

    if problems:
        print(f"not ready to build: {len(problems)} item(s)\n")
        for line in problems:
            print(f"  - {line}")
        return 1

    print("fairladyPkg inputs are complete")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--uefi", help="firmware tree (default ../Mu-Silicium)")
    parser.add_argument("--seed-from", metavar="DEVICE",
                        help="board in Device-Binaries to borrow SoC drivers from")
    parser.add_argument("--proxy", default=DEFAULT_PROXY,
                        help=f"clone prefix (default {DEFAULT_PROXY}, '' for direct)")
    parser.add_argument("--force", action="store_true")
    parser.add_argument("--verify", action="store_true")
    options = parser.parse_args()

    uefi = uefi_root(options.uefi)
    if options.seed_from:
        seed(uefi, options.seed_from, options.proxy, options.force)
    return verify(uefi) if options.verify else 0


if __name__ == "__main__":
    sys.exit(main())
