#!/usr/bin/env python3
"""Read-only live GPT / partition / capacity audit over adb.

STRICT NO-WRITE GUARANTEE: this script never invokes fastboot and only sends adb
read commands (getprop, cat, ls, readlink, df, blockdev --getsize64, dd/cat read).
It does not run flash/erase/format/set_active/remount/mount or shell redirection
to a device path. Output goes to the host JSON report only.

Run on the host with the phone in Android (Flyme 12.7) and USB debugging online:
    python tools/read_live_gpt_readonly.py --adb C:\\Android\\adb.exe \
        --out v19/live-gpt-readonly.json
"""
from __future__ import annotations

import argparse
import base64
import datetime as dt
import json
import struct
import subprocess
import uuid
import zlib
from pathlib import Path

READ_ONLY_SHELL = [
    ("model", ["shell", "getprop", "ro.product.model"]),
    ("build_display", ["shell", "getprop", "ro.build.display.id"]),
    ("build_release", ["shell", "getprop", "ro.build.version.release"]),
    ("slot_suffix", ["shell", "getprop", "ro.boot.slot_suffix"]),
    ("slot", ["shell", "getprop", "ro.boot.slot"]),
    ("proc_partitions", ["shell", "cat", "/proc/partitions"]),
    ("block_by_name", ["shell", "ls -l /dev/block/by-name"]),
    ("userdata_link", ["shell", "readlink -f /dev/block/by-name/userdata"]),
    ("sys_block", ["shell", "ls /sys/block"]),
    ("df_data", ["shell", "df -k /data"]),
    ("lsblk", ["shell", "lsblk -b -o NAME,SIZE,TYPE,FSTYPE,PARTN,START /dev/block/sda /dev/block/sdb /dev/block/sdc /dev/block/sdd /dev/block/sde 2>/dev/null"]),
]


def run_cmd(cmd, timeout=20, binary=False):
    try:
        p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=timeout, check=False)
        out = p.stdout if binary else p.stdout.decode("utf-8", errors="replace").strip()
        err = p.stderr.decode("utf-8", errors="replace").strip()
        return {"cmd": cmd, "exit": p.returncode, "output": out if binary else out, "stderr": err}
    except FileNotFoundError:
        return {"cmd": cmd, "exit": -2, "output": None, "stderr": "adb executable not found"}
    except subprocess.TimeoutExpired:
        return {"cmd": cmd, "exit": -3, "output": None, "stderr": "timeout"}


def adb_cmd(adb, serial, args):
    base = [adb] + (["-s", serial] if serial else [])
    return base + args


def guid_from_le(raw: bytes) -> str:
    return str(uuid.UUID(bytes_le=raw))


def parse_gpt(blob: bytes):
    if len(blob) < 1024:
        return {"error": f"short GPT blob ({len(blob)} bytes)", "entries": []}
    if blob[512:520] != b"EFI PART":
        return {"error": "EFI PART signature not at byte 512", "entries": []}
    hdr_size = struct.unpack_from("<I", blob, 512 + 12)[0]
    hdr_crc = struct.unpack_from("<I", blob, 512 + 16)[0]
    hdr = bytearray(blob[512:512 + min(hdr_size, 512)])
    hdr[16:20] = b"\0\0\0\0"
    crc_ok = (zlib.crc32(hdr) & 0xFFFFFFFF) == hdr_crc
    first_lba, last_lba = struct.unpack_from("<QQ", blob, 512 + 40)
    disk_guid = guid_from_le(blob[512 + 56:512 + 72])
    entry_lba, num_entries, entry_size, entries_crc = struct.unpack_from("<QIII", blob, 512 + 72)
    entries_off = entry_lba * 512
    entries_raw = blob[entries_off:entries_off + num_entries * entry_size] if entries_off else b""
    entries_crc_ok = None
    if len(entries_raw) == num_entries * entry_size:
        entries_crc_ok = (zlib.crc32(entries_raw) & 0xFFFFFFFF) == entries_crc
    entries = []
    for i in range(num_entries):
        off = i * entry_size
        e = entries_raw[off:off + entry_size]
        if len(e) < 128:
            break
        type_guid = e[0:16]
        if type_guid == b"\0" * 16:
            continue
        first, last, attrs = struct.unpack_from("<QQQ", e, 32)
        name = e[56:128].decode("utf-16le", errors="replace").split("\x00", 1)[0]
        entries.append({
            "index": i,
            "name": name,
            "type_guid": guid_from_le(type_guid),
            "unique_guid": guid_from_le(e[16:32]),
            "first_lba": first,
            "last_lba": last,
            "sectors": last - first + 1,
            "bytes": (last - first + 1) * 512,
            "attributes": f"0x{attrs:016x}",
        })
    return {
        "header_crc_ok": crc_ok,
        "entries_crc_ok": entries_crc_ok,
        "disk_guid": disk_guid,
        "first_usable_lba": first_lba,
        "last_usable_lba": last_lba,
        "entry_lba": entry_lba,
        "num_entries": num_entries,
        "entry_size": entry_size,
        "entries": entries,
    }


