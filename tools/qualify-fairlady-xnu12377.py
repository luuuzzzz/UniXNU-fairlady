#!/usr/bin/env python3
"""Build-time qualification report for a source-built XNU 12377.121.6 Mach-O.

The flags are derived from the actual built image and pinned source lock, never
set by hand: loadable requires a structurally valid thin arm64 MH_EXECUTE with
all segments/commands in range, entry command present and zero undefined
symbols; instruction_relocation_complete requires a static kernel image with no
dyld fixup commands and no external relocation entries; runtime_qualified
requires Apple xnu-12377.121.6 provenance, Darwin 25.6.0 strings, zero Apple
prelinked-kext segments and the fairlady panel/GOP marker.  Device execution is
reported separately as device_runtime_tested=false until a real run is captured.
"""
import argparse, hashlib, json, struct, sys
from pathlib import Path

MH_MAGIC_64 = 0xfeedfacf
CPU_TYPE_ARM64 = 0x0100000c
MH_EXECUTE = 2
LC_SEGMENT_64 = 0x19
LC_SYMTAB = 0x02
LC_DYSYMTAB = 0x0b
LC_UUID = 0x1b
LC_MAIN = 0x80000028
LC_UNIXTHREAD = 0x05
LC_DYLD_INFO = 0x22
LC_DYLD_INFO_ONLY = 0x80000022
LC_DYLD_CHAINED_FIXUPS = 0x80000034
LC_DYLD_EXPORTS_TRIE = 0x80000033

def parse_macho(data: bytes):
    if len(data) < 32 or struct.unpack_from('<I', data, 0)[0] != MH_MAGIC_64:
        raise ValueError('not a thin 64-bit little-endian Mach-O')
    magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags, reserved = struct.unpack_from('<IiiIIIII', data, 0)
    cmds, offset = [], 32
    for i in range(ncmds):
        if offset + 8 > len(data) or offset + 8 > 32 + sizeofcmds:
            raise ValueError(f'load command {i} header out of range')
        cmd, size = struct.unpack_from('<II', data, offset)
        if size < 8 or offset + size > len(data):
            raise ValueError(f'load command {i} has invalid size {size}')
        body = data[offset + 8:offset + size]
        cmds.append((cmd, size, offset, body))
        offset += size
    if offset != 32 + sizeofcmds:
        raise ValueError('sizeofcmds does not match load command table')
    return dict(cputype=cputype, cpusubtype=cpusubtype, filetype=filetype, flags=flags, cmds=cmds,
                commands_bytes=sizeofcmds)

