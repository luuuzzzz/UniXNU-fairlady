#!/usr/bin/env python3
"""Exercise isolated preparation and cache reuse against a local Git fixture."""
import json
import runpy
import subprocess
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parents[1]
prepare = runpy.run_path(str(DEVICE / 'unixnu'))['prepare']


class UpstreamTest(unittest.TestCase):
    def test_patch_isolation_reuse_and_failure(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, device = root / 'source', root / 'device'
            source.mkdir()
            (device / 'patches').mkdir(parents=True)

            def git(*args):
                return subprocess.check_output(['git', *args], cwd=source, text=True)

            git('init', '-q')
            (source / 'input').write_text('upstream\n')
            git('add', 'input')
            git('-c', 'user.name=Test', '-c', 'user.email=test@example.invalid', 'commit', '-qm', 'Fixture')
            (device / 'upstream.rev').write_text(git('rev-parse', 'HEAD'))
            (source / 'input').write_text('board\n')
            patch = device / 'patches/unixnu-source-kernel.patch'
            patch.write_text(git('diff'))
            git('restore', 'input')
            prepared = prepare(device, source)
            self.assertEqual((prepared / 'input').read_text(), 'board\n')
            self.assertEqual((source / 'input').read_text(), 'upstream\n')
            self.assertEqual(git('status', '--porcelain'), '')
            (prepared / 'input').write_text('local work\n')
            self.assertEqual(prepare(device, source), prepared)
            self.assertEqual((prepared / 'input').read_text(), 'local work\n')
            patch.write_text('invalid patch\n')
            with self.assertRaises(subprocess.CalledProcessError):
                prepare(device, source)
            self.assertEqual(list((device / '.cache').iterdir()), [prepared])
            self.assertEqual((source / 'input').read_text(), 'upstream\n')

    def test_board_declares_full_prelink_configuration(self):
        defconfig = (DEVICE / 'configs/fairlady_defconfig').read_text()
        board = (DEVICE / 'board.toml').read_text()
        self.assertIn('CONFIG_XNU_BUILD_ARCHIVES=y', defconfig)
        self.assertIn('CONFIG_XNU_CRYPTO_BOOTSTRAP="prelinked"', defconfig)
        self.assertIn('CONFIG_XNU_NATIVE_UFS=y', defconfig)
        self.assertIn('CONFIG_XNU_TRUST_CACHE_RUNTIME=y', defconfig)
        self.assertNotIn('CONFIG_XNU_SOURCE_MOCKFS=y', defconfig)
        for option in ('CONFIG_XNU_SOURCE_CORECRYPTO14=y', 'CONFIG_XNU_SOURCE_PTHREAD=y',
                       'CONFIG_XNU_ARM_DT_PLATFORM=y', 'CONFIG_XNU_ARMCPU=y'):
            self.assertIn(option, defconfig)
        self.assertIn('"source_only" = false', board)
        self.assertIn('["kernel"."prelink"]', board)
        self.assertIn('kits/NativePrelink/emit_prelink.py', board)
        self.assertIn('f18b4df865405f2a287b84977d7aca745e056d656d9fc9df1662970ce2969de7', board)
        self.assertIn('com.apple.driver.AppleMobileFileIntegrity=0xfffffff005ab4ae0', board)
        self.assertIn('com.apple.filesystems.apfs', board)
        self.assertIn('"build-arm-platform.py"', board)
        self.assertNotIn('build-mockfs-fixture.py', board)
        self.assertNotIn('["ipsw"."sha256"]', board)
        self.assertNotIn('CONFIG_XNU_SOURCE_MOCKFS', defconfig)

    def test_amfi_null_guard_is_bundled(self):
        bundle = (DEVICE / 'patches/unixnu-source-kernel.patch').read_text(encoding='utf-8')
        self.assertIn('patches/xnu/zzzzzz-fairlady-amfi-null-guard.patch', bundle)
        self.assertIn('if (amfi == NULL) {', bundle)
        self.assertIn('CODE SIGNING: AMFI bridge absent, skipping entitlement acceleration', bundle)

    def test_native_ufs_board_patches_are_bundled(self):
        bundle = (DEVICE / 'patches/unixnu-source-kernel.patch').read_text(encoding='utf-8')
        for needle in ('powerOnUfsController', 'uicHibern8Exit', 'DME_HIBERNATE_EXIT', '0x100000'):
            self.assertIn(needle, bundle)
        # The 1 MiB SMMU window must reach the shared header and its host test too.
        smmu_section = bundle[bundle.index('diff --git a/drivers/NativeUfs/SmmuTakeover.h'):]
        self.assertIn('+      (p.pages + banks) * 4096 > 0x100000', smmu_section)
        test_section = bundle[bundle.index('diff --git a/drivers/NativeUfs/tests/SmmuTakeover.cpp'):]
        self.assertIn('std::array<uint32_t,0x100000/4> r{}', test_section)

    def test_v18_full_config_workflow_and_userland_manifest(self):
        workflow = (DEVICE / '.github/workflows/xnu.yml').read_text(encoding='utf-8')
        manifest = (DEVICE / 'resources/fairlady-userland-resources.json').read_text(encoding='utf-8')
        self.assertIn('Verify full prelink configuration, NativeUfs patches and userland resources', workflow)
        self.assertIn('resources/fairlady-userland-resources.json', workflow)
        # The old v17 probe steps must be gone from the full-config job.
        self.assertNotIn('Verify v17 raw-exit22 mockfs fixture', workflow)
        self.assertNotIn('Build the signed v17 raw-exit22 mockfs root fixture', workflow)
        for needle in ('KernelCache', '21H461', 'f18b4df865405f2a287b84977d7aca745e056d656d9fc9df1662970ce2969de7',
                       '044-76040-038.dmg', '044-76034-038.dmg', 'AMFI', 'trustcache'):
            self.assertIn(needle, manifest)

    def test_display_and_touch_config_manifest(self):
        config = json.loads((DEVICE / 'resources/fairlady-display-touch-config.json').read_text(encoding='utf-8'))
        display = config['display']
        self.assertIn('AA616_P_7_A0020', display['panel_node'])
        self.assertEqual(display['panel']['width'], 1216)
        self.assertEqual(display['panel']['height'], 2640)
        self.assertEqual(display['panel']['panel_type'], 'dsi_cmd_mode')
        self.assertEqual(len(display['timings']), 5)
        touch = config['touch']
        self.assertEqual(touch['chip_name'], 'synaptics-s3910')
        self.assertEqual(touch['resolution'], [1216, 2640])
        self.assertEqual(touch['compatible'], 'synaptics-tcm')
        self.assertIn('do_not_enable_yet', display['config_draft']['fairlady_defconfig'])
        self.assertIn('do_not_add_yet', touch['config_draft']['board_toml'])


if __name__ == '__main__':
    unittest.main()
