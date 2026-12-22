#!/usr/bin/env python3
"""Check the emitted ADT and its GIC/CPU facts for OnePlus 15T (fairlady, SM8850)."""
import importlib.util
import struct
import subprocess
import tomllib
import unittest
import zlib
from pathlib import Path

spec = importlib.util.spec_from_file_location('adt', Path(__file__).with_name('make-fairlady-adt.py'))
adt = importlib.util.module_from_spec(spec)
spec.loader.exec_module(adt)


def decode(data):
    nodes = {}
    def parse(at, parent):
        prop_count, child_count = struct.unpack_from('<II', data, at)
        at += 8
        props = {}
        for _ in range(prop_count):
            name, size = struct.unpack_from('<32sI', data, at)
            at += 36
            key = name.rstrip(b'\0').decode()
            assert key not in props and at + size <= len(data)
            props[key] = data[at:at + size]
            at += (size + 3) & ~3
        path = parent + '/' + props['name'].rstrip(b'\0').decode()
        nodes[path] = props
        for _ in range(child_count):
            at = parse(at, path)
        return at
    assert parse(0, '') == len(data)
    return nodes


class AdtTest(unittest.TestCase):
    def test_tree_contract(self):
        nodes = decode(adt.make_tree(0x10000000, bytes(range(64)),
                                     defaults_u32={'vmm-present': 1},
                                     chosen_u32={'kernel-ctrr-to-be-enabled': 0,
                                                 'display-scale': 3,
                                                 'display-rotation': 0}))
        root = '/device-tree'
        self.assertTrue({root + '/' + n for n in ('chosen', 'cpus', 'arm-io', 'defaults', 'options')} <= nodes.keys())
        self.assertEqual(nodes[root + '/chosen']['random-seed'], bytes(range(64)))
        self.assertEqual(struct.unpack('<Q', nodes[root + '/chosen']['darwinboot-memory-size']), (0x10000000,))
        # v22: the default is the all-zero DarwinBoot rewrite sentinel. DarwinBoot Boot()
        # overwrites both properties with the real owned window Address/WindowSize only when
        # both are zero; the old 0x80000000/0x80000000 placeholder blocked that rewrite.
        self.assertEqual(struct.unpack('<Q', nodes[root + '/chosen']['dram-base']), (0,))
        self.assertEqual(struct.unpack('<Q', nodes[root + '/chosen']['dram-size']), (0,))
        self.assertEqual(list(nodes[root + '/chosen/memory-map']), ['name'])
        self.assertEqual(nodes[root + '/cpus/cpu0']['reg'], bytes(4))
        # v43: resident loader runs XNU on CPU4; cpu_regs must reach /cpus/cpu0/reg.
        cpu4 = decode(adt.make_tree(0x10000000, bytes(64), cpu_regs=0x400))
        self.assertEqual(struct.unpack('<I', cpu4[root + '/cpus/cpu0']['reg']), (0x400,))
        self.assertFalse(any('/cpu1' in p or '/psci' in p or '/ufshc' in p for p in nodes))
        # board.toml [payload.adt.defaults.u32] / [payload.adt.chosen.u32] reach the ADT:
        # vmm-present=1 keeps AMFI from waiting for a nonexistent ApplePMGRNub, and
        # kernel-ctrr-to-be-enabled=0 stops the text page protections SM8850 cannot do.
        self.assertEqual(struct.unpack('<I', nodes[root + '/defaults']['sleep-disabled']), (1,))
        self.assertEqual(struct.unpack('<I', nodes[root + '/defaults']['vmm-present']), (1,))
        self.assertEqual(struct.unpack('<I', nodes[root + '/chosen']['kernel-ctrr-to-be-enabled']), (0,))
        # v62: MobileGestalt reads /chosen display-scale/rotation; FBSDisplayMode
        # requires a nonzero preferred scale and /product artwork-scale-factor.
        self.assertEqual(struct.unpack('<I', nodes[root + '/chosen']['display-scale']), (3,))
        self.assertEqual(struct.unpack('<I', nodes[root + '/chosen']['display-rotation']), (0,))
        self.assertEqual(struct.unpack('<I', nodes[root + '/product']['artwork-scale-factor']),
                         (adt.ARTWORK_SCALE_FACTOR,))
        self.assertEqual(adt.ARTWORK_SCALE_FACTOR, 3)
        # v66: the ADT carries annibale's iPhone18,3 (v57) device identity and its
        # fbwidth/fbheight/fbpitch boot-args.  MobileGestalt resolves the device by
        # these root/product properties and selects the screen class (1206x2622 @3x,
        # 460 dpi) from them together with the framebuffer geometry; without them it
        # falls back / refuses the screen parameters and SpringBoard gets scale 0.
        self.assertEqual(nodes[root]['model'], b'iPhone18,3\0')
        self.assertEqual(nodes[root]['compatible'], b'V57AP\0iPhone18,3\0AppleARM\0')
        self.assertEqual(nodes[root]['target-type'], b'V57\0')
        self.assertEqual(nodes[root]['platform-name'], b't8150\0')
        product = nodes[root + '/product']
        self.assertEqual(product['product-name'], b'iPhone 17\0')
        self.assertEqual(product['product-id'], bytes.fromhex('17af4e7fd5db10aeff272d7e6f43e9e8cb96c1ad'))
        self.assertEqual(product['artwork-device-idiom'], b'phone\0')
        self.assertEqual(product['unique-model'], b'V57AP\0')
        self.assertEqual(product['sub-product-type'], b'iPhone18,3\0')
        # two donor values annibale normalises: sRGB (P3 would ask for 10-bit
        # surfaces the port renders black) and an upright front camera (0).
        self.assertEqual(product['artwork-display-gamut'], b'sRGB\0')
        self.assertEqual(product['front-cam-rotation-isp'], bytes(4))
        self.assertEqual(struct.unpack('<I', product['artwork-scale-factor']), (3,))
        self.assertEqual(len(product), 103)  # 102 identity properties + name
        haptics = nodes[root + '/product/haptics']
        self.assertEqual(struct.unpack('<I', haptics['closed-loop']), (1,))
        self.assertEqual(nodes[root + '/product/audio']['acoustic-id'], b'W\x1f\x00\x00')
        self.assertEqual(struct.unpack('<I', nodes[root + '/buttons']['home-button-type']), (2,))
        boot_args = nodes[root + '/chosen']['boot-args']
        self.assertEqual(adt.FB_BOOT_ARGS, 'fbwidth=1206 fbheight=2622 fbpitch=460')
        self.assertEqual(boot_args, b'amfi_get_out_of_my_way=1 amfi_allow_any_signature=1 '
                                   b'cs_enforcement_disable=1 cs_integrity_skip=1 -v '
                                   + adt.FB_BOOT_ARGS.encode() + b'\0')
        self.assertEqual(dict(adt.identity_properties('product'))['artwork-display-gamut'], b'sRGB\0')
        board = adt.find_board()
        self.assertIsNotNone(board)
        defaults, chosen = adt.board_adt_tables(board)
        self.assertEqual((defaults.get('vmm-present'), chosen.get('kernel-ctrr-to-be-enabled')), (1, 0))
        self.assertEqual((chosen.get('display-scale'), chosen.get('display-rotation')), (3, 0))
        board_data = tomllib.loads(Path(board).read_text(encoding='utf-8'))
        self.assertEqual(int(str(board_data['payload']['dram_size']), 0), 0)
        self.assertEqual(int(str(board_data['payload']['adt']['dram_base']), 0), 0)
        self.assertEqual(int(str(board_data['payload']['adt']['owned_memory_size']), 0), 0x130000000)
        self.assertEqual(int(str(board_data['payload']['adt']['cpu_regs']), 0), 0x400)
        # DarwinBoot rejects a half-zero pair as EFI_COMPROMISED_DATA; keep the
        # generator fail-closed against that mistake (v22).
        with self.assertRaises(ValueError):
            adt.make_tree(0x10000000, bytes(64), dram_base=0, dram_size=0x1000)
        with self.assertRaises(ValueError):
            adt.make_tree(0x10000000, bytes(64), dram_base=0x1000, dram_size=0)
        with self.assertRaises(ValueError):
            adt.make_tree(0x10000000, bytes(64), chosen_u32={'dram-size': 1})
        bank = nodes[root + '/chosen']['nvram-proxy-data']
        self.assertEqual(struct.unpack_from('<I', bank, 16)[0], zlib.adler32(bank[20:]))
        for at in (0, 32, 2096):
            header = bank[at:at + 16]
            checksum = sum(header[:1] + header[2:])
            while checksum > 255:
                checksum = (checksum & 255) + (checksum >> 8)
            self.assertEqual(header[1], checksum)

    def test_dram_window_is_carried_through(self):
        nodes = decode(adt.make_tree(0x130000000, bytes(64),
                                     dram_base=0x880000000, dram_size=0x180000000))
        chosen = nodes['/device-tree/chosen']
        self.assertEqual(struct.unpack('<Q', chosen['dram-base']), (0x880000000,))
        self.assertEqual(struct.unpack('<Q', chosen['dram-size']), (0x180000000,))

    def test_gic_mapping(self):
        # v25 contract: XNU gic_v3_irq.c looks up /arm-io/gic (not /arm-io/intc),
        # requires compatible arm,gic-v3, a 32-byte reg property (GICD/GICR offsets
        # and sizes added to pe_arm_get_soc_base_phys() = /arm-io/ranges[1]), and
        # optional redistributor-stride. PE_init_platform still finds the node by
        # interrupt-controller=master before the VM is up.
        nodes = decode(adt.make_tree(0x10000000, bytes(64)))
        self.assertIn('/device-tree/arm-io/gic', nodes)
        self.assertNotIn('/device-tree/arm-io/intc', nodes)
        bus = struct.unpack('<3Q', nodes['/device-tree/arm-io']['ranges'])
        gic = nodes['/device-tree/arm-io/gic']
        self.assertEqual(gic['compatible'], b'arm,gic-v3\0')
        reg = struct.unpack('<4Q', gic['reg'])
        self.assertEqual(reg, (0, adt.GIC_SIZE, adt.GICR_BASE - adt.GIC_BASE, adt.GICR_SIZE))
        self.assertEqual((bus[1] + reg[0] - bus[0], bus[1] + reg[2] - bus[0]), (adt.GIC_BASE, adt.GICR_BASE))
        self.assertLessEqual(reg[2] + reg[3], bus[2])
        self.assertEqual(struct.unpack('<Q', gic['redistributor-stride']), (0x40000,))
        self.assertEqual(adt.GIC_BASE, 0x17000000)
        self.assertEqual(adt.GICR_BASE, 0x17080000)
        self.assertEqual(gic['interrupt-controller'], b'master\0')
        self.assertEqual(nodes['/device-tree/arm-io/timer']['device_type'], b'timer\0')
        self.assertEqual(nodes['/device-tree/arm-io/timer']['timebase-frequency'], struct.pack('<I', adt.TIMEBASE))

    def test_ramdisk_mapping(self):
        nodes = decode(adt.make_tree(0x10000000, bytes(64), ramdisk=True, trust_cache=True))
        self.assertEqual(nodes['/device-tree/chosen/memory-map']['RAMDisk'], bytes(16))
        self.assertEqual(nodes['/device-tree/chosen/memory-map']['TrustCache'], bytes(16))

    def test_trustcache_placeholder_is_opt_in(self):
        plain = decode(adt.make_tree(0x10000000, bytes(64)))
        self.assertEqual(list(plain['/device-tree/chosen/memory-map']), ['name'])
        ramdisk = decode(adt.make_tree(0x10000000, bytes(64), ramdisk=True))
        self.assertEqual(list(ramdisk['/device-tree/chosen/memory-map']), ['name', 'RAMDisk'])
        trust = decode(adt.make_tree(0x10000000, bytes(64), trust_cache=True))
        self.assertEqual(list(trust['/device-tree/chosen/memory-map']), ['name', 'TrustCache'])
        self.assertEqual(trust['/device-tree/chosen/memory-map']['TrustCache'], bytes(16))


    def test_root_matching_xml_uppercase(self):
        uuid = '8b502f54-95fa-40d0-b5cc-2cefa737dfd0'
        nodes = decode(adt.make_tree(0x10000000, bytes(64),
                                     root_match_uuid=uuid,
                                     trust_cache=True))
        raw = nodes['/device-tree/chosen']['root-matching']
        self.assertTrue(raw.endswith(b'\0'))
        text = raw[:-1].decode('ascii')
        self.assertEqual(
            text,
            '<dict><key>IOProviderClass</key><string>IOMedia</string>'
            '<key>IOPropertyMatch</key><dict><key>UUID</key><string>'
            '8B502F54-95FA-40D0-B5CC-2CEFA737DFD0</string></dict></dict>')
        self.assertIn(b'8B502F54-95FA-40D0-B5CC-2CEFA737DFD0', raw)
        self.assertNotIn(uuid.upper().lower(), text)
        # lowercase input must still emit uppercase canonical form
        nodes2 = decode(adt.make_tree(0x10000000, bytes(64),
                                      root_match_uuid=uuid.lower()))
        self.assertEqual(nodes2['/device-tree/chosen']['root-matching'], raw)
        for bad in ('not-a-uuid', 'xyz', '8b502f54-95fa-40d0-b5cc-2cefa737dfd0-extra'):
            with self.assertRaises(ValueError):
                adt.make_tree(0x10000000, bytes(64), root_match_uuid=bad)

if __name__ == '__main__':
    unittest.main()