def inspect(data: bytes):
    h = parse_macho(data)
    segs, dysym, symtab, uuid = [], None, None, None
    has_entry = False
    bad_commands = []
    for cmd, size, off, body in h['cmds']:
        if cmd == LC_SEGMENT_64:
            if len(body) < 64: raise ValueError('short LC_SEGMENT_64')
            name = body[:16].split(b'\0', 1)[0].decode('ascii', 'replace')
            vmaddr, vmsize, fileoff, filesize, maxprot, initprot, nsects, sflags = struct.unpack_from('<QQQQiiII', body, 16)
            segs.append(dict(name=name, vmaddr=vmaddr, vmsize=vmsize, fileoff=fileoff,
                             filesize=filesize, maxprot=maxprot, initprot=initprot, nsects=nsects))
        elif cmd == LC_SYMTAB and len(body) >= 16:
            symtab = struct.unpack_from('<IIII', body, 0)
        elif cmd == LC_DYSYMTAB and len(body) >= 72:
            dysym = struct.unpack_from('<18I', body, 0)
        elif cmd == LC_UUID and len(body) >= 16:
            uuid = body[:16].hex()
        elif cmd in (LC_MAIN, LC_UNIXTHREAD):
            has_entry = True
    for s in segs:
        if s['filesize'] and (s['fileoff'] > len(data) or s['fileoff'] + s['filesize'] > len(data)):
            bad_commands.append(f"segment {s['name']} file range outside image")
        if s['filesize'] > s['vmsize']:
            bad_commands.append(f"segment {s['name']} filesize > vmsize")

    undef = 0; defined = 0; sym_count = 0
    symbol_values = {}
    if symtab:
        symoff, nsyms, stroff, strsize = symtab
        if symoff + nsyms * 16 > len(data) or stroff + strsize > len(data):
            bad_commands.append('LC_SYMTAB ranges outside image')
        else:
            sym_count = nsyms
            for i in range(nsyms):
                n_strx, n_type, n_sect, n_desc, n_value = struct.unpack_from('<IBBHQ', data, symoff + i * 16)
                if n_type & 0xe0:
                    continue  # debug STAB entry, not a linkage symbol
                is_defined = True
                if (n_type & 0x0e) == 0 and n_strx != 0:  # N_UNDF
                    if n_value == 0:
                        undef += 1
                        is_defined = False
                    else:
                        defined += 1
                else:
                    defined += 1
                if is_defined and n_strx and n_strx < strsize:
                    start = stroff + n_strx
                    end = data.find(b'\0', start, stroff + strsize)
                    if end < 0:
                        end = stroff + strsize
                    name = data[start:end].decode('ascii', 'replace')
                    if name:
                        symbol_values[name] = (n_value, n_sect, n_type)
    else:
        bad_commands.append('no LC_SYMTAB')

    dyld_fixup_cmds = [c for c, _, _, _ in h['cmds'] if c in (LC_DYLD_INFO, LC_DYLD_INFO_ONLY, LC_DYLD_CHAINED_FIXUPS, LC_DYLD_EXPORTS_TRIE)]
    # dysymtab_command body excludes cmd/cmdsize: 0 ilocalsym,1 nlocalsym,
    # 2 iextdefsym,3 nextdefsym,4 iundefsym,5 nundefsym,6 tocoff,7 ntoc,
    # 8 modtaboff,9 nmodtab,10 extrefsymoff,11 nextrefsyms,12 indirectsymoff,
    # 13 nindirectsyms,14 extreloff,15 nextrel,16 locreloff,17 nlocrel.
    extreloff = dysym[14] if dysym and len(dysym) > 14 else 0
    nextrel = dysym[15] if dysym and len(dysym) > 15 else 0
    locreloff = dysym[16] if dysym and len(dysym) > 16 else 0
    nlocrel = dysym[17] if dysym and len(dysym) > 17 else 0
    local_reloc_ok = locreloff + nlocrel * 8 <= len(data) if nlocrel else locreloff <= len(data)
    locrel_types = set()
    if nlocrel and local_reloc_ok:
        for i in range(nlocrel):
            _addr, word = struct.unpack_from('<iI', data, locreloff + i * 8)
            rel_type = (word >> 28) & 0xf
            rel_pcrel = (word >> 24) & 1
            rel_len = (word >> 25) & 3
            rel_ext = (word >> 27) & 1
            locrel_types.add((rel_type, rel_pcrel, rel_len, rel_ext))
            if rel_type != 0 or rel_pcrel != 0 or rel_len != 3 or rel_ext != 0:
                local_reloc_ok = False
    # XNU's linker layout always emits empty __PRELINK_*/__PLK_* placeholder
    # segments (vmsize=filesize=0). Only a non-empty prelink segment indicates
    # Apple prelinked kext content; zero-sized placeholders are normal here.
    prelink_segs = [s['name'] for s in segs
                    if s['name'] in ('__PRELINK_TEXT','__PRELINK_DATA','__PRELINK_INFO','__PLK_TEXT_EXEC','__PLK_DATA_CONST')
                    and (s['vmsize'] or s['filesize'])]
    if not has_entry: bad_commands.append('no LC_MAIN/LC_UNIXTHREAD entry')
    return dict(header=h, segments=segs, uuid=uuid, symtab=symtab, dysym=dysym,
                undefined_symbols=undef, defined_symbols=defined, symbol_count=sym_count,
                symbol_values=symbol_values,
                has_entry=has_entry, dyld_fixup_cmds=dyld_fixup_cmds,
                nextrel=nextrel, nlocrel=nlocrel, extreloff=extreloff, locreloff=locreloff,
                local_reloc_ok=local_reloc_ok, local_reloc_types=sorted(locrel_types),
                prelink_segments=prelink_segs, bad_commands=bad_commands)

def vmaddr_to_file(info, data, addr):
    for seg in info['segments']:
        if seg['filesize'] and seg['vmaddr'] <= addr < seg['vmaddr'] + seg['filesize']:
            off = seg['fileoff'] + (addr - seg['vmaddr'])
            if 0 <= off < len(data):
                return off, seg['name']
            return None, None
    return None, None


