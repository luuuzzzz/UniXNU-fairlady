#!/usr/bin/env bash
# Build the fairlady SM8850 source-only XNU kernel and v12 payload on any Mac.
#
# This is the manual, non-GitHub-Actions equivalent of .github/workflows/xnu.yml.
# Same steps and same gates: fetch-fairlady-binaries.py --verify is never skipped.
# It uses public GitHub repositories only - no GitHub account, fork, push or
# Actions minutes are needed. It never edits the vendor PE32 files, never writes
# UFS and never substitutes an Android kernel or a placeholder kernel.
#
# Layout (matches the workflow's $GITHUB_WORKSPACE):
#   <parent>/device   this fairlady device repository (this script lives in tools/)
#   <parent>/uefi     Mu-Silicium checkout (cloned on first run, submodules recursive)
#
# Usage:
#   bash tools/build-fairlady-xnu-macos.sh [--device DIR] [--uefi DIR] [--jobs N]
#                                          [--skip-v12] [--force-seed]
#
# Environment:
#   JOBS=3             parallel jobs passed to ./unixnu build (default 3)
#   GITHUB_TOKEN=...   optional; only used by prepare-xnu-source.py for GitHub API
#                      rate limits (3 anonymous calls are normally enough)
#   FORCE_SEED=1       re-seed uefi/Binaries/fairlady from infiniti even if present
#   DIST_DIR=...       artifact output directory (default out/fairlady/local-artifact)
#   MIN_FREE_GIB=12    abort below this much free disk (estimate 15-25 GiB needed)
#
# Requirements (checked below; see docs/fairlady-xnu-macos-build.md):
#   macOS with full Xcode (xcodebuild + iPhoneOS SDK, iOS 17.0 deployment target;
#   the workflow runs on macos-15 / Xcode 16.x), Homebrew, Python >= 3.11
#   (3.12 in the workflow), cmake ninja unifdef llvm mtools, and network access
#   to github.com and api.github.com.
#
# Outputs (kept in DIST_DIR):
#   kernel/kernel.macho   kernel/kernel.json
#   payload/payload.img   payload/payload.json   payload/stage/...
#   logs/*.log            unixnu.lock
#   Mu-fairlady-payload-v12.img + v12-manifest.json (unless --skip-v12)
set -euo pipefail

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
DEVICE_DIR=${DEVICE_DIR:-$(cd "$SCRIPT_DIR/.." && pwd)}
JOBS=${JOBS:-3}
FORCE_SEED=${FORCE_SEED:-0}
MIN_FREE_GIB=${MIN_FREE_GIB:-12}
SKIP_V12=0
DIST_DIR=${DIST_DIR:-}
UEFI_DIR=${UEFI_DIR:-}

usage() {
  sed -n '2,/^set -euo pipefail$/p' "$0" | sed -e '$d' -e 's/^# \{0,1\}//'
}

die() { echo "ERROR: $*" >&2; exit 1; }
say() { echo; echo "=== $* ==="; }

while [ $# -gt 0 ]; do
  case "$1" in
    --device)
      [ $# -ge 2 ] || die "--device needs a directory"
      DEVICE_DIR=$2; shift 2 ;;
    --uefi)
      [ $# -ge 2 ] || die "--uefi needs a directory"
      UEFI_DIR=$2; shift 2 ;;
    --jobs)
      [ $# -ge 2 ] || die "--jobs needs a number"
      JOBS=$2; shift 2 ;;
    --skip-v12) SKIP_V12=1; shift ;;
    --force-seed) FORCE_SEED=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) die "unknown argument: $1 (try --help)" ;;
  esac
done

