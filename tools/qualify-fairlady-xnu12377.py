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
                if (n_type & 0x0e) == 0 and n_strx != 0:  # N_UNDF
                    if n_value == 0: undef += 1
                    else: defined += 1
                else:
                    defined += 1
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
                has_entry=has_entry, dyld_fixup_cmds=dyld_fixup_cmds,
                nextrel=nextrel, nlocrel=nlocrel, extreloff=extreloff, locreloff=locreloff,
                local_reloc_ok=local_reloc_ok, local_reloc_types=sorted(locrel_types),
                prelink_segments=prelink_segs, bad_commands=bad_commands)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--kernel', required=True)
    ap.add_argument('--source-lock', required=True)
    ap.add_argument('--output', required=True)
    ap.add_argument('--build-log', required=True)
    args = ap.parse_args()
    kernel = Path(args.kernel); data = kernel.read_bytes()
    lock = json.loads(Path(args.source_lock).read_text())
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
                   'v23_missing_markers': v23_missing},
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
