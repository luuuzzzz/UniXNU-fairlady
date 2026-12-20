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

    import json as _json
    resources_path = repo / "resources/fairlady-userland-resources.json"
    resources = _json.loads(resources_path.read_text(encoding="utf-8"))
    ipsw_pins = board.get("ipsw", {}).get("sha256", {})
    assert ipsw_pins, "board.toml [ipsw.sha256] extracted-SHA-256 pins are missing"
    for filename, pin in ipsw_pins.items():
        assert re.fullmatch(r"[0-9a-f]{64}", pin), f"ipsw.sha256[{filename}] is not a 64-char SHA-256"
    verified = 0
    for item in resources["resources"]:
        digest384 = item["manifest_digest_sha384"]
        assert re.fullmatch(r"[0-9a-f]{96}", digest384), f"{item['component']}: manifest digest is not SHA-384"
        sha256 = item.get("extracted_sha256")
        if sha256 is not None:
            assert re.fullmatch(r"[0-9a-f]{64}", sha256), f"{item['component']}: extracted_sha256 is not SHA-256"
            assert item.get("extracted_bytes", 0) > 0, f"{item['component']}: missing extracted_bytes"
        basename = item["path"].rsplit("/", 1)[-1]
        if basename in ipsw_pins:
            assert sha256 == ipsw_pins[basename], f"{item['component']}: board pin differs from resource SHA-256"
        status = item.get("status", "")
        raw384 = item.get("raw_sha384")
        if status == "verified-on-vm":
            assert sha256 is not None, f"{item['component']}: verified without SHA-256"
            assert raw384 == digest384, f"{item['component']}: raw_sha384 must equal manifest digest"
            verified += 1
        elif status == "verified-on-vm-aea-zip-crc":
            assert sha256 is not None and item.get("extracted_bytes", 0) > 0
            assert isinstance(raw384, str) and re.fullmatch(r"[0-9a-f]{96}", raw384)
            assert raw384 != digest384, f"{item['component']}: raw AEA SHA-384 must be kept distinct from manifest Digest"
            assert item.get("raw_sha384_matches_manifest") is False
            assert item.get("zip_crc32_matches") is True
            verified += 1
    assert verified == 11, f"expected all 11 verified IPSW resources, got {verified}"
    assert len(ipsw_pins) == 11, f"expected 11 board [ipsw.sha256] pins, got {len(ipsw_pins)}"
    print(f"PASS resource hashes: {verified} verified resources (9 manifest SHA-384 + 2 AEA ZIP-CRC with manifest-vs-raw scope separated); {len(ipsw_pins)} board [ipsw.sha256] pins")

    assert board["board"]["os_profile"] == "ios-26.6.2-23G90", "board not on iOS 26.6.2 target"
    assert (board["ipsw"]["version"], board["ipsw"]["build"], board["ipsw"]["product"],
            board["ipsw"]["device_class"], board["ipsw"]["chip_id"], board["ipsw"]["board_id"]) == (
        "26.6.2", "23G90", "iPhone18,3", "v57ap", 33104, 8)
    assert resources["ipsw"]["url"] == board["ipsw"]["url"]
    assert (resources["ipsw"]["version"], resources["ipsw"]["build"], resources["ipsw"]["product"]) == (
        "26.6.2", "23G90", "iPhone18,3")
    assert len(resources["resources"]) == 11
    comps = {item["component"] for item in resources["resources"]}
    assert {"KernelCache", "OS", "Cryptex1,SystemOS", "StaticTrustCache", "Cryptex1,SystemTrustCache",
            "Cryptex1,AppOS", "Cryptex1,AppTrustCache", "DeviceTree"} <= comps
    assert board["kernel"].get("source_only") is True
    assert "prelink" not in board["kernel"], "retired 21H461 [kernel.prelink] still present"
    defconfig = (repo / "configs/fairlady_defconfig").read_text(encoding="utf-8")
    assert 'CONFIG_XNU_CRYPTO_BOOTSTRAP="source"' in defconfig
    assert "CONFIG_XNU_SOURCE_MOCKFS=y" not in defconfig
    recipe = _json.loads((repo / "resources/fairlady-ios26-recipe.json").read_text(encoding="utf-8"))
    target = recipe["reference_target"]
    assert target["os"] == "iOS 26.6.2" and target["build"] == "23G90"
    assert target["product"] == "iPhone18,3" and target["xnu"] == "xnu-12377.121.6"
    assert target["darwin"] == "25.6.0"
    assert recipe["prelink"]["native_apple_kext_prelink"] is False
    assert recipe["packing_parameters"]["packed_data_ramdisk"] is None
    assert recipe["packing_parameters"]["size_mib"] is None
    assert target["rootfs"]["total_expanded"] == "21 G"
    todo = " ".join(recipe["fairlady_reuse_vs_specific"]["fairlady_specific_todo"])
    assert "UFS" in todo and "xnu-12377" in todo and "AA616" in todo and "synaptics-s3910" in todo
    workflow = (repo / ".github/workflows/xnu.yml").read_text(encoding="utf-8")
    assert "Verify reference XNU 12377.121.6 source target (fail closed)" in workflow
    verification = _json.loads((repo / "resources/fairlady-ipsw-verification.json").read_text(encoding="utf-8"))
    verified_count = len(verification["verified"])
    assert verified_count >= 8
    print(f"PASS iOS 26.6.2 23G90 target: source-only XNU 12377.121.6, 11 resource entries, "
          f"{verified_count} verified; reference packing has no packed_data_ramdisk/size_mib; "
          f"reference recipe 21G upper bound vs board measured root_required_bytes_gib={board['ios26']['root_required_bytes_gib']} "
          "requires UFS and 180MiB RAM payload is infeasible")

    v38 = _json.loads((repo / "v38/verified-root/verification.json").read_text(encoding="utf-8"))
    assert v38["schema"] == "fairlady-v38-verified-root-owner-policy/v1"
    assert [entry["name"] for entry in v38["policies"]] == ["os", "systemos", "appos"]
    assert len({entry["image_bytes"] for entry in v38["policies"]}) == 3
    assert v38["policy_bundle"]["policy_count"] == 3
    assert v38["owner_key"]["trusted_key_sha256"] == "d540675df7c6ebbe5128969bf396032b6c4a5c283d355c0ced7e847e204a3dc7"
    assert (repo / "v38/verified-root/owner-public.pem").is_file()
    assert (repo / "v38/verified-root/trusted-key.bin").is_file()
    assert not (repo / "v38/verified-root/owner-private.pem").exists(), "owner private key must stay outside the repository"
    assert v38["root_matching"]["xml_sha256"] == "47c220290784500c25f0105884a3dd435aef40926c82d454c6721a4dae72d7ad"
    assert v38["root_matching"]["xml_bytes"] == 171 and len(v38["root_matching"]["xml"].encode("utf-8")) + 1 == 171
    adt_root_uuid = board["payload"]["adt"]["root_match_volume_uuid"].upper()
    assert v38["root_matching"]["os_volume_uuid"].lower() == adt_root_uuid.lower()
    assert adt_root_uuid in v38["root_matching"]["xml"]
    assert board["payload"]["size_mib"] <= 180
    assert v38["build_contract"]["payload_max_bytes"] == 180 * 1024 * 1024
    assert board["payload"]["adt"]["packed_data_ramdisk"] is True
    assert board["payload"]["trust_cache_sha256"] == [v38["build_contract"]["trustcache"]["sha256"]]
    for required_arg in ("native-ufs-root=1", "native-ufs-diagnostics=1"):
        assert required_arg in board["payload"]["kernel_args"], f"board.toml kernel_args missing {required_arg}"
    assert "Fetch and verify owner-signed v38 VerifiedRoot policy inputs" in workflow
    assert "tools/verify-verified-root-inputs.py" in workflow
    assert "0012-fairlady-v38-nativeufsroot-verifiedroot.patch" in workflow
    assert v38["fairlady_match_path"]["adt_has_ufshc_node"] is False
    assert not any("/ufshc" in line for line in (repo / "scripts/make-fairlady-adt.py").read_text(encoding="utf-8").splitlines())
    print(
        "PASS v38 VerifiedRoot: RSA-3072 owner anchor, OS/SystemOS/AppOS policies, root-matching XML "
        f"UUID={adt_root_uuid}, NativeUfsRoot path without /ufshc, kernel_args native-ufs-root/diagnostics, "
        "payload<=180MiB, Data seed+trustcache pins")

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