# ---------------------------------------------------------------------------
# 0. Host checks: macOS, Python >= 3.11, full Xcode + SDKs, free disk
# ---------------------------------------------------------------------------
[ "$(uname -s)" = "Darwin" ] || die "this script builds XNU and must run on macOS: the kernel step needs full Xcode, xcodebuild, xcrun and the iPhoneOS SDK (Linux cannot cross-compile it). See docs/fairlady-xnu-macos-build.md."
[ -d "$DEVICE_DIR" ] && [ -f "$DEVICE_DIR/board.toml" ] || die "$DEVICE_DIR is not a fairlady device repository (board.toml missing)"
DEVICE_DIR=$(cd "$DEVICE_DIR" && pwd)
if [ -z "$UEFI_DIR" ]; then
  UEFI_DIR="$(dirname "$DEVICE_DIR")/uefi"
fi
mkdir -p "$(dirname "$UEFI_DIR")"
UEFI_DIR="$(cd "$(dirname "$UEFI_DIR")" && pwd)/$(basename "$UEFI_DIR")"
DIST_DIR=${DIST_DIR:-$DEVICE_DIR/out/fairlady/local-artifact}
cd "$DEVICE_DIR"
echo "device: $DEVICE_DIR"
echo "uefi:   $UEFI_DIR"
echo "dist:   $DIST_DIR"

say "0. Python >= 3.11"
PYTHON=""
for cand in "${PYTHON:-}" python3.13 python3.12 python3.11 python3; do
  [ -n "$cand" ] || continue
  if command -v "$cand" >/dev/null 2>&1 && "$cand" -c 'import sys, tomllib; sys.exit(0 if sys.version_info >= (3, 11) else 1)' >/dev/null 2>&1; then
    PYTHON=$(command -v "$cand")
    break
  fi
done
[ -n "$PYTHON" ] || die "Python >= 3.11 with tomllib is required (the workflow uses 3.12). Install it, e.g.: brew install python@3.12"
echo "python: $PYTHON ($("$PYTHON" -c 'import sys; print("%d.%d.%d" % sys.version_info[:3])'))"
# Make ./unixnu's `#!/usr/bin/env python3` resolve to the interpreter selected above.
PYSHIM=$(mktemp -d "${TMPDIR:-/tmp}/fairlady-pyshim.XXXXXX")
ln -sf "$PYTHON" "$PYSHIM/python3"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/fairlady-build.XXXXXX")
trap 'rm -rf "$PYSHIM" "$TMP"' EXIT
export PATH="$PYSHIM:$PATH"

"$PYTHON" - "$DEVICE_DIR/board.toml" <<'PY'
import sys
import tomllib
board = tomllib.load(open(sys.argv[1], "rb"))
if board.get("kernel", {}).get("source_only") is not True:
    sys.exit("board.toml [kernel] source_only must be true: without it ./unixnu build ends in kernel.prelink() and fails with 'board.toml has no [kernel.prelink]'")
print("board.toml: [kernel] source_only = true OK")
PY

say "0. Full Xcode and SDKs"
command -v xcodebuild >/dev/null 2>&1 || die "xcodebuild not found: install full Xcode from the App Store or developer.apple.com, then run: sudo xcode-select -s /Applications/Xcode.app/Contents/Developer"
XCODE_DIR=$(xcode-select -p)
echo "xcode-select -p: $XCODE_DIR"
case "$XCODE_DIR" in
  *CommandLineTools*)
    die "xcode-select points to CommandLineTools; the kernel build needs full Xcode. Run: sudo xcode-select -s /Applications/Xcode.app/Contents/Developer" ;;
esac
xcodebuild -version || die "xcodebuild -version failed: launch Xcode once to accept its license, or select full Xcode with xcode-select"
xcrun --sdk iphoneos --show-sdk-path || die "xcrun --sdk iphoneos --show-sdk-path failed: this Xcode has no iPhoneOS SDK"
xcrun --sdk macosx --show-sdk-path || die "xcrun --sdk macosx --show-sdk-path failed: this Xcode has no macOS SDK (needed by prepare-storage-headers.py)"
echo "iPhoneOS SDK version: $(xcrun --sdk iphoneos --show-sdk-version)"