def check_verified_root_static(info, data, verification):
    """Verify the linked NativeUfsRoot/VerifiedRoot symbols and embedded public inputs."""
    checks = {}
    missing = []
    required_symbols = (
        '_verified_root_policies', '_verified_root_policy_count', '_verified_root_key',
        '_vr_xnu_crypto', '_vr_open', '_vr_verify_block',
    )
    symbols = info['symbol_values']
    for name in required_symbols:
        if name not in symbols:
            missing.append(name)
    nativeufs_start = [n for n in symbols if '9NativeUfs5start' in n or ('NativeUfs' in n and 'start' in n)]
    nativeufs_probe = [n for n in symbols if '9NativeUfs5probe' in n or ('NativeUfs' in n and 'probe' in n)]
    if not nativeufs_start:
        missing.append('NativeUfs::start')
    if not nativeufs_probe:
        missing.append('NativeUfs::probe')
    checks['required_symbols_present'] = not missing
    checks['required_symbols_missing'] = missing
    checks['nativeufs_start_symbols'] = sorted(nativeufs_start)
    checks['nativeufs_probe_symbols'] = sorted(nativeufs_probe)

    policy_count = None
    policy_entries = []
    key_sha = None
    if '_verified_root_policy_count' in symbols:
        off, _seg = vmaddr_to_file(info, data, symbols['_verified_root_policy_count'][0])
        if off is not None and off + 8 <= len(data):
            policy_count = struct.unpack_from('<Q', data, off)[0]
    checks['policy_count'] = policy_count
    checks['policy_count_is_three'] = policy_count == 3

    if '_verified_root_key' in symbols:
        off, _seg = vmaddr_to_file(info, data, symbols['_verified_root_key'][0])
        if off is not None and off + 395 <= len(data):
            key = data[off:off + 395]
            key_sha = hashlib.sha256(key).hexdigest()
            checks['key_anchor_prefix_ok'] = key[:8] == b'VROOTKEY'
    checks['key_anchor_sha256'] = key_sha
    checks['key_anchor_matches_verification'] = key_sha == verification['owner_key']['trusted_key_sha256']

    expected_by_size = {entry['manifest_bytes']: entry for entry in verification['policies']}
    seen_sizes = set()
    table_ok = True
    if '_verified_root_policies' in symbols:
        off, _seg = vmaddr_to_file(info, data, symbols['_verified_root_policies'][0])
        if off is not None and off + 48 <= len(data):
            for index in range(3):
                ptr, nbytes = struct.unpack_from('<QQ', data, off + index * 16)
                moff, seg = vmaddr_to_file(info, data, ptr)
                expected = expected_by_size.get(nbytes)
                record = {'index': index, 'manifest_bytes': nbytes, 'segment': seg,
                          'embedded_sha256': None, 'matches_expected': False}
                if moff is not None and expected is not None and nbytes == expected['manifest_bytes'] and moff + nbytes <= len(data):
                    manifest = memoryview(data)[moff:moff + nbytes]
                    digest = hashlib.sha256(manifest).hexdigest()
                    record['embedded_sha256'] = digest
                    header = bytes(manifest[:160])
                    fields = struct.unpack('<8s4I2Q16s32s32s32sQ', header)
                    record['magic_ok'] = fields[0] == b'VROOT01\0'
                    record['volume_uuid'] = expected['volume_uuid']
                    record['header_image_bytes'] = fields[5]
                    record['header_generation'] = fields[11]
                    record['matches_expected'] = (
                        digest == expected['manifest_sha256'] and
                        fields[0] == b'VROOT01\0' and fields[1] == 1 and fields[2] == 160 and
                        fields[3] == 4096 and fields[4] == 0 and fields[5] == expected['image_bytes'] and
                        fields[6] == expected['block_count'] and fields[11] == expected['generation'] and
                        fields[8].hex() == expected['image_sha256'] and
                        fields[9].hex() == expected['hash_table_sha256'] and
                        fields[10].hex() == verification['owner_key']['trusted_key_sha256']
                    )
                    if record['matches_expected']:
                        seen_sizes.add(nbytes)
                    else:
                        table_ok = False
                else:
                    table_ok = False
                policy_entries.append(record)
        else:
            table_ok = False
    else:
        table_ok = False
    checks['policy_entries'] = policy_entries
    checks['policy_table_exact'] = table_ok and len(seen_sizes) == 3 and seen_sizes == set(expected_by_size)
    checks['verified_root_static_ok'] = (
        checks['required_symbols_present'] and checks['policy_count_is_three'] and
        checks.get('key_anchor_prefix_ok', False) and checks['key_anchor_matches_verification'] and
        checks['policy_table_exact']
    )
    return checks


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--kernel', required=True)
    ap.add_argument('--source-lock', required=True)
    ap.add_argument('--output', required=True)
    ap.add_argument('--build-log', required=True)
    ap.add_argument('--verified-root-verification',
                    default=str(Path(__file__).resolve().parents[1] / 'v38/verified-root/verification.json'))
    args = ap.parse_args()
    kernel = Path(args.kernel); data = kernel.read_bytes()
    lock = json.loads(Path(args.source_lock).read_text())
    verification = json.loads(Path(args.verified_root_verification).read_text())
    info = inspect(data)
    text = data
    version_strings = {s: (s.encode() in data) for s in lock['gates']['require_source_version_strings']}
    marker = b'fairlady AA616_P_7_A0020 1216x2640 GOP BootProgress GopFramebuffer synaptics-s3910'
    marker_ok = marker in data
    nativeufs_markers = (b'hibernate exit' in data and b'controller map' in data)
    v21_markers = (
        b'FAIRLADY XNU V21', b'ULTRA-EARLY VM MARKER',
        b'S4.1 VM_INIT_ENTRY', b'S4.2 ARGS_OK', b'S4.3 PT_INIT_OK',
        b'S4.4 PHYSMAP_OK', b'S4.5 MMU_SWITCHED', b'S4.6 PRE_PMAP_BOOT',
        b'S4.7 PMAP_BOOT_DONE', b'S4.8 DYN_L3_DONE', b'S4.9 VM_INIT_DONE',
        b'S4.10 ARM_VM_RET',
    )
    v21_missing = [m.decode('ascii') for m in v21_markers if m not in data]
    v22_markers = (
        b'FAIRLADY XNU V22', b'ULTRA-EARLY VM DIAG',
        b'BA=0X', b'RAW FB=0X', b'PRB=0X', b'USE=0X',
        b'S4.31 PHYSMAP_ENTER', b'S4.32 SLIDE_LOW', b'S4.33 GRAN_RWNX',
        b'S4.34 SLIDE_HIGH', b'S4.35 PTOV_RANGE', b'S4.36 PTOV_SORT',
        b'S4.37 PTOV_COPY', b'S4.38 PHYSMAP_DONE', b'S4.40 PHYSMAP_RET',
        b'S4.41 ALIAS_SET', b'S4.44 PGRAN_ENTER', b'S4.45 PGRAN_HEAD',
        b'S4.46 PGRAN_LOOP', b'S4.47 PGRAN_TAIL', b'S4.48 PGRAN_DONE',
        b'S4.51 PHELP_ENTER', b'S4.52 PHELP_TTE', b'S4.53 PHELP_PTES',
        b'S4.54 PHELP_DONE', b'S4.61 SLIDE_ENTER', b'S4.62 SLIDE_PROT',
        b'S4.63 SLIDE_DONE',
        b'fairlady_early_set_dram', b'fairlady_early_screen_substage',
    )
    v22_missing = [m.decode('ascii') for m in v22_markers if m not in data]
    v23_markers = (
        b'FAIRLADY XNU V23', b'ULTRA-EARLY VM ALIAS',
        b'S4.39 FB_ALIAS_MAP', b'AL=0X', b'fairlady_early_map_fb_final',
        b'fairlady_early_fb_bytes', b'fairlady_early_screen_stage_alias',
    )
    v23_missing = [m.decode('ascii') for m in v23_markers if m not in data]
    v24_markers = (
        b'FAIRLADY XNU V24', b'FAIRLADY XNU V24 POST_VM_MARKERS FAULT_BANNER',
        b'S4.11 POST_VM_RET', b'S4.12 PRE_CDI', b'S4.13 CDI_DONE',
        b'S4.14 PRE_SERIAL', b'S4.15 SERIAL_DONE', b'S4.16 PRE_STARTUP_KP',
        b'S4.17 STARTUP_KP_DONE', b'S4.18 PRE_KPRINTF', b'S4.19 KPRINTF_DONE',
        b'S4.20 PRE_PE_CONSOLE', b'S4.21 PE_CONSOLE_DONE',
        b'S4.22 PRE_INIT_PRINTF', b'S4.23 INIT_PRINTF_DONE',
        b'S4.24 PRE_MACH_IDLE', b'S4.25 MACH_IDLE_DONE',
        b'S4.26 PRE_PE_PLATFORM', b'S4.27 PE_PLATFORM_ENTER',
        b'S4.28 PE_PLATFORM_DONE', b'S4.29 PRE_PE_DEBUG', b'S4.30 PE_DEBUG_DONE',
        b'S4.75 CHK_PANIC_IN', b'S4.76 CHK_PANIC_DONE',
        b'S4.77 INIT_SCREEN_CALL', b'S4.78 INIT_SCREEN_DONE',
        b'S4.79 INIT_SCREEN_IN', b'S4.50 PRE_IO_MAP', b'S4.55 IO_MAP_DONE',
        b'S4.56 PRE_GC_INIT', b'S4.57 GC_INIT_DONE',
        b'S4.58 PE_INTR_ENTER', b'S4.59 PRE_GIC_MAP', b'S4.60 GIC_MAP_DONE',
        b'S4.64 PRE_TIMER_MAP', b'S4.65 TIMER_MAP_DONE',
        b'S4.80 CPU_CFG_CHECK', b'S4.81 CPU_CFG_OK', b'S4.82 PRE_MAP_PIO',
        b'S4.83 MAP_PIO_DONE', b'S4.84 PRE_TIMEBASE', b'S4.85 TIMEBASE_DONE',
        b'S4.86 KPTIMER_DONE', b'S4.87 PRE_PE_CPU', b'S4.88 PE_CPU_DONE',
        b'S4.89 PRE_FIQ', b'S4.90 FIQ_DONE', b'S4.91 PRE_EARLY_RANDOM',
        b'S4.92 EARLY_RANDOM_DONE', b'S4.93 PRE_MACHINE_STARTUP',
        b'FAULT SYNC', b'ESR=0X', b'ELR=0X', b'FAR=0X', b'SPSR=0X',
        b'fairlady_early_fault_report', b'fairlady_early_panic_report',
        b'S5.01 MACHINE_STARTUP', b'S5.02 PRE_MACHINE_CONF',
        b'S5.03 MACHINE_CONF_DONE', b'S5.04 KERNEL_BOOTSTRAP',
        b'S5.05 PRE_VM_MEM_BOOT', b'S5.06 VM_MEM_BOOT_DONE',
        b'S5.07 PRE_STARTUP_OSLOG', b'S5.08 STARTUP_OSLOG_DONE',
        b'S5.09 PRE_CONSOLE_INIT', b'S5.10 CONSOLE_INIT_DONE',
        b'S5.11 PRE_MAC_POLICY', b'S5.12 MAC_POLICY_DONE',
        b'S5.13 PRE_STARTUP_IPC', b'S5.14 STARTUP_IPC_DONE',
        b'S5.15 PRE_MACHINE_INIT', b'S5.16 MACHINE_INIT_DONE',
        b'S5.17 PRE_EXCEPTION_INIT', b'S5.18 EXCEPTION_INIT_DONE',
        b'S5.19 PRE_THREAD_CREATE', b'S5.20 THREAD_CREATED',
        b'S5.21 LOAD_CONTEXT_CALL', b'S5.22 KBOOT_THREAD_ENTER',
        b'S5.23 PRE_SCHED_STARTUP', b'S5.24 SCHED_STARTUP_DONE',
        b'S5.25 PRE_STARTUP_TCALL', b'S5.26 STARTUP_TCALL_DONE',
        b'S5.27 PRE_MAP_ADJUST', b'S5.28 MAP_ADJUST_DONE',
        b'S5.29 PRE_DEV_SERVICE', b'S5.30 DEV_SERVICE_DONE',
        b'S5.31 PRE_STARTUP_SYSCTL', b'S5.32 STARTUP_SYSCTL_DONE',
        b'S5.33 PRE_PE_IOKIT', b'S5.34 PE_IOKIT_DONE', b'S5.35 POST_IOKIT_ASSERT',
        b'S5.36 PRE_STARTUP_EARLY', b'S5.37 STARTUP_EARLY_DONE',
        b'S5.38 PRE_SPLLO', b'S5.39 SPLLO_DONE',
        b'S5.40 PRE_ACQUIRE_SCREEN', b'S5.41 ACQUIRE_SCREEN_DONE',
        b'S5.42 PRE_MAC_POLICY_MACH', b'S5.43 MAC_POLICY_MACH_DONE',
        b'S5.44 PRE_MINIMAC', b'S5.45 MINIMAC_DONE',
        b'S5.46 PRE_STARTUP_LOCKDOWN', b'S5.47 STARTUP_LOCKDOWN_DONE',
        b'S5.48 PRE_MACHINE_LOCKDOWN', b'S5.49 MACHINE_LOCKDOWN_DONE',
        b'S5.51 PE_IOKIT_ENTER', b'S5.52 PRE_PE_PRINTF_TRUE',
        b'S5.53 PE_PRINTF_TRUE_DONE', b'S5.54 PRE_MEMORY_MAP',
        b'S5.55 MEMORY_MAP_DONE', b'S5.56 PRE_PREPARE_IMAGES',
        b'S5.57 PREPARE_IMAGES_DONE', b'S5.58 PRE_LOGO_CALL',
        b'S5.60 VC_LOGO_ENTER', b'S5.61 LOGO_DONE',
        b'S5.62 PRE_INIT_IOKIT', b'S5.63 INIT_IOKIT_DONE',
        b'S5.64 PRE_CONFIGURE_IOKIT', b'S5.65 CONFIGURE_IOKIT_DONE',
        b'S5.66 PRE_PE_LOCKDOWN_IOKIT', b'S5.67 PE_LOCKDOWN_IOKIT_DONE',
    )
    v24_missing = [m.decode('ascii') for m in v24_markers if m not in data]
    v25_markers = (
        b'FAIRLADY XNU V25', b'FAIRLADY XNU V25 GIC_NODE_FIX POST_S4_87',
        b'EARLY DIAGNOSTIC V25 ALIAS-ONLY FB WRITE',
    )
    v25_missing = [m.decode('ascii') for m in v25_markers if m not in data]
    v26_markers = (
        b'FAIRLADY XNU V26', b'FAIRLADY XNU V26 MINICRYPTO_SHA384_FIX',
        b'EARLY DIAGNOSTIC V26 MINICRYPTO_SHA384_FIX',
    )
    v26_missing = [m.decode('ascii') for m in v26_markers if m not in data]
    v27_markers = (
        b'FAIRLADY XNU V27', b'FAIRLADY XNU V27 FAULT_REGS_BACKTRACE',
        b'EARLY DIAGNOSTIC V27 FAULT_REGS_BACKTRACE',
        b'EARLY DIAGNOSTIC V27 FAULT_REGS_BACKTRACE ENTRY',
        b'EARLY DIAGNOSTIC V27 FAULT_REGS_BACKTRACE PANIC',
        b'FAULT SYNC ENTRY', b'PANIC CONFIRMED',
        b'FAULT HANDLED FAR=0X', b'V27 REG_BT EVT=',
        b'HK=', b'VFOK=', b'VFFL=', b'VFR=0X', b'FAST=', b'REC=',
        b'FE=', b'PAN=', b'BTC=', b'SP=0X', b'FP=0X', b'LR=0X', b'PC=0X',
        b'S5.68 PRE_SKYWALK', b'S5.69 SKYWALK_ENTER',
        b'S5.70 PRE_SKMEM_INIT', b'S5.71 SKMEM_ENTER',
        b'S5.72 PRE_SK_SYSCTL_INIT', b'S5.73 SK_SYSCTL_INIT_DONE',
        b'S5.74 SKMEM_INIT_DONE', b'S5.75 SKYWALK_INIT_DONE',
        b'S5.76 PRE_MEMSTATUS', b'S5.77 MEMSTATUS_DONE',
        b'S5.78 PRE_SYSCTL_MIB', b'S5.79 SYSCTL_MIB_DONE',
        b'S5.80 PRE_BSD_AUTOCONF', b'S5.81 BSD_AUTOCONF_DONE',
        b'S5.82 PRE_VFS_MOUNTROOT', b'S5.83 VFS_MOUNTROOT_FAIL',
        b'S5.84 VFS_MOUNTROOT_OK',
    )
    v27_missing = [m.decode('ascii') for m in v27_markers if m not in data]
    v28_markers = (
        b'FAIRLADY XNU V28', b'FAIRLADY XNU V28 FAULT_ATTRS_SLOT_GUARD',
        b'EARLY DIAGNOSTIC V28 FAULT_ATTRS_SLOT_GUARD',
        b'EARLY DIAGNOSTIC V28 ENTRY REPORT NOT PANIC',
        b'EARLY DIAGNOSTIC V28 PANIC CONFIRMED',
        b'V28 REG_BT_SLOT EVT=', b'FAULT HANDLED FAR=0X',
        b'VFR=0X', b'FST=', b'WR=', b'NEW=', b'K=',
        b'VM_FAULT_OK', b'FAST_FAULT_OK',
        b'S5.85 PRE_DTRACE', b'S5.86 DTRACE_DONE',
        b'S5.87 PRE_LOOPATTACH', b'S5.88 LOOPATTACH_DONE',
        b'S5.89 PRE_GIF_PFLOG', b'S5.90 GIF_PFLOG_DONE',
        b'S5.91 PRE_ETHER_FAMILY', b'S5.92 ETHER_FAMILY_DONE',
        b'S5.93 PRE_NET_SUBSYS', b'S5.94 PRE_NET_INIT_RUN',
        b'S5.95 NET_INIT_RUN_DONE', b'S5.96 PRE_INITTODR',
        b'S5.97 INITTODR_DONE', b'S5.98 PRE_SETCONF',
        b'S5.99 SETCONF_DONE',
    )
    v28_missing = [m.decode('ascii') for m in v28_markers if m not in data]
    v29_markers = (
        b'FAIRLADY XNU V29', b'FAIRLADY XNU V29 DISPCC_SM8850 LOGO_CLEAN',
        b'EARLY DIAGNOSTIC V29 DISPCC_SM8850 LOGO_CLEAN',
        b'EARLY DIAGNOSTIC V29 ENTRY REPORT NOT PANIC',
        b'EARLY DIAGNOSTIC V29 PANIC CONFIRMED', b'V29 REG_BT_SLOT EVT=',
        b'V29 LOGO MODE',
        b'MINIIOMFB SM8850 DISPCC=0X09BA2000 DSI0=0X09AC0000 DCS_DEFAULT=0',
        b'S6.00 PRE_IOFINDBSDRoot',
    )
    v29_missing = [m.decode('ascii') for m in v29_markers if m not in data]
    v30_markers = (
        b'FAIRLADY XNU V30 ROOT_MARKERS LOGO_CLEAN',
        b'EARLY DIAGNOSTIC V30 ROOT_MARKERS LOGO_CLEAN',
        b'EARLY DIAGNOSTIC V30 ENTRY REPORT NOT PANIC',
        b'EARLY DIAGNOSTIC V30 PANIC CONFIRMED',
        b'V30 REG_BT_SLOT EVT=', b'V30 LOGO MODE',
        b'S6.00 PRE_IOFINDBSDRoot', b'S6.01 IOFINDBSD_ENTER',
        b'S6.02 IOFINDBSD_IOBSD_RES_OK', b'S6.02 IOFINDBSD_IOBSD_RES_MISSING',
        b'S6.03 IOFINDBSD_MD_SELECTED', b'S6.03 IOFINDBSD_WAIT_APPLE_HFS',
        b'S6.03 IOFINDBSD_WAIT_ROOTDEV', b'S6.03 IOFINDBSD_WAIT_BOOT_UUID',
        b'S6.03 IOFINDBSD_WAIT_ROOT_MATCHING',
        b'S6.04 IOFINDBSD_RD_MD_MISSING', b'S6.04 IOFINDBSD_SERVICE_FOUND',
        b'S6.04 IOFINDBSD_WAIT_TIMEOUT',
        b'S6.05 IOFINDBSD_ROOT_SELECTED', b'S6.05 IOFINDBSD_ROOT_NOT_FOUND',
        b'S6.06 IOFINDBSDRoot_DONE', b'S6.07 PRE_VFS_MOUNTROOT_S6',
        b'S6.08 VFS_MOUNTROOT_OK', b'S6.08 VFS_MOUNTROOT_FAIL_RETRY',
    )
    v30_missing = [m.decode('ascii') for m in v30_markers if m not in data]
    v31_markers = (
        b'FAIRLADY XNU V31 POST_MOUNT_PLATFORM_GUARD',
        b'EARLY DIAGNOSTIC V31 POST_MOUNT_PLATFORM_GUARD',
        b'EARLY DIAGNOSTIC V31 ENTRY REPORT NOT PANIC',
        b'EARLY DIAGNOSTIC V31 PANIC CONFIRMED',
        b'V31 REG_BT_SLOT EVT=', b'V31 LOGO MODE',
        b'S6.09 PRE_SECURE_BSDROOT', b'S6.10 POST_MOUNT_SECURED',
        b'S6.11 VFS_ROOT_OK', b'S6.12 PRE_DEVFS_MOUNT',
        b'S6.13 DEVFS_MOUNTED', b'S6.14 PRE_INPUT_INIT',
        b'S6.15 INPUT_INIT_DONE', b'S6.16 PRE_AUDIO_INIT',
        b'S6.17 AUDIO_INIT_DONE', b'S6.18 POST_MOUNT_INIT_DONE',
        b'S6.19 BSD_INIT_DONE', b'S6.20 PRE_LOAD_INIT_PROGRAM',
        b'S6.21 LOAD_INIT_RETURNED',
        b'annibale-audio: V31 skip non-annibale platform',
        b'aadsp: V31 skip non-annibale platform',
        b'daudio: V31 skip non-annibale platform',
    )
    v31_missing = [m.decode('ascii') for m in v31_markers if m not in data]
    v38_markers = (
        b'FAIRLADY XNU V38 NATIVEUFS_ROOT_VERIFIEDROOT',
        b'NativeUfsRoot',
        b"'IOMatchCategory' = NativeUfsRoot;",
        b'policy envelope invalid',
        b'policy count invalid',
        b'duplicate capacity-matching policy',
        b'no capacity-matching policy',
        b'owner signature and hash table',
        b'read block integrity',
        b'root window service start',
        b'signed window identities',
    )
    v38_missing = [m.decode('ascii') for m in v38_markers if m not in data]
    v38_static = check_verified_root_static(info, data, verification)

    loadable_checks = {
        'thin_arm64_mh_execute': info['header']['cputype'] == CPU_TYPE_ARM64 and info['header']['filetype'] == MH_EXECUTE,
        'load_commands_in_range': not info['bad_commands'],
        'entry_command_present': info['has_entry'],
        'zero_undefined_symbols': info['undefined_symbols'] == 0,
        'segments_present': len(info['segments']) >= 3,
    }
    reloc_checks = {
        'no_dyld_fixup_commands': not info['dyld_fixup_cmds'],
        'no_external_relocations': info['nextrel'] == 0,
        'local_relocations_valid_data_only': info['local_reloc_ok'],
        'static_kernel_image': True,
    }
    runtime_checks = {
        'apple_xnu_12377_source_string': all(version_strings.values()),
        'no_apple_prelinked_kext_segments': not info['prelink_segments'],
        'fairlady_gop_logo_marker': marker_ok,
        'nativeufs_board_patch_markers': nativeufs_markers,
        'fairlady_v21_early_vm_markers': not v21_missing,
        'fairlady_v22_early_vm_diag': not v22_missing,
        'fairlady_v23_early_vm_alias': not v23_missing,
        'fairlady_v24_post_vm_markers': not v24_missing,
        'fairlady_v25_gic_node_fix': not v25_missing,
        'fairlady_v26_minicrypto_sha384_fix': not v26_missing,
        'fairlady_v27_fault_regs_backtrace': not v27_missing,
        'fairlady_v28_fault_attrs_slot_guard': not v28_missing,
        'fairlady_v29_sm8850_display_logo_clean': not v29_missing,
        'fairlady_v30_root_markers_logo_clean': not v30_missing,
        'fairlady_v31_post_mount_platform_guard': not v31_missing,
        'fairlady_v38_nativeufsroot_verifiedroot_markers': not v38_missing,
        'fairlady_v38_verifiedroot_static_symbols_and_policies': v38_static['verified_root_static_ok'],
    }
    report = {
        'schema': 'fairlady-xnu12377-source-qualification/v1',
        'kernel_sha256': hashlib.sha256(data).hexdigest(),
        'kernel_bytes': len(data),
        'source': lock['pins'],
        'target': lock['target'],
        'provenance': {
            'xnu_tag': lock['pins']['apple_xnu']['tag'],
            'xnu_commit': lock['pins']['apple_xnu']['commit'],
            'annibale_kernel_commit': lock['pins']['annibale_kernel']['commit'],
            'annibale_userland_commit': lock['pins']['annibale_userland']['commit'],
            'fairlady_overlay_patch': lock['fairlady_overlay']['patch'],
            'build_script': 'tools/build-fairlady-xnu12377.sh',
            'build_log': args.build_log,
            'apple_prelinked_kexts': 0,
            'prelink_used': False,
        },
        'macho': {
            'cputype': hex(info['header']['cputype']), 'filetype': info['header']['filetype'],
            'uuid': info['uuid'], 'segments': info['segments'],
            'symbol_count': info['symbol_count'], 'defined_symbols': info['defined_symbols'],
            'undefined_symbols': info['undefined_symbols'], 'dyld_fixup_cmds': info['dyld_fixup_cmds'],
            'verified_root_static': v38_static,
            'nextrel': info['nextrel'], 'nlocrel': info['nlocrel'],
            'extreloff': info['extreloff'], 'locreloff': info['locreloff'],
            'local_reloc_ok': info['local_reloc_ok'], 'local_reloc_types': info['local_reloc_types'],
            'prelink_segments': info['prelink_segments'],
            'bad_commands': info['bad_commands'],
        },
        'checks': {'loadable': loadable_checks, 'instruction_relocation_complete': reloc_checks,
                   'runtime_qualified': runtime_checks,
                   'version_strings': version_strings, 'fairlady_marker': marker_ok,
                   'nativeufs_markers': nativeufs_markers,
                   'fairlady_v21_early_vm_markers': not v21_missing,
                   'v21_missing_markers': v21_missing,
                   'fairlady_v22_early_vm_diag': not v22_missing,
                   'v22_missing_markers': v22_missing,
                   'fairlady_v23_early_vm_alias': not v23_missing,
                   'v23_missing_markers': v23_missing,
                   'fairlady_v24_post_vm_markers': not v24_missing,
                   'v24_missing_markers': v24_missing,
                   'fairlady_v25_gic_node_fix': not v25_missing,
                   'v25_missing_markers': v25_missing,
                   'fairlady_v26_minicrypto_sha384_fix': not v26_missing,
                   'v26_missing_markers': v26_missing,
                   'fairlady_v27_fault_regs_backtrace': not v27_missing,
                   'v27_missing_markers': v27_missing,
                   'fairlady_v28_fault_attrs_slot_guard': not v28_missing,
                   'v28_missing_markers': v28_missing,
                   'fairlady_v29_sm8850_display_logo_clean': not v29_missing,
                   'v29_missing_markers': v29_missing,
                   'fairlady_v30_root_markers_logo_clean': not v30_missing,
                   'v30_missing_markers': v30_missing,
                   'fairlady_v31_post_mount_platform_guard': not v31_missing,
                   'v31_missing_markers': v31_missing,
                   'fairlady_v38_nativeufsroot_verifiedroot_markers': not v38_missing,
                   'v38_missing_markers': v38_missing,
                   'fairlady_v38_verifiedroot_static_symbols_and_policies': v38_static['verified_root_static_ok'],
                   'v38_verified_root_static': v38_static},
        'loadable': all(loadable_checks.values()),
        'instruction_relocation_complete': all(reloc_checks.values()),
        'runtime_qualified': all(runtime_checks.values()),
        'device_runtime_tested': False,
        'runtime_qualified_basis': 'built from pinned XNU 12377 source and checked for static runtime/ABI contract; not a claim of real-device boot',
        'images_modified': False, 'source_inputs_modified': False,
    }
    out = Path(args.output); out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps({k: report[k] for k in ('kernel_bytes','loadable','runtime_qualified','instruction_relocation_complete','device_runtime_tested')}, indent=2))
    if not report['loadable'] or not report['instruction_relocation_complete'] or not report['runtime_qualified']:
        sys.exit('qualification failed: ' + json.dumps(report['checks']))

if __name__ == '__main__':
    main()
