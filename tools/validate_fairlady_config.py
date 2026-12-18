#!/usr/bin/env python3
"""Validate the fairlady Mu-Silicium device configuration against the repository."""
import argparse
import re
import shutil
import sys
import tempfile
import tomllib
import types
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--repo",
        type=Path,
        default=Path(__file__).resolve().parent.parent,
        help="fairlady repository root (default: parent of tools/)",
    )
    parser.add_argument(
        "--uefi-root",
        type=Path,
        help="Mu-Silicium checkout containing the installed overlay and config",
    )
    parser.add_argument(
        "--upstream",
        type=Path,
        help="optional UniXNU checkout used to exercise firmware.uefi_config()",
    )
    args = parser.parse_args()

    repo = args.repo.resolve()
    cfg_path = repo / "uefi-overlay/Resources/Configs/fairlady.toml"
    cfg = tomllib.loads(cfg_path.read_text(encoding="utf-8"))
    board = tomllib.loads((repo / "board.toml").read_text(encoding="utf-8"))

    assert cfg["boot_shim"]["requires_kernel_header"] is True
    assert cfg["uefi_fd"]["base"] == 0xC6900000
    assert cfg["uefi_fd"]["size"] == 0x300000
    assert cfg["boot_image_kernel"]["kernel_compression"] == "gzip"
    assert cfg["boot_image_kernel"]["append_dtb"] is True
    assert cfg["boot_image"]["header_version"] == 4
    assert board["firmware"]["config"] == "fairlady"
    assert cfg["uefi_fd"]["size"] % 4096 == 0
    blocks = cfg["uefi_fd"]["size"] // 4096

    mem = (
        repo
        / "uefi-overlay/Platforms/OnePlus/fairladyPkg/Library/MemoryMapLib/MemoryMapLib.c"
    ).read_text(encoding="utf-8")
    match = re.search(r'"UEFI_FD"\s*,\s*0x([0-9A-Fa-f]+)\s*,\s*0x([0-9A-Fa-f]+)', mem)
    assert match, "UEFI_FD entry not found"
    assert int(match.group(1), 16) == cfg["uefi_fd"]["base"]
    assert int(match.group(2), 16) == cfg["uefi_fd"]["size"]
    # CPU_Vectors intentionally omitted for diagnostic experiment A (see porting.toml).
    for name, addr, size in (
        ("FD_Reserved", 0xC6800000, 0x00100000),
        ("UEFI_FD_Reserved", 0xC6C00000, 0x00200000),
    ):
        row = re.search(
            rf'"{name}"\s*,\s*0x([0-9A-Fa-f]+)\s*,\s*0x([0-9A-Fa-f]+)', mem
        )
        assert row, f"{name} entry not found"
        assert int(row.group(1), 16) == addr
        assert int(row.group(2), 16) == size

    workflow = (repo / ".github/workflows/firmware.yml").read_text(encoding="utf-8")
    assert (
        "device/uefi-overlay/Resources/Configs/fairlady.toml "
        "uefi/Resources/Configs/fairlady.toml"
    ) in workflow
    assert "tools/validate_fairlady_config.py" in workflow
    xbl_overlay = (
        repo
        / "uefi-overlay/Silicon/Qualcomm/QcomPkg/Library/PlatformPeiLib/XblProtocols.c"
    )
    assert xbl_overlay.is_file()
    assert "Current < Limit" in xbl_overlay.read_text(encoding="utf-8")
    assert (
        "device/uefi-overlay/Silicon/Qualcomm/QcomPkg/Library/PlatformPeiLib/XblProtocols.c "
        "uefi/Silicon/Qualcomm/QcomPkg/Library/PlatformPeiLib/XblProtocols.c"
    ) in workflow
    dsc_path = repo / "uefi-overlay/Platforms/OnePlus/fairladyPkg/fairlady.dsc"
    assert dsc_path.is_file()

    print(f"PASS parse {cfg_path.relative_to(repo).as_posix()}")
    print(
        f"PASS board.toml firmware.config={board['firmware']['config']} "
        f"dsc={board['firmware']['dsc']}"
    )
    print(
        f"PASS [uefi_fd] base=0x{cfg['uefi_fd']['base']:08X} "
        f"size=0x{cfg['uefi_fd']['size']:X} blocks={blocks} matches MemoryMapLib UEFI_FD"
    )
    print(
        f"PASS [boot_shim] requires_kernel_header={cfg['boot_shim']['requires_kernel_header']}"
    )
    print(
        f"PASS [boot_image_kernel] "
        f"kernel_compression={cfg['boot_image_kernel']['kernel_compression']} "
        f"append_dtb={cfg['boot_image_kernel']['append_dtb']}"
    )
    print(f"PASS [boot_image] header_version={cfg['boot_image']['header_version']}")
    print("PASS firmware.yml installs uefi-overlay/Resources/Configs/fairlady.toml")

    if args.uefi_root:
        uefi = args.uefi_root.resolve()
        installed_cfg = uefi / "Resources/Configs/fairlady.toml"
        assert installed_cfg.is_file(), f"missing {installed_cfg}"
        assert installed_cfg.read_bytes() == cfg_path.read_bytes()
        assert (uefi / "Platforms/OnePlus/fairladyPkg/fairlady.dsc").is_file()
        print("PASS Mu-Silicium checkout has the installed fairlady config and DSC")

    if args.upstream:
        sys.path.insert(0, str(args.upstream.resolve() / "scripts"))
        from unixnu.firmware import uefi_config

        with tempfile.TemporaryDirectory() as tmp:
            uefi = Path(tmp)
            shutil.copytree(repo / "uefi-overlay/Resources", uefi / "Resources")
            ctx = types.SimpleNamespace(board=board)
            fw, loaded = uefi_config(ctx, uefi)
            assert loaded == cfg
            assert fw["config"] == "fairlady"
            assert (
                loaded["uefi_fd"]["base"] == 0xC6900000
                and loaded["uefi_fd"]["size"] == 0x300000
            )
        print("PASS UniXNU firmware.uefi_config() loaded Resources/Configs/fairlady.toml")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())