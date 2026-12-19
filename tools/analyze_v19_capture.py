#!/usr/bin/env python3
"""Analyze a v19 real-device capture directory (logs + optional BMP screenshots).

Read-only: reads local files only, never runs adb/fastboot and never writes to a device.
The analyzer reports facts found in files; it never infers that a device booted
unless evidence lines/files exist. A user photo of the physical screen remains the
primary evidence for XNU framebuffer panic/BootProgress text because `oem screenshot`
captures the UEFI GOP output buffer, not a guaranteed XNU scanout sample.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import struct
from pathlib import Path

PANIC_RE = re.compile(r"(XNU PANIC|kernel panic|panic entry reached|initproc failed to start|"
                      r"mountroot|Failed to mount root|No mountable root|HALTED)", re.I)
REGISTER_RE = re.compile(r"^\s*(caller|MPIDR|last stage|root;|root seq|root value|root stage|"
                         r"SP |FP |DAIF|options|SCTLR_EL1|TCR_EL1|TTBR1_EL1|ESR|FAR|ELR|"
                         r"PANIC HANDLER STATE)", re.I)
BOOT_RE = re.compile(r"(DARWINBOOT|fairlady:|XNU|Apple|boot_logo|BootProgress|GopFramebuffer|"
                     r"AA616|vc_fairlady_boot_logo|boot_progress|amfi|kernel)", re.I)


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def read_text(path: Path) -> str:
    return path.read_bytes().decode("utf-8", errors="replace")


def t_key(path: Path):
    m = re.search(r"_(\d+)p(\d+)s\.", path.name)
    return (float(f"{m.group(1)}.{m.group(2)}") if m else 1e9, path.name)


def bmp_stats(path: Path):
    """Return dimensions and brightness fractions. Uses stdlib only (24/32-bit uncompressed BMP)."""
    data = path.read_bytes()
    if len(data) < 54 or data[:2] != b"BM":
        return {"error": "not a BMP file"}
    pixel_off = struct.unpack_from("<I", data, 10)[0]
    dib = struct.unpack_from("<I", data, 14)[0]
    if dib < 40:
        return {"error": f"unsupported DIB header {dib}"}
    width, height = struct.unpack_from("<ii", data, 18)
    bpp, compression = struct.unpack_from("<HH", data, 28)
    stats = {"width": abs(width), "height": abs(height), "bpp": bpp,
             "compression": compression, "bytes": len(data), "sha256": sha256(path)}
    if compression != 0 or bpp not in (24, 32):
        stats["note"] = "pixel statistics skipped (not uncompressed 24/32-bit BMP)"
        return stats
    step = max(1, (abs(width) * abs(height)) // 200000)  # bounded sampling
    row_stride = ((abs(width) * bpp + 31) // 32) * 4
    nonblack = white = total = 0
    for y in range(0, abs(height), max(1, int(step ** 0.5))):
        row = pixel_off + y * row_stride
        if row + row_stride > len(data):
            break
        for x in range(0, abs(width), max(1, int(step ** 0.5))):
            o = row + x * (bpp // 8)
            b, g, r = data[o], data[o + 1], data[o + 2]
            total += 1
            if max(r, g, b) > 24:
                nonblack += 1
            if r > 200 and g > 200 and b > 200:
                white += 1
    if total:
        stats.update(samples=total, nonblack_fraction=round(nonblack / total, 6),
                     near_white_fraction=round(white / total, 6))
    stats["note"] = ("UEFI GOP buffer snapshot (oem get_staged); cannot by itself prove "
                     "XNU scanout or Apple logo. Confirm with a physical-screen photo.")
    return stats


def analyze(directory: Path):
    logs = sorted(directory.glob("v19_oem_log_*.txt"), key=t_key)
    screens = sorted(directory.glob("v19_screen_*.bmp"), key=t_key)
    runlog = directory / "fastboot_v19.log"
    out = {
        "directory": str(directory.resolve()),
        "analyzed_at_utc": __import__("datetime").datetime.now(__import__("datetime").timezone.utc).isoformat(),
        "device_runtime_tested": False,
        "evidence_bounded": True,
        "files": {"oem_logs": len(logs), "oem_screenshots": len(screens),
                  "fastboot_log": runlog.is_file()},
        "fastboot_log_sha256": sha256(runlog) if runlog.is_file() else None,
        "oem_log_summaries": [],
        "oem_screenshot_stats": [],
        "facts": {
            "screen_log_markers": [],
            "panic_lines": [],
            "register_lines": [],
            "boot_lines": [],
        },
        "triage": "no_capture",
        "triage_reason": "no v19_oem_log_*.txt or v19_screen_*.bmp files present",
        "notes": [
            "No device operation was performed by this analyzer.",
            "oem screenshot is a UEFI GOP buffer snapshot; physical-screen photo is required for XNU BootProgress/panic confirmation.",
            "Expected for v19 without a full root: mountroot failure or early panic is not a regression if display/logo evidence is recorded.",
        ],
    }
    seen_panic = set()
    seen_reg = set()
    seen_boot = set()
    for p in logs:
        text = read_text(p)
        lines = [ln.rstrip() for ln in text.splitlines() if ln.strip()]
        last = lines[-1] if lines else ""
        panic = [ln for ln in lines if PANIC_RE.search(ln)]
        regs = [ln for ln in lines if REGISTER_RE.search(ln)]
        boot = [ln for ln in lines if BOOT_RE.search(ln)]
        out["oem_log_summaries"].append({
            "file": p.name, "bytes": p.stat().st_size, "sha256": sha256(p),
            "line_count": len(lines), "last_nonempty_line": last,
            "panic_line_count": len(panic), "register_line_count": len(regs),
            "boot_marker_count": len(boot),
        })
        for ln in panic:
            if ln not in seen_panic:
                seen_panic.add(ln); out["facts"]["panic_lines"].append(ln)
        for ln in regs:
            if ln not in seen_reg:
                seen_reg.add(ln); out["facts"]["register_lines"].append(ln)
        for ln in boot:
            if ln not in seen_boot:
                seen_boot.add(ln); out["facts"]["boot_lines"].append(ln)
            if re.search(r"boot_logo|BootProgress|GopFramebuffer|AA616|fairlady AA616", ln, re.I):
                out["facts"]["screen_log_markers"].append(ln)
    for p in screens:
        try:
            out["oem_screenshot_stats"].append({"file": p.name, **bmp_stats(p)})
        except Exception as exc:  # noqa: BLE001
            out["oem_screenshot_stats"].append({"file": p.name, "error": str(exc)})
    if logs or screens:
        if out["facts"]["panic_lines"]:
            out["triage"] = "log_contains_panic_markers"
            out["triage_reason"] = "panic marker lines found in saved oem log; cross-check physical-screen photo and registers before any runtime-tested claim"
        elif out["facts"]["screen_log_markers"]:
            out["triage"] = "log_contains_display_markers"
            out["triage_reason"] = "display/BootProgress marker string found in saved oem log; verify visible Apple logo/bar in photo"
        elif logs:
            out["triage"] = "logs_present_no_xnu_marker"
            out["triage_reason"] = "oem logs exist but contain no panic or display marker; inspect last non-empty lines and photo"
        else:
            out["triage"] = "screenshots_only"
            out["triage_reason"] = "only screenshots present; visual/photo review required"
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dir", type=Path, default=Path("v19"), help="capture directory (default: v19)")
    ap.add_argument("--json-out", type=Path, default=None, help="write JSON report to this local path")
    args = ap.parse_args()
    report = analyze(args.dir)
    text = json.dumps(report, ensure_ascii=False, indent=2)
    print(text)
    if args.json_out:
        args.json_out.write_text(text + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()