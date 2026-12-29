"""Protect existing installations when configuring a contributor's build."""
import os
from pathlib import Path
import time
import plistlib
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from install_desktop import (BUNDLE_ID, PRODUCTION_CLOUD_ORIGINS, InstalledAppRunning, PrebuiltRejected,
                             build_for_install, check_prebuilt, close_for_replacement,
                             ensure_closed, entry_point, roll_back,
                             main, minimum_macos, validate_install_destination, version_tuple)


class InstallDestinationTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.bundle = Path(self.directory.name) / "Neden.app"

    def installed_bundle(self, identifier=BUNDLE_ID):
        contents = self.bundle / "Contents"
        contents.mkdir(parents=True)
        (contents / "Info.plist").write_bytes(plistlib.dumps({"CFBundleIdentifier": identifier}))

    def test_new_ad_hoc_install_needs_no_existing_certificate(self):
        validate_install_destination(self.bundle, "-")

    def test_certificate_signed_install_cannot_be_downgraded_to_ad_hoc(self):
        self.installed_bundle()
        with patch('install_desktop.subprocess.run', return_value=subprocess.CompletedProcess(
                [], 0, stderr='Authority=Apple Development: Example\n')):
            with self.assertRaisesRegex(SystemExit, 'signing certificate'):
                validate_install_destination(self.bundle, "-")
            validate_install_destination(self.bundle, "Apple Development: Example")

    def test_ad_hoc_install_can_be_updated(self):
        self.installed_bundle()
        with patch('install_desktop.subprocess.run', return_value=subprocess.CompletedProcess(
                [], 0, stderr='Signature=adhoc\n')):
            validate_install_destination(self.bundle, "-")

    def test_another_app_is_never_replaced(self):
        self.installed_bundle('org.example.other-app')
        with self.assertRaisesRegex(SystemExit, 'Another application'):
            validate_install_destination(self.bundle, "-")

    def test_symlink_and_non_bundle_destinations_are_rejected(self):
        self.bundle.symlink_to(Path(self.directory.name) / 'Elsewhere.app')
        for destination in (self.bundle, Path(self.directory.name)):
            with self.assertRaisesRegex(SystemExit, 'app bundle path'):
                validate_install_destination(destination, "-")