AVAIL_KB=$(df -kP "$DEVICE_DIR" | awk 'NR==2 {print $4}')
AVAIL_GIB=$((AVAIL_KB / 1024 / 1024))
echo "free disk at $DEVICE_DIR: ${AVAIL_GIB} GiB"
[ "$AVAIL_GIB" -ge "$MIN_FREE_GIB" ] || die "only ${AVAIL_GIB} GiB free; at least ${MIN_FREE_GIB} GiB is required (estimate 15-25 GiB for a from-scratch build). Free space or lower MIN_FREE_GIB at your own risk."
[ "$AVAIL_GIB" -ge 25 ] || echo "WARNING: ${AVAIL_GIB} GiB free is below the 15-25 GiB from-scratch estimate; the disk may fill up."

# ---------------------------------------------------------------------------
# 1. Mu-Silicium checkout (workflow: "Check out the firmware framework")
# ---------------------------------------------------------------------------
say "1. Mu-Silicium checkout ($UEFI_DIR)"
if [ -d "$UEFI_DIR/.git" ]; then
  echo "reusing existing checkout; updating submodules"
  git -C "$UEFI_DIR" submodule update --init --recursive
else
  if [ -e "$UEFI_DIR" ] && [ -n "$(ls -A "$UEFI_DIR" 2>/dev/null || true)" ]; then
    die "$UEFI_DIR exists but is not a git checkout; move it away or pass --uefi DIR"
  fi
  git clone --recurse-submodules https://github.com/Project-Silicium/Mu-Silicium.git "$UEFI_DIR"
fi
for required in Binaries Mu_Basecore Silicium-ACPI Common/Mu Common/Mu_OEM_Sample Silicon/Silicium/OpensslPkg/Library/OpensslLib/openssl; do
  [ -d "$UEFI_DIR/$required" ] && [ -n "$(ls -A "$UEFI_DIR/$required" 2>/dev/null || true)" ] \
    || die "Mu-Silicium submodule missing or empty: $required (run: git -C \"$UEFI_DIR\" submodule update --init --recursive)"
done

# ---------------------------------------------------------------------------
# 2. Drop the fairlady platform package into the firmware tree (overlay)
# ---------------------------------------------------------------------------
say "2. Install uefi-overlay into $UEFI_DIR"
mkdir -p "$UEFI_DIR/Platforms/OnePlus" "$UEFI_DIR/Resources/Configs" "$UEFI_DIR/Resources/DTBs" \
  "$UEFI_DIR/Silicon/Qualcomm/QcomPkg/Library/PlatformPeiLib" "$UEFI_DIR/BootShim"
rm -rf "$UEFI_DIR/Platforms/OnePlus/fairladyPkg"
cp -R "$DEVICE_DIR/uefi-overlay/Platforms/OnePlus/fairladyPkg" "$UEFI_DIR/Platforms/OnePlus/"
cp "$DEVICE_DIR/uefi-overlay/Resources/Configs/fairlady.toml" "$UEFI_DIR/Resources/Configs/fairlady.toml"
cp "$DEVICE_DIR/uefi-overlay/Platforms/OnePlus/fairladyPkg/FdtBlob/kaanapali-oneplus-fairlady.dtb" "$UEFI_DIR/Resources/DTBs/fairlady.dtb"
cp "$DEVICE_DIR/uefi-overlay/Silicon/Qualcomm/QcomPkg/Library/PlatformPeiLib/XblProtocols.c" "$UEFI_DIR/Silicon/Qualcomm/QcomPkg/Library/PlatformPeiLib/XblProtocols.c"
cp "$DEVICE_DIR/uefi-overlay/BootShim/BootShim.S" "$UEFI_DIR/BootShim/BootShim.S"
echo "overlay installed"

