#!/usr/bin/env python3
"""Apple Device Tree (ADT) generator for OnePlus 15T (fairlady, SM8850).

Generates the Apple Device Tree binary format required by DarwinBoot and XNU.

The [payload.adt.defaults.u32] and [payload.adt.chosen.u32] tables of board.toml are
merged into /defaults and /chosen: vmm-present=1 reports a virtual platform so AMFI
does not wait for an ApplePMGRNub this SoC does not have, and
kernel-ctrr-to-be-enabled=0 stops XNU from applying text page protections that assume
an iBoot CTRR setup SM8850 never did. board.toml is located through $UNIXNU_DEVICE
(set by ./unixnu), the repository above scripts/, or the current directory; --board
overrides the search.
"""
import argparse
import importlib.util
import os
import struct
import sys
import tomllib
import uuid
import zlib
from pathlib import Path

# SM8850 (Kaanapali) GICv3 & Timer
GIC_BASE = 0x17000000
GIC_SIZE = 0x10000
GICR_BASE = 0x17080000
GICR_SIZE = 0x200000
GICR_STRIDE = 0x40000
TIMEBASE = 19200000
# v62: MobileGestalt/FrontBoard read the matching /chosen display-scale=3 too.
# v66: /product artwork-scale-factor now comes from the iPhone18,3 identity table
# (kept as a module constant because the ADT contract test pins it to 3).
ARTWORK_SCALE_FACTOR = 3
# v66: annibale's MiniIOMobileFramebuffer reports gFBWidth/gFBHeight/gFBPitch to
# MobileGestalt (MGIOMFBSupport.c: IOMobileFramebufferGetDisplaySize/GetDotPitch)
# and the screen class is chosen from that geometry plus the device identity.
# annibale's working iOS 26 run passes fbwidth=1206 fbheight=2622 fbpitch=460
# (iPhone 17 / iPhone18,3: 402x874 points @3x, 460 dpi) as boot-args; its default
# 1125x2436@458 is the old D22 (iPhone X) profile iOS 26 no longer carries.
FB_BOOT_ARGS = 'fbwidth=1206 fbheight=2622 fbpitch=460'


