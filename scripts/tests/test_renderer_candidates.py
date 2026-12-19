"""Exercise package orchestration with synthetic command results."""
import json
import os
import re
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import renderer_candidates as candidates


class CandidateTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.calls = []
        self.builds = []
        self.report = dict(qpa='xcb', exposed=True, submitted=True, recreated=True, build={'revision': 'a'})
        def step(command, label, expected=0, environment=None):
            self.calls.append((command, label, expected, environment))
            directory = self.root / label
            directory.mkdir()
            (directory / 'stdout.log').write_bytes(b'Python runtime smoke passed:')
            (directory / 'stderr.log').write_bytes(b'Python runtime smoke is unavailable')
            if label.endswith('-widget'):
                (self.root / (label + '.json')).write_text(json.dumps(self.report))
            return directory
        self.candidate = candidates.PackageCandidates(self.root, self.root, self.root, 'LINUX-X64',
            {'WITH_PYTHONSCRIPT': True}, {}, step, lambda build, flags: self.builds.append((build, flags)))

    @patch.object(candidates, 'validate_widget_smoke', return_value={'pixels': 'verified'})
    def test_widget_binds_presentation_and_build(self, validate):
        self.assertEqual({'pixels': 'verified'}, self.candidate.widget('launcher', 'app', 'software', 'xcb', {}))
        self.assertEqual([({'revision': 'a'}, {'WITH_PYTHONSCRIPT': True})], self.builds)
        self.assertIn('--renderer=vulkan', self.calls[0][0])
        self.report['submitted'] = False
        with self.assertRaisesRegex(ValueError, 'presentation'):
            self.candidate.widget('launcher', 'bad', 'software', 'xcb', {})
        self.assertEqual(1, len(self.builds))

    def test_python_checks_both_feature_modes(self):
        self.assertTrue(self.candidate.python_smoke('launcher', 'on', {})['enabled'])
        self.candidate.python = False
        self.assertFalse(self.candidate.python_smoke('launcher', 'off', {})['enabled'])
        self.assertEqual([0, 2], [call[2] for call in self.calls])
        original = self.candidate.step
        def missing(*args, **kwargs):
            directory = original(*args, **kwargs)
            (directory / 'stderr.log').write_bytes(b'')
            return directory
        self.candidate.step = missing
        with self.assertRaisesRegex(ValueError, 'Python'):
            self.candidate.python_smoke('launcher', 'missing', {})

    def test_native_package_routes_reject_wrong_platform(self):
        with self.assertRaisesRegex(ValueError, 'macOS'):
            with patch.object(candidates.sys, 'platform', 'linux'):
                self.candidate.mac_bundle(self.root)
        self.candidate.platform = 'LINUX-ARM64'
        for route in (lambda: self.candidate.appimage(self.root, 'a'*40), lambda: self.candidate.snap(self.root)):
            with self.assertRaisesRegex(ValueError, 'Linux x64'):
                route()

    def test_nsis_smoke_retains_only_pinned_vulkan_provider_and_system_path(self):
        provider = self.root / 'provider'; provider.mkdir()
        manifest = provider / 'vk_swiftshader_icd.json'; manifest.write_text('{}')
        (provider / 'vulkan-1.dll').touch()
        system = self.root / 'Windows'
        self.candidate.environment = dict(PATH='untrusted', VK_DRIVER_FILES=str(manifest))
        def step(command, label, expected=0, environment=None):
            if label == 'nsis-create':
                (self.root / 'nsis/installer.exe').write_bytes(b'installer')
            elif label == 'nsis-install':
                launcher = self.root / 'LibreCAD installed Ω/bin/librecad.exe'
                launcher.parent.mkdir(parents=True); launcher.write_bytes(b'launcher')
            return self.root
        def widget(launcher, name, device, qpa, environment):
            self.assertEqual(str(manifest.resolve()), environment['VK_DRIVER_FILES'])
            self.assertEqual([str(provider.resolve()), str(system / 'System32'), str(system)],
                             environment['PATH'].split(os.pathsep))
            return {'pixels': 'verified'}
        self.candidate.step = step
        self.candidate.widget = widget
        self.candidate.python_smoke = lambda *args: {'enabled': True}
        with patch.dict(os.environ, SystemRoot=str(system), VK_DRIVER_FILES=str(manifest)), \
             patch.object(candidates.sys, 'platform', 'win32'), \
             patch.object(candidates.shutil, 'which', return_value='tool'):
            self.candidate.nsis()

    def test_bundle_uses_selected_provider_library_directory(self):
        provider = self.root / 'provider'; (provider / 'lib').mkdir(parents=True)
        self.candidate.platform = 'MAC-ARM64'
        self.candidate.bundle_smoke = lambda *args: {'accepted': False}
        with patch.object(candidates.sys, 'platform', 'darwin'), \
             patch.dict(os.environ, R1_MAC_PREFIX=str(provider)):
            self.candidate.mac_bundle(self.root)
        env = self.calls[0][3]
        self.assertEqual(str((provider / 'lib').resolve()), env['LIBRECAD_BUNDLE_LIBRARY_DIR'])
        with patch.object(candidates.sys, 'platform', 'darwin'), \
             patch.dict(os.environ, R1_MAC_PREFIX=str(self.root / 'missing')):
            with self.assertRaisesRegex(ValueError, 'provider library directory'):
                self.candidate.mac_bundle(self.root)

    def test_workflow_routes_packages_from_original_scope(self):
        workflow = (Path(__file__).resolve().parents[2] / '.github/workflows/renderer-source-profile.yml').read_text()
        for platform, flag in [('LINUX-X64', '--host-appimage'), ('WIN-X64', '--host-nsis')]:
            condition = "scope=='ui' and profile.startswith('rhi') and platform=='" + platform + "'"
            self.assertIn(condition, workflow)
            self.assertIn(flag, workflow)
        self.assertIn("command+=['--host-snap']", workflow)

    def test_appimage_tool_pins_are_full_sha256(self):
        script = (Path(__file__).resolve().parents[2] /
                  'scripts/ubuntu-install/createRendererAppImage.sh').read_text()
        pins = re.findall(r"'([0-9a-f]{60,70})'", script)
        self.assertEqual(3, len(pins))
        self.assertTrue(all(len(pin) == 64 for pin in pins))
        self.assertIn('export LDAI_RUNTIME_FILE=', script)
        self.assertIn('export LDAI_OUTPUT=', script)
        icon = Path(__file__).resolve().parents[2] / 'desktop/librecad.png'
        self.assertEqual(b'\x89PNG\r\n\x1a\n', icon.read_bytes()[:8])

    def test_snap_uses_host_runtime_closure(self):
        root = Path(__file__).resolve().parents[2] / 'scripts/ubuntu-install'
        script = (root / 'createRendererSnap.sh').read_text()
        packages = (root / 'renderer-snap/runtime-packages.txt').read_text().splitlines()
        self.assertEqual(len(packages), len(set(packages)))
        self.assertIn('libqt6core6t64', packages)
        self.assertIn('mesa-vulkan-drivers', packages)
        self.assertIn('libpython3.14', packages)
        self.assertIn('--download-only', script)
        self.assertIn('dpkg-deb -x', script)
        self.assertIn('libc6|libc-bin)', script)
        self.assertNotIn('stage-packages:', (root / 'renderer-snap/snapcraft.yaml').read_text())

    def test_upload_keeps_packages_without_staging_trees(self):
        workflow = (Path(__file__).resolve().parents[2] / '.github/workflows/renderer-source-profile.yml').read_text()
        for pattern in ('appimage/*.AppImage', 'snap-project/*.snap', '*-widget.png',
                        '!build-r1/**/appimage/AppDir/**', '!build-r1/**/appimage/tools/**',
                        '!build-r1/**/snap-project/payload/**', '!build-r1/**/snap-project/parts/**',
                        '!build-r1/**/snap-project/stage/**', '!build-r1/**/snap-project/prime/**'):
            self.assertIn(pattern, workflow)


if __name__ == '__main__':
    unittest.main()
