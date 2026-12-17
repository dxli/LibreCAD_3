"""CPU-only checks for the pinned Windows WGL inputs."""
import hashlib
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import restore_renderer_mesa_windows as mesa


def fixture_dll():
    raw = bytearray(256)
    raw[:2] = b'MZ'
    struct.pack_into('<I', raw, 60, 128)
    raw[128:132] = b'PE\0\0'
    struct.pack_into('<H', raw, 132, 0x8664)
    struct.pack_into('<H', raw, 150, 0x2022)
    struct.pack_into('<H', raw, 152, 0x20b)
    return bytes(raw)


class MesaRestoreTests(unittest.TestCase):
    def test_pinned_provider_and_reject_changed_inputs(self):
        pin = mesa.checked_pin()
        self.assertEqual(mesa.FILES, set(pin['files']))
        with tempfile.TemporaryDirectory() as temp:
            prefix = Path(temp)
            raw = fixture_dll()
            files = {name: dict(bytes=len(raw), sha256=hashlib.sha256(raw).hexdigest())
                     for name in mesa.FILES}
            for name in files:
                (prefix / name).write_bytes(raw)
            mesa.verify(prefix, dict(files=files))
            (prefix / 'opengl32.dll').write_bytes(raw[:-1])
            with self.assertRaisesRegex(ValueError, 'changed'):
                mesa.verify(prefix, dict(files=files))

    def test_restore_checks_archive_before_extraction(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            archive = root / 'archive.7z'
            archive.write_bytes(b'wrong archive')
            with patch.object(mesa.subprocess, 'run') as extract:
                with self.assertRaisesRegex(ValueError, 'archive size/hash'):
                    mesa.restore(archive, root / 'destination')
                extract.assert_not_called()
            self.assertFalse((root / 'destination').exists())