def _identity_module():
    spec = importlib.util.spec_from_file_location(
        'fairlady_identity_v57', Path(__file__).with_name('fairlady_identity_v57.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


IDENTITY = _identity_module()


def identity_properties(kind):
    """v66: one device-tree identity table of the iPhone18,3 (v57) identity.

    Two values are normalised exactly as annibale's loader does by default:
    artwork-display-gamut -> "sRGB" (claiming P3 makes WebKit allocate 10-bit
    surfaces this port would render black) and front-cam-rotation-isp -> 0
    (a mounting angle, not an identity fact).
    """
    props = []
    for name, value in IDENTITY.table(kind):
        if name == 'artwork-display-gamut':
            value = b'sRGB\0'
        elif name == 'front-cam-rotation-isp':
            value = struct.pack('<I', 0)
        props.append((name, value))
    return props


def node(name, properties=(), children=()):
    properties = [('name', name.encode() + b'\0'), *properties]
    data = struct.pack('<II', len(properties), len(children))
    for key, value in properties:
        if len(key.encode()) > 31:
            raise ValueError('ADT property name exceeds 31 bytes')
        data += struct.pack('<32sI', key.encode(), len(value)) + value + bytes(-len(value) % 4)
    return data + b''.join(children)


def empty_nvram_proxy():
    def header(name, size):
        raw = bytearray(struct.pack('<BBH12s', 0x70, 0, size // 16, name))
        checksum = sum(raw)
        while checksum > 255:
            checksum = (checksum & 255) + (checksum >> 8)
        raw[1] = checksum
        return raw

    bank = bytearray(8192)
    bank[:16] = header(b'nvram', 32)
    bank[32:48] = header(b'common', 2064)
    bank[2096:2112] = header(b'free', len(bank) - 2096)
    struct.pack_into('<I', bank, 16, zlib.adler32(bank[20:]))
    return [
        ('nvram-bank-size', struct.pack('<I', len(bank))),
        ('nvram-bank-count', struct.pack('<I', 1)),
        ('nvram-current-bank', bytes(4)),
        ('nvram-proxy-data', bank),
    ]


def board_adt_tables(board_file):
    """Return ([payload.adt.defaults.u32], [payload.adt.chosen.u32]) from board.toml."""
    board = tomllib.loads(Path(board_file).read_text(encoding='utf-8'))
    adt = board.get('payload', {}).get('adt', {})
    return dict(adt.get('defaults', {}).get('u32', {})), dict(adt.get('chosen', {}).get('u32', {}))


def find_board():
    """board.toml lives in the device repository: $UNIXNU_DEVICE, the repo above scripts/, or cwd."""
    candidates = []
    if os.environ.get('UNIXNU_DEVICE'):
        candidates.append(Path(os.environ['UNIXNU_DEVICE']) / 'board.toml')
    candidates.append(Path(__file__).resolve().parents[1] / 'board.toml')
    candidates.append(Path.cwd() / 'board.toml')
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    return None


def root_matching_property(volume_uuid):
    """Return the XML property XNU's root-matching matcher expects.

    Contract (upstream scripts/qemu-entry/make-dt.py and docs/concepts/userdata.md):
    a NUL-terminated XML property-list fragment matching an IOMedia whose UUID
    equals the OS volume UUID (uppercase canonical form, not the container UUID).
    """
    try:
        canonical = str(uuid.UUID(str(volume_uuid))).upper()
    except (ValueError, AttributeError) as error:
        raise ValueError(f'root_match_uuid: not a UUID: {volume_uuid!r}') from error
    xml = ('<dict><key>IOProviderClass</key><string>IOMedia</string>'
           '<key>IOPropertyMatch</key><dict><key>UUID</key><string>'
           + canonical + '</string></dict></dict>\0')
    return xml.encode()


def u32_property(name, value):
    if isinstance(value, bool) or not isinstance(value, int):
        raise ValueError(f'{name}: expected an unsigned 32-bit integer, got {value!r}')
    if not 0 <= value <= 0xFFFFFFFF:
        raise ValueError(f'{name}: {value} does not fit in u32')
    return struct.pack('<I', value)


def make_tree(memory_size, random_seed, ramdisk=False, packed_ramdisk=False, trust_cache=False, root_match_uuid=None,
              dram_base=0, dram_size=0, defaults_u32=None, chosen_u32=None, cpu_regs=0):
    if len(random_seed) != 64:
        raise ValueError('Random seed must be 64 bytes')
    if isinstance(cpu_regs, str):
        cpu_regs = int(cpu_regs, 0)
    if not isinstance(cpu_regs, int) or isinstance(cpu_regs, bool) or not 0 <= cpu_regs <= 0xFFFFFFFF:
        raise ValueError(f'cpu_regs: expected an unsigned 32-bit MPIDR, got {cpu_regs!r}')
    # v22: DarwinBoot only rewrites /chosen dram-base/dram-size with the real
    # owned window (Address / WindowSize) when BOTH properties are zero.  A
    # nonzero placeholder makes XNU arm_init read a stale window that is not
    # the boot_args physBase/memSize window.  Nonzero explicit values remain
    # supported for a future read-only-confirmed real DRAM window, but the pair
    # must be both zero or both nonzero (otherwise DarwinBoot rejects the ADT).
    if (dram_base == 0) != (dram_size == 0):
        raise ValueError('dram-base and dram-size must both be zero (DarwinBoot rewrite sentinel) or both nonzero')
    for value, name in ((dram_base, 'dram_base'), (dram_size, 'dram_size')):
        if not isinstance(value, int) or isinstance(value, bool) or not 0 <= value <= 0xFFFFFFFFFFFFFFFF:
            raise ValueError(f'{name}: expected an unsigned 64-bit integer, got {value!r}')
    memory_map_props = []
    if ramdisk:
        memory_map_props.append(('RAMDisk', bytes(16)))
    elif packed_ramdisk:
        memory_map_props.append(('PackedRAMDisk', bytes(16)))
    if trust_cache:
        memory_map_props.append(('TrustCache', bytes(16)))

    manifest_props = [
        ('BORD', struct.pack('<I', 25821)),
        ('CHIP', struct.pack('<I', 0x8850)),
        ('ECID', struct.pack('<Q', 0x1570000000000001)),
        ('CPRO', struct.pack('<I', 1)),
        ('CSEC', struct.pack('<I', 1)),
        ('EPRO', struct.pack('<I', 1)),
        ('ESEC', struct.pack('<I', 1)),
        ('SDOM', struct.pack('<I', 1)),
        ('snon', bytes(32)),
        ('BNCH', bytes(48)),
    ]

    chosen_props = [
        ('random-seed', random_seed),
        *empty_nvram_proxy(),
        # v22: both zero by default.  DarwinBoot's Boot() rewrites these two
        # properties with Address (the actual kernel window PA) and WindowSize
        # only for the all-zero sentinel.  The old 0x80000000/0x80000000 values
        # were stale placeholders and blocked that rewrite.
        ('dram-base', struct.pack('<Q', dram_base)),
        ('dram-size', struct.pack('<Q', dram_size)),
        ('darwinboot-memory-size', struct.pack('<Q', memory_size)),
        ('crypto-hash-method', b'sha2-384\0'),
        ('boot-args', ('amfi_get_out_of_my_way=1 amfi_allow_any_signature=1 cs_enforcement_disable=1 cs_integrity_skip=1 -v '
                       + FB_BOOT_ARGS + '\0').encode()),
        ('amfi-only-platform-code', struct.pack('<I', 1)),
        ('amfi-allows-trust-cache-load', struct.pack('<I', 1)),
    ]
    chosen_names = {name for name, _ in chosen_props}
    for name in sorted(chosen_u32 or {}):
        if name in chosen_names:
            raise ValueError(f'chosen.u32 {name!r} collides with a property the template already emits')
        chosen_props.append((name, u32_property(f'chosen.{name}', chosen_u32[name])))
    if root_match_uuid:
        # v34: upstream root matching expects an XML plist fragment with the
        # uppercase volume UUID, not raw UUID bytes. Keep this fail-closed.
        root_matching = root_matching_property(root_match_uuid)
        if len(root_matching) > 4096:
            raise ValueError('root-matching property is unexpectedly large')
        chosen_props.append(('root-matching', root_matching))

    defaults_props = [('sleep-disabled', struct.pack('<I', 1))]
    for name in sorted(defaults_u32 or {}):
        value = u32_property(f'defaults.{name}', defaults_u32[name])
        if name == 'sleep-disabled':
            defaults_props[0] = (name, value)
        else:
            defaults_props.append((name, value))

    return node('device-tree', [
        # v66: the root identity is the iPhone18,3 (v57) one, as annibale's loader
        # writes for its working iOS 26 run: iOS user space looks its device up by
        # these and MobileGestalt picks the screen class (1206x2622 @3x, 460 dpi)
        # from this identity plus the framebuffer geometry in FB_BOOT_ARGS.  XNU
        # itself does not read them (the GIC/CPU description stays below).
        *identity_properties('root'),
        ('platform-name', b't8150\0'),
    ], [
        node('chosen', chosen_props, [
            node('memory-map', memory_map_props),
            node('manifest-properties', manifest_props),
            node('asmb'),
            node('boot-object-manifests'),
            node('secure-boot-hashes'),
        ]),
        node('cpus', children=[
            node('cpu0', [
                ('state', b'running\0'),
                # v43: XNU runs on CPU4 (MPIDR 0x400) launched by CPU0's resident
                # loader; ADT cpu0/reg must advertise the same MPIDR so
                # ml_get_cpu_number()/GICR matching resolves CPU4.
                ('reg', struct.pack('<I', cpu_regs)),
                ('device_type', b'cpu\0'),
                ('compatible', b'arm,armv8\0'),
                ('timebase-frequency', struct.pack('<I', TIMEBASE)),
            ]),
        ]),
        node('arm-io', [
            ('device_type', b'arm-io\0'),
            ('#address-cells', struct.pack('<I', 2)),
            ('#size-cells', struct.pack('<I', 2)),
            ('ranges', struct.pack('<QQQ', 0, GIC_BASE, GICR_BASE + GICR_SIZE - GIC_BASE)),
        ], [
            # v25: XNU's generic GICv3 driver (annibale osfmk/arm64/gic_v3_irq.c)
            # looks up the exact path /arm-io/gic and reads a 4x u64 reg property
            # (GICD offset/size, GICR offset/size relative to pe_arm_get_soc_base_phys(),
            # which comes from /arm-io/ranges[1] = 0x17000000).  v24 shipped this node
            # as /arm-io/intc, so PE_init_cpu -> pe_init_fiq -> gic_v3_irq_cpu_init
            # panicked at gic_v3_irq.c:573 after S4.87.  Keep interrupt-controller=master
            # for the earlier PE_init_platform pre-VM GIC/timer mapping lookup.
            node('gic', [
                ('compatible', b'arm,gic-v3\0'),
                ('reg', struct.pack('<4Q', 0, GIC_SIZE, GICR_BASE - GIC_BASE, GICR_SIZE)),
                ('redistributor-stride', struct.pack('<Q', GICR_STRIDE)),
                ('interrupt-controller', b'master\0'),
            ]),
            node('timer', [
                ('device_type', b'timer\0'),
                ('reg', struct.pack('<2Q', 0, 0x1000)),
                ('timebase-frequency', struct.pack('<I', TIMEBASE)),
            ]),
        ]),
        node('defaults', defaults_props),
        node('options'),
        # v66: iPhone18,3 /product identity (102 properties: product-id, product-name
        # "iPhone 17", artwork-scale-factor=3, artwork-device-idiom/subtype, display
        # corner radius, island notch location, ...), plus the haptics and audio
        # children and the root /buttons node annibale's loader also writes.
        node('product', identity_properties('product'), [
            node('haptics', identity_properties('haptics')),
            node('audio', identity_properties('audio')),
        ]),
        node('buttons', identity_properties('buttons')),
    ])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    # dram-base/dram-size default to the all-zero sentinel: DarwinBoot rewrites
    # both with the runtime kernel window Address/WindowSize.  Pass both nonzero
    # only for a real DRAM window confirmed read-only on hardware; the pair must
    # be both zero or both nonzero.  owned-memory-size/darwinboot-memory-size is
    # unchanged (0x130000000 placeholder); /memory/reg is still unverified.
    parser.add_argument('--dram-base', type=lambda s: int(s, 0), default=0)
    parser.add_argument('--dram-size', type=lambda s: int(s, 0), default=0)
    parser.add_argument('--owned-memory-size', type=lambda s: int(s, 0), default=0x130000000)
    parser.add_argument('--cpu-regs', default='0')
    parser.add_argument('--ramdisk', action='store_true')
    parser.add_argument('--data-ramdisk', action='store_true', dest='ramdisk')
    parser.add_argument('--packed-data-ramdisk', action='store_true')
    parser.add_argument('--trust-cache', action='store_true')
    parser.add_argument('--chip-id', default=None)
    parser.add_argument('--root-match-volume-uuid', default=None)
    parser.add_argument('--unique-chip-id', default=None)
    parser.add_argument('--ipad-identity', action='store_true')
    parser.add_argument('--psci-method', default=None)
    parser.add_argument('--board', type=Path, default=None,
                        help='board.toml whose [payload.adt.defaults.u32] and [payload.adt.chosen.u32] tables are merged '
                             '(default: $UNIXNU_DEVICE/board.toml, ../board.toml, ./board.toml)')
    args = parser.parse_args()

    board_file = args.board if args.board is not None else find_board()
    if board_file is not None and not board_file.is_file():
        sys.exit(f'error: board file not found: {board_file}')
    if board_file is None:
        print('warning: no board.toml found ($UNIXNU_DEVICE, ../board.toml, ./board.toml); '
              '[payload.adt.defaults.u32] and [payload.adt.chosen.u32] are not merged', file=sys.stderr)
    defaults_u32, chosen_u32 = board_adt_tables(board_file) if board_file is not None else ({}, {})

    data = make_tree(
        args.owned_memory_size,
        os.urandom(64),
        ramdisk=args.ramdisk,
        packed_ramdisk=args.packed_data_ramdisk,
        trust_cache=args.trust_cache,
        root_match_uuid=args.root_match_volume_uuid,
        dram_base=args.dram_base,
        dram_size=args.dram_size,
        defaults_u32=defaults_u32,
        chosen_u32=chosen_u32,
        cpu_regs=args.cpu_regs,
    )
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)
    ramdisk_desc = " [RAMDisk]" if args.ramdisk else (" [PackedRAMDisk]" if args.packed_data_ramdisk else "")
    board_desc = ""
    if board_file is not None:
        merged = ', '.join([f'defaults.{k}={v}' for k, v in sorted(defaults_u32.items())] +
                           [f'chosen.{k}={v}' for k, v in sorted(chosen_u32.items())])
        board_desc = f" [board {board_file}: {merged or 'no u32 tables'}]"
    print(f'fairlady ADT: {len(data)} bytes, cpu0 reg=0x{int(args.cpu_regs, 0):x}, GICv3 /arm-io/gic (0x{GIC_BASE:08x}), {TIMEBASE} Hz{ramdisk_desc}{board_desc}')


if __name__ == '__main__':
    main()