# ---------------------------------------------------------------------------
# 3. Stage the SM8850 vendor drivers (Binaries/fairlady seeded from infiniti)
# ---------------------------------------------------------------------------
say "3. Seed SM8850 vendor drivers (--seed-from infiniti --proxy \"\")"
if [ -d "$UEFI_DIR/Binaries/fairlady" ] && [ -n "$(ls -A "$UEFI_DIR/Binaries/fairlady" 2>/dev/null || true)" ] && [ "$FORCE_SEED" != "1" ]; then
  echo "Binaries/fairlady already populated; skipping seed (use --force-seed to replace)"
else
  seed_args=(--uefi "$UEFI_DIR" --seed-from infiniti --proxy "")
  if [ "$FORCE_SEED" = "1" ]; then
    seed_args+=(--force)
  fi
  "$PYTHON" scripts/fetch-fairlady-binaries.py "${seed_args[@]}"
fi

# ---------------------------------------------------------------------------
# 4. Prepare the isolated UniXNU source and run the board gates
# ---------------------------------------------------------------------------
say "4. Board gates (test-upstream, rootfs mockfs config, --prepare, --verify, test-adt x2, console)"
"$PYTHON" scripts/test-upstream.py
"$PYTHON" - "$DEVICE_DIR" <<'PY'
import sys
import tomllib
from pathlib import Path
device = Path(sys.argv[1])
defconfig = (device / 'configs/fairlady_defconfig').read_text(encoding='utf-8')
board = tomllib.loads((device / 'board.toml').read_text(encoding='utf-8'))
archives = board['kernel'].get('archives', [])
assert 'CONFIG_XNU_SOURCE_MOCKFS=y' in defconfig.splitlines(), \
    'source-only root filesystem requires CONFIG_XNU_SOURCE_MOCKFS=y'
assert 'build-mockfs-fixture.py' in archives, \
    'board.toml [kernel].archives lacks build-mockfs-fixture.py'
print('rootfs: source-only mockfs config and archive builder present')
PY
TREE=$(./unixnu --prepare)
export UNIXNU_TREE="$TREE"
echo "UNIXNU_TREE=$TREE"
"$PYTHON" - "$TREE" <<'PY'
import sys
from pathlib import Path
tree = Path(sys.argv[1])
patch = tree / 'patches/xnu/zzzzzz-fairlady-amfi-null-guard.patch'
assert patch.is_file(), f'missing AMFI guard patch: {patch}'
text = patch.read_text(encoding='utf-8')
assert 'if (amfi == NULL)' in text, 'AMFI guard patch lacks amfi NULL check'
assert 'CODE SIGNING: AMFI bridge absent, skipping entitlement acceleration' in text, \
    'AMFI guard patch lacks diagnostic marker'
trace = tree / 'patches/xnu/zzzzzzz-fairlady-userland-return-trace.patch'
assert trace.is_file(), f'missing v17 userland-return trace patch: {trace}'
trace_text = trace.read_text(encoding='utf-8')
for needle in ('v17 load_init_program returned', 'v17 ast_taken_user return_to_user',
               'v17 thread_exception_return enter'):
    assert needle in trace_text, f'v17 trace patch lacks marker: {needle}'
print('amfi: source-only NULL guard and v17 return trace patches present')
PY
"$PYTHON" scripts/fetch-fairlady-binaries.py --verify --uefi "$UEFI_DIR"
"$PYTHON" scripts/test-adt.py
"$PYTHON" "$TREE/drivers/DarwinBoot/Test/test-adt.py"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$TREE/drivers/DarwinBoot/DarwinBootPkg/Driver" \
  drivers/BootProgress/Test/console.c -o "$TMP/boot-progress-test"
ASAN_OPTIONS=detect_leaks=0 "$TMP/boot-progress-test"

# ---------------------------------------------------------------------------
# 5. Install host tools and check the SDK (workflow step of the same name)
# ---------------------------------------------------------------------------
say "5. Host tools and SDK check"
command -v brew >/dev/null 2>&1 || die "Homebrew not found: install it from https://brew.sh"
brew install cmake ninja unifdef llvm mtools
BREW_PREFIX=$(brew --prefix)
for d in "$BREW_PREFIX/opt/llvm/bin" "$BREW_PREFIX/opt/lld/bin" "$BREW_PREFIX/bin"; do
  if [ -d "$d" ]; then
    PATH="$d:$PATH"
  fi
