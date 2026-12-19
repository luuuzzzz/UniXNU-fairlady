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

    def test_board_declares_ios26_source_only_configuration(self):
        defconfig = (DEVICE / 'configs/fairlady_defconfig').read_text()
        board = (DEVICE / 'board.toml').read_text()
        for option in (
            'CONFIG_XNU_BUILD_ARCHIVES=y',
            'CONFIG_XNU_CRYPTO_BOOTSTRAP="source"',
            'CONFIG_XNU_NATIVE_UFS=y',
            'CONFIG_XNU_TRUST_CACHE_RUNTIME=y',
            'CONFIG_XNU_BOOT_PROGRESS=y',
            'CONFIG_XNU_EARLY_BOOT_PROGRESS=y',
            'CONFIG_XNU_SOURCE_CORECRYPTO14=y',
            'CONFIG_XNU_SOURCE_PTHREAD=y',
            'CONFIG_XNU_ARM_DT_PLATFORM=y',
            'CONFIG_XNU_ARMCPU=y',
        ):
            self.assertIn(option, defconfig)
        self.assertNotIn('CONFIG_XNU_SOURCE_MOCKFS=y', defconfig)
        self.assertNotIn('CONFIG_XNU_CRYPTO_BOOTSTRAP="prelinked"', defconfig)
        self.assertIn('"os_profile" = "ios-26.6.2-23G90"', board)
        self.assertIn('"version" = "26.6.2"', board)
        self.assertIn('"build" = "23G90"', board)
        self.assertIn('"product" = "iPhone18,3"', board)
        self.assertIn('"device_class" = "v57ap"', board)
        self.assertIn('"source_only" = true', board)
        self.assertNotIn('["kernel"."prelink"]', board)
        self.assertNotIn('"build" = "21H461"', board)
        self.assertNotIn('iPad_Pro_HFR_17.7.11_21H461', board)
        self.assertNotIn('f18b4df865405f2a287b84977d7aca745e056d656d9fc9df1662970ce2969de7', board)
        self.assertIn('"build-arm-platform.py"', board)
        self.assertNotIn('build-mockfs-fixture.py', board)
        self.assertIn('["ipsw"."sha256"]', board)
        self.assertIn('"kernelcache.release.v57" = "ca27ef86c6153f2dc1639fbdb7713ae3fef66b90f8466ac73fa4f6c6a4ce1da7"', board)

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

    def test_ios26_workflow_and_userland_manifest(self):
        workflow = (DEVICE / '.github/workflows/xnu.yml').read_text(encoding='utf-8')
        manifest = (DEVICE / 'resources/fairlady-userland-resources.json').read_text(encoding='utf-8')
        recipe = json.loads((DEVICE / 'resources/fairlady-ios26-recipe.json').read_text(encoding='utf-8'))
        self.assertIn('Verify reference XNU 12377.121.6 source target (fail closed)', workflow)
        self.assertIn('Verify iOS 26.6.2 target resources, NativeUfs patches and payload contract', workflow)
        self.assertIn('resources/fairlady-userland-resources.json', workflow)
        self.assertNotIn("board['ipsw']['build'] == '21H461'", workflow)
        self.assertNotIn('iPad_Pro_HFR_17.7.11_21H461', workflow)
        for needle in ('iPhone18,3', '26.6.2', '23G90', 'v57ap', '094-96558-090.dmg.aea',
                       '094-95851-092.dmg.aea', '094-96441-094.dmg', 'a17cd978b8c20c5a1099d2bbd5a142e5cbc80f36fc85a6676d4b7fa9ea7d6165'):
            self.assertIn(needle, manifest)
        self.assertIs(recipe['prelink']['native_apple_kext_prelink'], False)
        self.assertIsNone(recipe['packing_parameters']['packed_data_ramdisk'])
        self.assertIsNone(recipe['packing_parameters']['size_mib'])
        self.assertIn('not present in the iOS 26.6.2 reference recipe', recipe['packing_parameters']['value_status'])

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
