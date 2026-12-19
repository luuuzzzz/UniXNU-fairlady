#!/usr/bin/env python3
"""Build v17 signed, static, minimal raw-exit(22) ARM64 EL0 fixture for fairlady mockfs.

The fixture is an own offline test program, not Apple userspace. It is linked
static with ld, marked iOS 17, ad-hoc signed with a 4 KiB CodeDirectory, and
bundled into a DarwinBoot-compatible version-2 trust-cache sidecar.

Run only on macOS with Xcode command line tools (xcrun, codesign, vtool, nm).
"""
import argparse
import hashlib
import json
import re
import struct
import subprocess
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'tools/fairlady-userland-probe.S'
MARKER = b'V17-EL0-EXIT-22\n'
EXIT_STATUS = 22
IDENTIFIER = 'org.blu-sharky.native4k-fixture'


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def macho_entry_point(path):
    data = Path(path).read_bytes()
    magic, _cpu, _sub, _filetype, ncmds = struct.unpack_from('<IiiII', data, 0)
    if magic != 0xfeedfacf:
        raise SystemExit(f'{path}: not a little-endian 64-bit Mach-O (magic {magic:#x})')
    offset = 32
    for _ in range(ncmds):
        cmd, size = struct.unpack_from('<II', data, offset)
        if cmd == 0x5:  # LC_UNIXTHREAD
            flavor, count = struct.unpack_from('<II', data, offset + 8)
            if flavor != 6 or count != 68:
                raise SystemExit(f'{path}: unexpected LC_UNIXTHREAD flavor/count {flavor}/{count}')
            regs = struct.unpack_from('<34Q', data, offset + 16)
            return regs[32]  # pc (x0..x28, fp, lr, sp, pc, cpsr)
        if cmd == 0x80000028:  # LC_MAIN
            entryoff, _stack = struct.unpack_from('<QQ', data, offset + 8)
            return entryoff
        offset += size
    raise SystemExit(f'{path}: no LC_UNIXTHREAD/LC_MAIN entry point')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=ROOT / 'build/mockfs-fixture')
    parser.add_argument('--signing-page-size', type=int, choices=(4096, 16384), default=4096)
    args = parser.parse_args()

    source_bytes = SOURCE.read_bytes()
    # The assembly source spells the marker and path as assembler string
    # literals (backslash sequences), while the linked image holds the
    # evaluated bytes including the newline and NUL terminator.
    # v17 deliberately has no write/open/console call before exit(22); the
    # entry instruction sequence itself is the observable probe contract.
    for needle in (b'mov x0, #22', b'mov x16, #1', b'svc #0x80', b'brk #0x17',
                   b'.ascii "V17-EL0-EXIT-22\\n"'):
        if needle not in source_bytes:
            raise SystemExit(f'{SOURCE}: missing expected v17 source contract {needle!r}')
    if b'/dev/console' in source_bytes or b'mov x16, #4' in source_bytes or b'mov x16, #5' in source_bytes:
        raise SystemExit(f'{SOURCE}: v17 must not reference console write/open syscalls')
    if len(MARKER) != 16:
        raise SystemExit(f'observable marker must be 16 bytes, got {len(MARKER)}')

    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    sdk = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
    subprocess.run(['xcrun', 'clang', '-target', 'arm64-apple-ios17.0', '-isysroot', sdk,
                    '-c', SOURCE, '-o', out / 'user.o'], check=True)
    subprocess.run(['xcrun', 'ld', '-arch', 'arm64', '-static', '-e', '_start',
                    '-platform_version', 'ios', '17.0', '17.0', out / 'user.o',
                    '-o', out / 'launchd-static.macho'], check=True)
    path = out / 'launchd.macho'
    subprocess.run(['xcrun', 'vtool', '-set-build-version', 'ios', '17.0', '17.0',
                    '-replace', '-output', path, out / 'launchd-static.macho'], check=True)
    subprocess.run(['codesign', '--force', '--sign', '-', '--pagesize', str(args.signing_page_size),
                    '--identifier', IDENTIFIER, path], check=True)
    subprocess.run(['codesign', '--verify', '--strict', path], check=True)
    details = subprocess.run(['codesign', '--display', '--verbose=4', path],
                             capture_output=True, text=True, check=True).stderr
    match = re.search(r'^CDHash=([0-9a-f]{40})$', details, re.M)
    if not match:
        raise SystemExit('Cannot identify the signed own fixture CodeDirectory')
    page = re.search(r'^Page size=(\d+)$', details, re.M)
    if not page or int(page[1]) != args.signing_page_size:
        raise SystemExit('CodeDirectory does not identify the requested integrity block size')
    cdhash = bytes.fromhex(match[1])

    image = path.read_bytes()
    if MARKER not in image:
        raise SystemExit('signed launchd.macho lacks the v17 raw-exit marker string')
    if b'/dev/console' in image:
        raise SystemExit('signed launchd.macho unexpectedly contains /dev/console')
    symbols = subprocess.check_output(['xcrun', 'nm', '-U', path], text=True)
    addresses = {name: int(address, 16)
                 for address, name in re.findall(r'^([0-9a-fA-F]+)\s+\S\s+(_\S+)$', symbols, re.M)}
    if '_start' not in addresses:
        raise SystemExit('nm did not report _start')
    entry = macho_entry_point(path)
    if entry != addresses['_start']:
        raise SystemExit(f'Mach-O entry {entry:#x} != _start {addresses["_start"]:#x}')
    (out / 'addresses.json').write_text(json.dumps(addresses, indent=2) + '\n', encoding='utf-8')

    identifier = uuid.uuid5(uuid.NAMESPACE_URL, IDENTIFIER + ':' + cdhash.hex())
    module = struct.pack('<I16sI', 2, identifier.bytes, 1) + cdhash + bytes([2, 0, 0, 0])
    bundle = struct.pack('<2I', 1, 8) + module
    (out / 'trustcache.bundle').write_bytes(bundle)
    (out / 'trustcache.json').write_text(json.dumps({
        'purpose': 'explicit trust for the own offline observable EL0 fixture only',
        'process_sha256': hashlib.sha256(image).hexdigest(),
        'cdhash': cdhash.hex(),
        'module_version': 2,
        'entries': 1,
        'signature_hash_page_bytes': int(page[1]),
        'bundle_sha256': hashlib.sha256(bundle).hexdigest(),
        'apple_trust_chain_verified': False,
        'test_instrument_only': True,
        'observable_marker': MARKER.decode('ascii').rstrip('\n'),
        'expected_exit_status': EXIT_STATUS,
        'raw_syscall': 'exit(22) via svc #0x80 (Darwin arm64 x16=1)',
        'fallback_exception': 'brk #0x17',
    }, indent=2) + '\n', encoding='utf-8')
    (out / 'fixture.json').write_text(json.dumps({
        'kind': 'v17-raw-exit22-mockfs-el0-fixture',
        'source': str(SOURCE.relative_to(ROOT)),
        'source_sha256': hashlib.sha256(source_bytes).hexdigest(),
        'marker': MARKER.decode('ascii').rstrip('\n'),
        'marker_bytes': len(MARKER),
        'expected_exit_status': EXIT_STATUS,
        'raw_syscall': 'exit(22) via svc #0x80 (Darwin arm64 x16=1)',
        'fallback_exception': 'brk #0x17',
        'libc_dependencies': False,
        'console_dependencies': False,
        'entry_point': f'0x{entry:x}',
        'process_sha256': hashlib.sha256(image).hexdigest(),
        'cdhash': cdhash.hex(),
        'signature_page_bytes': int(page[1]),
        'test_instrument_only': True,
        'apple_trust_chain_verified': False,
    }, indent=2) + '\n', encoding='utf-8')
    print('v17 minimal signed static ARM64/iOS 17 fixture; raw exit(22), fallback brk #0x17; marker V17-EL0-EXIT-22')
    print(json.dumps(addresses, indent=2))
    print(details)


if __name__ == '__main__':
    main()