class InstallBuildOriginTests(unittest.TestCase):
    def test_build_overrides_a_staging_cache_and_refuses_to_package_it(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache = root / "build/desktop/CMakeCache.txt"
            cache.parent.mkdir(parents=True)
            cache.write_text("NEDEN_CLOUD_API_ORIGIN:STRING=https://staging.example\n"
                             "NEDEN_CLOUD_WEBSITE_ORIGIN:STRING=https://staging.example\n")
            with patch("install_desktop.ROOT", root), patch("install_desktop.run") as run:
                with self.assertRaisesRegex(SystemExit, "production origins"):
                    build_for_install()
                self.assertEqual(run.call_count, 1)
                self.assertEqual(run.call_args.args, ("sh", root / "scripts/desktop.sh", "test"))
                self.assertEqual(
                    {name: run.call_args.kwargs["env"][name] for name in PRODUCTION_CLOUD_ORIGINS},
                    PRODUCTION_CLOUD_ORIGINS,
                )
                cache.write_text("".join(f"{name}:STRING={url}\n" for name, url in PRODUCTION_CLOUD_ORIGINS.items()))
                build_for_install()
                self.assertEqual(run.call_args.args[-1], "NedenQt_qmllint")


class PrebuiltBundleTests(unittest.TestCase):
    """A package built on another Mac is installed only for the exact revision checked out here."""

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        root = Path(self.directory.name)
        self.repository = root / 'checkout'
        self.repository.mkdir()
        self.git('init', '--quiet')
        self.older = self.commit('first')
        self.head = self.commit('second')
        self.bundle = root / 'Neden.app'
        patcher = patch('install_desktop.minimum_macos', return_value=(27, 0))
        self.minimum = patcher.start()
        self.addCleanup(patcher.stop)
        signature = patch('install_desktop.signature_intact', return_value=True)
        self.signature = signature.start()
        self.addCleanup(signature.stop)

    def git(self, *arguments):
        return subprocess.check_output(['git', '-c', 'user.name=Test', '-c', 'user.email=test@example.com',
                                        *arguments], cwd=self.repository, text=True).strip()

    def commit(self, message):
        self.git('commit', '--quiet', '--allow-empty', '-m', message)
        return self.git('rev-parse', '--short', 'HEAD')

    def packaged(self, revision, identifier=BUNDLE_ID):
        contents = self.bundle / 'Contents'
        contents.mkdir(parents=True, exist_ok=True)
        (contents / 'Info.plist').write_bytes(plistlib.dumps(
            {'CFBundleIdentifier': identifier, 'NedenSourceRevision': revision}))

    def check(self, host_version=(27, 3)):
        return check_prebuilt(self.bundle, repository=self.repository, host_version=host_version)

    def test_package_from_the_checked_out_revision_is_accepted(self):
        self.packaged(self.head)
        self.assertEqual(self.check(), self.head)

    def test_package_from_another_or_unknown_revision_is_rejected(self):
        for revision in (self.older, 'abcdef1'):
            self.packaged(revision)
            with self.assertRaisesRegex(PrebuiltRejected, 'Prebuilt app is from'):
                self.check()

    def test_package_from_uncommitted_work_is_rejected(self):
        for revision in (f'{self.head}-dirty', ''):
            self.packaged(revision)
            with self.assertRaisesRegex(SystemExit, 'no clean source revision'):
                self.check()

    def test_incomplete_or_changed_copy_is_rejected(self):
        self.packaged(self.head)
        self.signature.return_value = False
        with self.assertRaisesRegex(PrebuiltRejected, 'incomplete or changed'):
            self.check()

    def test_bare_major_version_equals_its_point_zero(self):
        self.packaged(self.head)
        self.minimum.return_value = version_tuple('27.0')
        self.assertEqual(self.check(host_version=version_tuple('27')), self.head)

    def test_another_app_is_rejected(self):
        self.packaged(self.head, 'org.example.other-app')
        with self.assertRaisesRegex(SystemExit, 'is not Neden'):
            self.check()

    def test_missing_bundle_is_rejected(self):
        with self.assertRaisesRegex(SystemExit, 'not a packaged Neden app'):
            self.check()

    def test_package_that_needs_a_newer_macos_is_rejected(self):
        self.packaged(self.head)
        self.minimum.return_value = (27, 4)
        with self.assertRaisesRegex(SystemExit, 'needs macOS 27.4'):
            self.check(host_version=(27, 3))
        self.assertEqual(self.check(host_version=(27, 4)), self.head)


class MinimumMacosTests(unittest.TestCase):
    def test_highest_requirement_across_binaries_wins(self):
        reports = {'a': '      cmd LC_BUILD_VERSION\n    minos 26.0\n      sdk 27.2\n',
                   'b': '      cmd LC_BUILD_VERSION\n    minos 27.2\n      sdk 27.2\n'}
        with patch('install_desktop.binaries', return_value=[Path(name) for name in reports]), \
                patch('install_desktop.subprocess.check_output', side_effect=lambda command, text: reports[command[-1]]):
            self.assertEqual(minimum_macos(Path('Neden.app')), (27, 2))

    def test_legacy_minimum_version_command_counts(self):
        reports = {'a': '      cmd LC_BUILD_VERSION\n    minos 27.2\n',
                   'b': '      cmd LC_VERSION_MIN_MACOSX\n  cmdsize 16\n  version 27.5\n      sdk 27.5\n'
                        '      cmd LC_SOURCE_VERSION\n  version 99.0\n'}
        with patch('install_desktop.binaries', return_value=[Path(name) for name in reports]), \
                patch('install_desktop.subprocess.check_output', side_effect=lambda command, text: reports[command[-1]]):
            self.assertEqual(minimum_macos(Path('Neden.app')), (27, 5))


class InstallFlowTests(unittest.TestCase):
    def test_normal_install_reads_the_signing_identity_after_the_build(self):
        calls = []
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        cache = root / "build/desktop/CMakeCache.txt"
        cache.parent.mkdir(parents=True)
        cache.write_text("".join(f"{name}:STRING={origin}\n" for name, origin in PRODUCTION_CLOUD_ORIGINS.items()))
        with patch('install_desktop.ROOT', root), \
                patch('install_desktop.sys.platform', 'darwin'), \
                patch('install_desktop.sys.argv', ['install_desktop.py', '--no-launch', '--destination', '/tmp/x/Neden.app']), \
                patch('install_desktop.run', side_effect=lambda *command, **options: calls.append(str(command[0]))), \
                patch('install_desktop.local_signing_identity', side_effect=lambda: calls.append('identity') or 'Example'), \
                patch('install_desktop.validate_install_destination', side_effect=SystemExit('stop')):
            with self.assertRaisesRegex(SystemExit, 'stop'):
                main()
        self.assertEqual(calls, ['sh', 'cmake', 'identity'])

    def test_open_app_is_left_running_under_no_quit(self):
        with patch('install_desktop.running_pids', return_value=[123]):
            with self.assertRaisesRegex(InstalledAppRunning, 'left running'):
                ensure_closed(Path('/Applications/Neden.app'))
        with patch('install_desktop.running_pids', return_value=[]):
            ensure_closed(Path('/Applications/Neden.app'))

    def test_prebuilt_without_a_configured_build_is_rejected_so_the_caller_builds(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        with patch('install_desktop.sys.platform', 'darwin'), patch('install_desktop.ROOT', Path(directory.name)), \
                patch('install_desktop.sys.argv', ['install_desktop.py', '--no-launch', '--prebuilt', '/tmp/Neden.app']), \
                patch('install_desktop.check_prebuilt', side_effect=AssertionError('checked the package')):
            with self.assertRaisesRegex(PrebuiltRejected, 'no configured build'):
                main()

    def test_no_quit_never_quits_before_replacing(self):
        stop = patch('install_desktop.stop_installed_app', side_effect=AssertionError('quit the app'))
        with stop, patch('install_desktop.running_pids', return_value=[123]):
            with self.assertRaises(InstalledAppRunning):
                close_for_replacement(Path('/Applications/Neden.app'), no_quit=True)
        with stop, patch('install_desktop.running_pids', return_value=[]):
            close_for_replacement(Path('/Applications/Neden.app'), no_quit=True)
        with patch('install_desktop.stop_installed_app') as quit_app:
            close_for_replacement(Path('/Applications/Neden.app'), no_quit=False)
            quit_app.assert_called_once()

    def rollback_bundles(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        destination, backup = root / 'Neden.app', root / 'update/Previous.app'
        for bundle, label in ((destination, 'new'), (backup, 'old')):
            bundle.mkdir(parents=True)
            (bundle / 'label').write_text(label)
        return root, destination, backup

    def test_no_quit_rollback_leaves_an_opened_copy_and_keeps_the_previous_app(self):
        root, destination, backup = self.rollback_bundles()
        with patch('install_desktop.stop_installed_app', side_effect=AssertionError('quit the app')), \
                patch('install_desktop.running_pids', return_value=[123]), patch('install_desktop.sys.stderr'):
            roll_back(destination, backup, no_quit=True)
        self.assertEqual((destination / 'label').read_text(), 'new')
        kept = [path for path in root.iterdir() if path.name.startswith('Neden (previous')]
        self.assertEqual([(path / 'label').read_text() for path in kept], ['old'])

    def test_rollback_restores_the_previous_app(self):
        for no_quit in (True, False):
            root, destination, backup = self.rollback_bundles()
            with patch('install_desktop.stop_installed_app') as quit_app, \
                    patch('install_desktop.running_pids', return_value=[]):
                roll_back(destination, backup, no_quit=no_quit)
            self.assertEqual((destination / 'label').read_text(), 'old')
            self.assertEqual(quit_app.called, not no_quit)

    def test_no_quit_install_flow_never_calls_the_quit_helper(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        (root / 'build/desktop').mkdir(parents=True)
        (root / 'build/desktop/CMakeCache.txt').write_text('NEDEN_SIGNING_IDENTITY:STRING=Example\n')
        destination = root / 'Applications/Neden.app'
        (destination / 'Contents').mkdir(parents=True)
        (destination / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': BUNDLE_ID}))
        (destination / 'label').write_text('old')

        def run(*command):
            command = [str(part) for part in command]
            if command[0] == 'ditto':
                Path(command[2]).mkdir(parents=True)
                (Path(command[2]) / 'label').write_text('new')
            if command[0].endswith('lsregister'):
                raise subprocess.CalledProcessError(1, command)
        # Closed for every check before the swap; opened by someone once the new copy is in place.
        opened = {'now': False}
        def running(bundle):
            return [123] if opened['now'] else []
        def verify(*command):
            if command[-1] == destination:
                opened['now'] = True
            return run(*command)

        with patch('install_desktop.sys.platform', 'darwin'), patch('install_desktop.ROOT', root), \
                patch('install_desktop.sys.argv', ['install_desktop.py', '--no-launch', '--no-quit',
                                                   '--prebuilt', str(root / 'Neden.app'), '--destination', str(destination)]), \
                patch('install_desktop.check_prebuilt', return_value='abc1234'), patch('install_desktop.sign_bundle'), \
                patch('install_desktop.validate_install_destination'), patch('install_desktop.run', side_effect=verify), \
                patch('install_desktop.running_pids', side_effect=running), patch('install_desktop.sys.stderr'), \
                patch('install_desktop.stop_installed_app', side_effect=AssertionError('quit the app')):
            with self.assertRaises(subprocess.CalledProcessError):
                main()
        self.assertEqual((destination / 'label').read_text(), 'new')
        kept = [path for path in destination.parent.iterdir() if path.name.startswith('Neden (previous')]
        self.assertEqual([(path / 'label').read_text() for path in kept], ['old'])

    def test_install_refreshes_bundle_mtime_before_lsregister(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        (root / 'build/desktop').mkdir(parents=True)
        (root / 'build/desktop/CMakeCache.txt').write_text('NEDEN_SIGNING_IDENTITY:STRING=Example\n')
        destination = root / 'Applications/Neden.app'
        (destination / 'Contents').mkdir(parents=True)
        (destination / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': BUNDLE_ID}))
        old_mtime = 1577836800  # 2020-01-01T00:00:00Z
        observed_mtimes = []

        def run(*command):
            command = [str(part) for part in command]
            if command[0] == 'ditto':
                target = Path(command[2])
                target.mkdir(parents=True)
                os.utime(target, (old_mtime, old_mtime))
            if command[0].endswith('lsregister'):
                observed_mtimes.append(destination.stat().st_mtime)

        before = time.time() - 1
        with patch('install_desktop.sys.platform', 'darwin'), patch('install_desktop.ROOT', root), \
                patch('install_desktop.sys.argv', ['install_desktop.py', '--no-launch', '--no-quit',
                                                   '--prebuilt', str(root / 'Neden.app'), '--destination', str(destination)]), \
                patch('install_desktop.check_prebuilt', return_value='abc1234'), patch('install_desktop.sign_bundle'), \
                patch('install_desktop.validate_install_destination'), patch('install_desktop.run', side_effect=run), \
                patch('install_desktop.running_pids', return_value=[]):
            main()
        self.assertEqual(len(observed_mtimes), 1)
        self.assertGreaterEqual(observed_mtimes[0], before)

    def test_rejected_package_and_open_app_have_their_own_exit_status(self):
        for error, status in ((PrebuiltRejected('rejected'), 4), (InstalledAppRunning('open'), 3)):
            with patch('install_desktop.main', side_effect=error), patch('install_desktop.sys.stderr'):
                self.assertEqual(entry_point(), status)


if __name__ == '__main__':
    unittest.main()