def try_read_gpt(adb, serial, device):
    """Try read-only primary GPT sectors through shell dd or su -c dd; no writes."""
    attempts = []
    commands = [
        ("shell_dd", ["exec-out", "sh", "-c", f"dd if={device} bs=512 count=34 2>/dev/null"]),
        ("shell_su_dd", ["exec-out", "su", "-c", f"dd if={device} bs=512 count=34 2>/dev/null"]),
        ("shell_cat", ["exec-out", "sh", "-c", f"dd if={device} bs=512 count=34 2>/dev/null || true"]),
    ]
    for name, args in commands:
        r = run_cmd(adb_cmd(adb, serial, args), timeout=25, binary=True)
        blob = r["output"] if isinstance(r["output"], (bytes, bytearray)) else b""
        attempts.append({"method": name, "exit": r["exit"], "bytes": len(blob),
                         "stderr": r["stderr"][:300]})
        if len(blob) >= 1024 and blob[512:520] == b"EFI PART":
            parsed = parse_gpt(blob)
            return {"source_device": device, "method": name, "attempts": attempts, **parsed}, bytes(blob)
    return {"source_device": device, "attempts": attempts, "error": "GPT read unavailable/permission denied", "entries": []}, None


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--adb", default="adb", help="path to adb executable")
    ap.add_argument("--serial", default=None, help="adb serial; optional if exactly one device")
    ap.add_argument("--out", type=Path, default=Path("v19/live-gpt-readonly.json"))
    ap.add_argument("--raw-gpt", type=Path, default=None, help="optional host path to save primary GPT sectors read from device")
    ap.add_argument("--device", default=None, help="block device to read GPT from (default: resolved userdata link, else /dev/block/sda)")
    args = ap.parse_args()

    report = {
        "tool": "read_live_gpt_readonly.py",
        "generated_at_utc": dt.datetime.now(dt.timezone.utc).isoformat(),
        "read_only": True,
        "adb": args.adb,
        "serial": args.serial,
        "device_state": None,
        "read_commands": {},
        "gpt": {"entries": []},
        "userdata": {},
        "capacity": {},
        "limitations": [],
    }
    dev = run_cmd([args.adb, "devices", "-l"], timeout=15)
    report["adb_devices"] = dev
    if dev["exit"] != 0 or not isinstance(dev["output"], str):
        report["limitations"].append("adb devices failed or adb not found")
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(report, ensure_ascii=False, indent=2)); return
    lines = [ln for ln in dev["output"].splitlines()[1:] if "\tdevice" in ln or " device " in ln]
    serial = args.serial
    if serial is None and len(lines) == 1:
        serial = lines[0].split()[0]
    if serial is None:
        report["limitations"].append("no single online adb device; pass --serial or connect device")
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(report, ensure_ascii=False, indent=2)); return
    report["serial"] = serial
    report["device_state"] = "adb"

    for name, cmd_args in READ_ONLY_SHELL:
        r = run_cmd(adb_cmd(args.adb, serial, cmd_args), timeout=20)
        report["read_commands"][name] = {"exit": r["exit"], "output": r["output"], "stderr": r["stderr"][:300]}

    # Resolve candidate block device only from readlink output, never guessed from sheng values.
    link = report["read_commands"].get("userdata_link", {}).get("output") or ""
    device = args.device or (link.strip() if link.strip().startswith("/dev/block/") else "/dev/block/sda")
    report["gpt"], raw = try_read_gpt(args.adb, serial, device)
    if raw is not None and args.raw_gpt is not None:
        args.raw_gpt.parent.mkdir(parents=True, exist_ok=True)
        args.raw_gpt.write_bytes(raw)
        report["raw_gpt_host_copy"] = str(args.raw_gpt)

    # Map GPT names to by-name entries and userdata details when available.
    by_name = report["read_commands"].get("block_by_name", {}).get("output") or ""
    entries = report["gpt"].get("entries", [])
    report["gpt"].get("entries", [])
    for e in entries:
        for ln in by_name.splitlines():
            if ln.strip().endswith("/" + e["name"]):
                e["by_name_link"] = ln.split()[0]
                break
        if e["name"] in ("userdata", "dtbo", "boot", "init_boot", "super"):
            e["role_note"] = {
                "userdata": "potential darwin_var/data target; do not write before backup + confirmation",
                "boot": "read-only inventory", "init_boot": "read-only inventory",
                "super": "read-only inventory", "dtbo": "read-only inventory",
            }[e["name"]]
    user = next((e for e in entries if e["name"] == "userdata"), None)
    report["userdata"] = {
        "gpt_entry": user,
        "resolved_block_symlink": link.strip() or None,
        "note": "real GPT LBA/UUID must come from this live read; never use sheng placeholder values",
    }
    # Capacity: sysfs sector count and blockdev read-only queries.
    caps = {}
    for candidate in ("sda", "sdb", "sdc", "sdd", "sde"):
        r = run_cmd(adb_cmd(args.adb, serial, ["shell", "cat", f"/sys/block/{candidate}/size"]), timeout=10)
        if r["exit"] == 0 and (r["output"] or "").strip().isdigit():
            sectors = int(r["output"].strip())
            caps[candidate] = {"sectors_512": sectors, "bytes": sectors * 512, "GiB": round(sectors * 512 / 2**30, 3)}
    for candidate in (device, "/dev/block/sda"):
        r = run_cmd(adb_cmd(args.adb, serial, ["shell", f"blockdev --getsize64 {candidate} 2>/dev/null"]), timeout=10)
        if r["exit"] == 0 and (r["output"] or "").strip().isdigit():
            caps[f"blockdev:{candidate}"] = {"bytes": int(r["output"].strip())}
    report["capacity"] = {
        "sysfs_disks": caps,
        "df_data": report["read_commands"].get("df_data", {}).get("output"),
        "memory_note": "run `adb shell cat /proc/meminfo` separately if needed; not a GPT source",
    }
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({"out": str(args.out), "serial": serial, "gpt_error": report["gpt"].get("error"),
                      "gpt_entries": len(entries), "userdata": user,
                      "slot_suffix": report["read_commands"].get("slot_suffix", {}).get("output")},
                     ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()