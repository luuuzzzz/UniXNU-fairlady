#!/usr/bin/env python3
"""Exercise isolated preparation and cache reuse against a local Git fixture."""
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

    def test_board_enables_upstream_archive_builders(self):
        defconfig = (DEVICE / 'configs/fairlady_defconfig').read_text()
        board = (DEVICE / 'board.toml').read_text()
        self.assertIn('CONFIG_XNU_BUILD_ARCHIVES=y', defconfig)
        # Source-only fairlady has no prelinked Apple HFS+/APFS kexts; mockfs is the
        # in-tree vfs_mountroot-capable diagnostic filesystem and needs its archive builder.
        for option in ('CONFIG_XNU_SOURCE_MOCKFS=y', 'CONFIG_XNU_ARMCPU=y', 'CONFIG_XNU_SOURCE_PTHREAD=y'):
            self.assertIn(option, defconfig)
        self.assertIn('"build-mockfs-fixture.py"', board)

    def test_source_only_amfi_guard_is_bundled(self):
        bundle = (DEVICE / 'patches/unixnu-source-kernel.patch').read_text(encoding='utf-8')
        self.assertIn('patches/xnu/zzzzzz-fairlady-amfi-null-guard.patch', bundle)
        self.assertIn('if (amfi == NULL) {', bundle)
        self.assertIn('CODE SIGNING: AMFI bridge absent, skipping entitlement acceleration', bundle)

    def test_v17_raw_exit22_fixture_trace_and_trustcache_contract(self):
        source = (DEVICE / 'tools/fairlady-userland-probe.S').read_text(encoding='utf-8')
        builder = (DEVICE / 'tools/build-fairlady-observable-fixture.py').read_text(encoding='utf-8')
        workflow = (DEVICE / '.github/workflows/xnu.yml').read_text(encoding='utf-8')
        payload = (DEVICE / 'tools/build-fairlady-payload.py').read_text(encoding='utf-8')
        boot_progress = (DEVICE / 'drivers/BootProgress/BootProgress.c').read_text(encoding='utf-8')
        bundle = (DEVICE / 'patches/unixnu-source-kernel.patch').read_text(encoding='utf-8')
        # v17 entry performs exit(22) directly, with no libc/write/open/console dependency.
        for needle in ('V17-EL0-EXIT-22', 'mov x0, #22', 'mov x16, #1', 'svc #0x80', 'brk #0x17'):
            self.assertIn(needle, source)
        for forbidden in ('/dev/console', 'mov x16, #4', 'mov x16, #5'):
            self.assertNotIn(forbidden, source)
        self.assertIn('V17-EL0-EXIT-22', builder)
        self.assertIn('v17-raw-exit22-mockfs-el0-fixture', builder)
        self.assertIn('trustcache.bundle', builder)
        self.assertIn('trustcache.json', builder)
        self.assertIn('build-fairlady-observable-fixture.py', workflow)
        self.assertIn('Verify v17 raw-exit22 mockfs fixture', workflow)
        self.assertIn('c00280d2300080d2011000d4e00220d4', workflow)
        self.assertIn('--trust-cache', payload)
        self.assertIn('TrustCache', payload)
        # Kernel markers from the trace patch and BootProgress console hooks.
        for needle in ('zzzzzzz-fairlady-userland-return-trace.patch',
                       'v17 load_init_program returned', 'v17 ast_taken_user return_to_user',
                       'v17 ast_taken_user bsd_ast returned', 'v17 thread_exception_return enter'):
            self.assertIn(needle, bundle)
        self.assertIn('zzzzzzz-fairlady-userland-return-trace.patch" "$ROOT/patches/xnu/zzzzzz-fairlady-amfi-null-guard.patch', bundle)
        for needle in ('v17 proc_exit observed', 'v17 EL0 breakpoint (BRK)', 'v17 EL0 abort'):
            self.assertIn(needle, boot_progress)


if __name__ == '__main__':
    unittest.main()
