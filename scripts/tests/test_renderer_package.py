"""Package binding tests use synthetic files and independently checked smoke records."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import renderer_package as package
from renderer_evidence import installed_file_digest


class PackageBindingTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.tree = self.root / 'tree'
        self.tree.mkdir()
        self.evidence = self.root / 'evidence'
        (self.evidence / 'widget').mkdir(parents=True)
        self.artifact = self.root / 'package'
        self.artifact.write_bytes(b'package')
        (self.tree / 'app').write_bytes(b'launcher')
        (self.tree / 'font').write_bytes(b'font')
        (self.evidence / 'widget/installed-widget.json').write_text('{}')
        self.record = dict(kind='installed-widget-check', expected_device='hardware', qpa='cocoa',
                           launcher_sha256=installed_file_digest(self.tree / 'app'))
        self.verify = patch.object(package, 'verify_installed_renderer', return_value=self.record)
        self.verify.start()
        self.addCleanup(self.verify.stop)

    def candidate(self, **changes):
        args = dict(artifact=self.artifact, root=self.tree, launchers={'widget': 'app'},
                    assets={'font': installed_file_digest(self.tree / 'font')},
                    checks={'widget': 'widget'}, evidence_root=self.evidence,
                    revision='a' * 40, platform='MAC-ARM64', device='hardware', qpa='cocoa')
        args.update(changes)
        return package.package_record(**args)

    def test_binds_bytes_and_rejects_different_launcher(self):
        before = self.candidate()
        self.assertFalse(before['accepted'])
        (self.tree / 'font').write_bytes(b'other font')
        with self.assertRaisesRegex(ValueError, 'asset differs'):
            self.candidate(assets={'font': before['assets']['font']})
        self.assertNotEqual(before, self.candidate())
        (self.tree / 'app').write_bytes(b'other launcher')
        with self.assertRaisesRegex(ValueError, 'launcher differs'):
            self.candidate()

    def test_rejects_missing_ambiguous_and_escaping_members(self):
        for changes in (dict(assets={}), dict(assets={'../package': 'a'*64}),
                        dict(assets={'/font': 'a'*64}), dict(device='virtual'), dict(qpa='offscreen'),
                        dict(checks={}), dict(launchers={'cli': 'app'})):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                self.candidate(**changes)
        (self.tree / 'outside').symlink_to(self.artifact)
        with self.assertRaisesRegex(ValueError, 'escapes'):
            self.candidate(assets={'outside': 'a'*64})
        with self.assertRaises(ValueError):
            package.pairs(['widget=one', 'widget=two'])


if __name__ == '__main__':
    unittest.main()
