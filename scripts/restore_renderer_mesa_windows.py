#!/usr/bin/env python3
"""Restore pinned Mesa WGL DLLs for the Windows legacy source smoke."""
import argparse
import json
import shutil
import subprocess
import tempfile
import urllib.request
from pathlib import Path

from restore_renderer_swiftshader_windows import digest, pe_x64, unique_object

PIN = Path(__file__).resolve().parents[1] / 'lcrenderer/rhi/providers/mesa-windows-x64.json'
FILES = {'opengl32.dll', 'libgallium_wgl.dll'}


def checked_pin():
    pin = json.loads(PIN.read_bytes(), object_pairs_hook=unique_object)
    if (pin['format'] != 'librecad-legacy-ci-provider-v1' or pin['version'] != '26.3.1' or
            set(pin['files']) != FILES or
            pin['archive']['url'] != 'https://github.com/pal1000/mesa-dist-win/releases/download/26.3.1/mesa3d-26.3.1-release-msvc.7z'):
        raise ValueError('Unexpected Mesa provider pin')
    return pin


def verify(prefix, pin):
    if prefix.is_symlink() or {p.name for p in prefix.iterdir()} != FILES:
        raise ValueError('Unexpected Mesa provider contents')
    for name, item in pin['files'].items():
        path = prefix / name
        if path.is_symlink() or path.stat().st_size != item['bytes'] or digest(path) != item['sha256']:
            raise ValueError('Mesa provider changed: ' + name)
        pe_x64(path.read_bytes())


def restore(archive, destination):
    pin = checked_pin()
    item = pin['archive']
    if archive.is_symlink() or archive.stat().st_size != item['bytes'] or digest(archive) != item['sha256']:
        raise ValueError('Mesa archive size/hash mismatch')
    sevenzip = shutil.which('7z') or str(Path(r'C:\Program Files\7-Zip\7z.exe'))
    destination.mkdir()
    for name in sorted(FILES):
        # Stream a single named member, avoiding archive path extraction.
        result = subprocess.run([sevenzip, 'x', '-so', str(archive), 'x64/' + name],
                                check=True, capture_output=True, timeout=120)
        (destination / name).write_bytes(result.stdout)
    verify(destination, pin)
    return dict(evidence_kind='renderer-windows-mesa-source', pin_sha256=digest(PIN),
                archive_sha256=item['sha256'], files=pin['files'])


class HttpsOnly(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, request, fp, code, message, headers, url):
        if not url.startswith('https://'):
            raise ValueError('Mesa download HTTPS downgrade')
        return super().redirect_request(request, fp, code, message, headers, url)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--destination', type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        archive = Path(temp) / 'mesa.7z'
        with urllib.request.build_opener(HttpsOnly()).open(checked_pin()['archive']['url'], timeout=120) as response, archive.open('xb') as out:
            shutil.copyfileobj(response, out)
        print(json.dumps(restore(archive, args.destination), indent=2))


if __name__ == '__main__':
    main()