done
export PATH
for t in git make clang cmake ninja unifdef; do
  command -v "$t" >/dev/null 2>&1 || die "required host tool missing after brew install: $t"
done
xcodebuild -version
xcrun --sdk iphoneos --show-sdk-path
df -h "$DEVICE_DIR"

# ---------------------------------------------------------------------------
# 6. Fetch the kernel sources
# ---------------------------------------------------------------------------
say "6. Fetch the kernel sources"
mkdir -p out/fairlady/logs
./unixnu defconfig fairlady_defconfig
./unixnu fetch xnu libplatform libdispatch AvailabilityVersions libpthread corecrypto-2023 IOStorageFamily \
  2>&1 | tee out/fairlady/logs/actions-fetch.log
cp unixnu.lock out/fairlady/unixnu.lock

# ---------------------------------------------------------------------------
# 7. Build XNU and the FAT payload
# ---------------------------------------------------------------------------
say "7. Build XNU and the FAT payload (./unixnu build kernel payload -j $JOBS)"
if ! ./unixnu build kernel payload -j "$JOBS" 2>&1 | tee out/fairlady/logs/actions-build.log; then
  die "build failed; keep out/fairlady/logs/actions-build.log, kernel*.log and archive-*.log (do not bypass --verify)"
fi
[ -f out/fairlady/kernel/kernel.macho ] || die "build finished without out/fairlady/kernel/kernel.macho"
[ -f out/fairlady/payload/payload.img ] || die "build finished without out/fairlady/payload/payload.img"
for f in out/fairlady/kernel/kernel.macho out/fairlady/payload/payload.img; do
  echo "$(shasum -a 256 "$f" | awk '{print $1}')  $(stat -f%z "$f") bytes  $f"
done
LC_ALL=C grep -a -q 'CODE SIGNING: AMFI bridge absent, skipping entitlement acceleration' out/fairlady/kernel/kernel.macho || \
  die "kernel.macho lacks the source-only AMFI NULL guard marker"
for marker in 'v17 load_init_program returned' 'v17 ast_taken_user return_to_user' \
  'v17 thread_exception_return enter' 'v17 proc_exit observed' 'v17 EL0 breakpoint (BRK)'; do
  LC_ALL=C grep -a -q "$marker" out/fairlady/kernel/kernel.macho || \
    die "kernel.macho lacks v17 userland-return/exit marker: $marker"
done

# ---------------------------------------------------------------------------
# 8. Check the native panic argument path
# ---------------------------------------------------------------------------
say "8. Check the native panic argument path"
"$PYTHON" drivers/BootProgress/Test/panic-entry.py out/fairlady/tree/.cache/xnu-work \
  --font "$TREE/drivers/DarwinBoot/DarwinBootPkg/Driver"
"$PYTHON" tools/build-fairlady-observable-fixture.py \
  --output "$PWD/out/fairlady/mockfs-fixture"
ls -l out/fairlady/mockfs-fixture
LC_ALL=C grep -a -q 'V17-EL0-EXIT-22' out/fairlady/mockfs-fixture/launchd.macho || \
  die "v17 launchd.macho lacks the V17-EL0-EXIT-22 marker"
if LC_ALL=C grep -a -q '/dev/console' out/fairlady/mockfs-fixture/launchd.macho; then
  die "v17 launchd.macho must not reference /dev/console"
fi
"$PYTHON" - <<'PY'
import hashlib, json, struct
from pathlib import Path
fixture = Path('out/fairlady/mockfs-fixture')
image = (fixture / 'launchd.macho').read_bytes()
meta = json.loads((fixture / 'trustcache.json').read_text())
fixture_meta = json.loads((fixture / 'fixture.json').read_text())
assert meta['process_sha256'] == hashlib.sha256(image).hexdigest() == fixture_meta['process_sha256']
assert meta['observable_marker'] == 'V17-EL0-EXIT-22' and meta['expected_exit_status'] == 22
assert fixture_meta['kind'] == 'v17-raw-exit22-mockfs-el0-fixture'
assert fixture_meta['libc_dependencies'] is False and fixture_meta['console_dependencies'] is False
magic, _cpu, _sub, _type, ncmds = struct.unpack_from('<IiiII', image, 0)
assert magic == 0xfeedfacf
off, pc, text_vmaddr, text_file_off = 32, None, None, None
for _ in range(ncmds):
    cmd, size = struct.unpack_from('<II', image, off)
    if cmd == 0x5:
        pc = struct.unpack_from('<34Q', image, off + 16)[32]
    elif cmd == 0x19:
        segname = image[off + 8:off + 24].split(b'\0', 1)[0]
        vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<QQQQ', image, off + 24)
        if segname == b'__TEXT':
            text_vmaddr, text_file_off = vmaddr, fileoff
    off += size
entry_off = text_file_off + (pc - text_vmaddr)
entry_bytes = image[entry_off:entry_off + 16]
assert entry_bytes == bytes.fromhex('c00280d2300080d2011000d4e00220d4'), entry_bytes.hex()
print(f'v17 fixture: raw exit(22) entry {pc:#x} bytes {entry_bytes.hex()} and trustcache process hash verified')
PY

# ---------------------------------------------------------------------------
# 9. Collect the local equivalent of the fairlady-xnu-<run> artifact
# ---------------------------------------------------------------------------
say "9. Collect local artifact ($DIST_DIR)"
rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR/kernel" "$DIST_DIR/payload" "$DIST_DIR/logs" "$DIST_DIR/mockfs-fixture"
cp -R out/fairlady/kernel/. "$DIST_DIR/kernel/"
cp -R out/fairlady/payload/. "$DIST_DIR/payload/"
cp -R out/fairlady/logs/. "$DIST_DIR/logs/"
cp -R out/fairlady/mockfs-fixture/. "$DIST_DIR/mockfs-fixture/"
cp out/fairlady/unixnu.lock "$DIST_DIR/unixnu.lock"

# ---------------------------------------------------------------------------
# 10. Pack Mu-fairlady-payload-v12.img (stand-in for the old artifact download)
# ---------------------------------------------------------------------------
if [ "$SKIP_V12" = "0" ]; then
  say "10. Pack Mu-fairlady-payload-v12.img"
  "$PYTHON" tools/build-fairlady-payload.py \
    --kernel out/fairlady/kernel/kernel.macho \
    --output "$DIST_DIR/Mu-fairlady-payload-v12.img" \
    --manifest "$DIST_DIR/v12-manifest.json"
  [ -f "$DIST_DIR/Mu-fairlady-payload-v12.img" ] || die "v12 payload image was not produced"
  echo "$(shasum -a 256 "$DIST_DIR/Mu-fairlady-payload-v12.img" | awk '{print $1}')  $(stat -f%z "$DIST_DIR/Mu-fairlady-payload-v12.img") bytes  $DIST_DIR/Mu-fairlady-payload-v12.img"
else
  echo "skipping Mu-fairlady-payload-v12.img (--skip-v12)"
fi

say "Done"
echo "kernel:  $DIST_DIR/kernel/kernel.macho"
echo "payload: $DIST_DIR/payload/payload.img"
echo "logs:    $DIST_DIR/logs/"
if [ "$SKIP_V12" = "0" ]; then
  echo "v12:     $DIST_DIR/Mu-fairlady-payload-v12.img ($DIST_DIR/v12-manifest.json)"
fi
echo "Next: boot -> stage -> oem ramdisk on the 15T and fill the v12 record template in porting.toml"