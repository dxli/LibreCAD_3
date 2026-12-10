#!/usr/bin/env python3
"""Install binary-only R1 source dependencies on supported macOS runners."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import urllib.request


MACPORTS_URL = ('https://distfiles.macports.org/MacPorts/'
                'MacPorts-2.12.7-15-Sequoia.pkg')
MACPORTS_SHA256 = '87b2e87ed7adc4aca947b42eb7ff991614cc0edfccb486237f2bbc75f28aae63'
MACPORTS_SIGNER_FINGERPRINT = '9c251361dbc9075ee86f1677e5116cedc8ff3601825dd88a612080bb1673c0ab'
MACPORTS_PREFIX = Path('/opt/local')


def macports_ports(scope, tests):
    ports = ['boost', 'eigen3', 'rapidjson', 'lua54', 'glew', 'glm', 'freetype']
    if scope in ('cli', 'cli-persistence', 'both'):
        ports.append('glfw')
    if tests:
        ports.append('gtest')
    return ports


def macports_install_command(scope, tests):
    ports = macports_ports(scope, tests)
    # Boost's default Python variant pulls python313 and OpenSSL. LibreCAD
    # uses pybind11, so keep the binary-only MacPorts graph lean and current.
    ports = [ports[0], '-python313', *ports[1:]]
    return ['/usr/bin/sudo', '-n', str(MACPORTS_PREFIX / 'bin/port'),
            '-N', '-b', 'install', *ports]


def _run(command, timeout=300, **kwargs):
    return subprocess.run(command, check=True, timeout=timeout, **kwargs)


def _lua_paths(port_contents):
    paths = [Path(line.strip()) for line in port_contents.splitlines()
             if line.strip().startswith(str(MACPORTS_PREFIX) + '/')]
    headers = [path.parent for path in paths if path.name == 'lua.h' and '/include/' in str(path)]
    libraries = [path for path in paths if path.name in
                 ('liblua.dylib', 'liblua-5.4.dylib', 'liblua5.4.dylib')]
    if len(set(headers)) != 1 or len(set(libraries)) != 1:
        raise RuntimeError('MacPorts Lua 5.4 did not provide one header and dynamic library')
    return headers[0], libraries[0]


def _install_macports():
    package_name = Path(MACPORTS_URL).name
    with tempfile.TemporaryDirectory(prefix='renderer-r1-macports-') as temp:
        package = Path(temp) / package_name
        with urllib.request.urlopen(MACPORTS_URL, timeout=120) as response, package.open('xb') as out:
            shutil.copyfileobj(response, out)
        digest = hashlib.sha256(package.read_bytes()).hexdigest()
        if digest != MACPORTS_SHA256:
            raise RuntimeError('MacPorts installer SHA-256 mismatch')
        signature = _run(['/usr/sbin/pkgutil', '--check-signature', str(package)],
                         capture_output=True, text=True).stdout
        compact_fingerprint = ''.join(signature.split()).lower()
        if ('Notarization: trusted' not in signature or
                MACPORTS_SIGNER_FINGERPRINT not in compact_fingerprint):
            raise RuntimeError('MacPorts installer signature or notarization mismatch')
        _run(['/usr/bin/sudo', '-n', '/usr/sbin/installer', '-pkg', str(package), '-target', '/'])
    port = str(MACPORTS_PREFIX / 'bin/port')
    _run(['/usr/bin/sudo', '-n', port, '-N', 'sync'])


def _brew_dependencies(scope, tests, output_dir):
    core = ['boost', 'eigen', 'rapidjson', 'lua@5.4', 'glew', 'glm', 'freetype']
    if scope in ('cli', 'cli-persistence', 'both'):
        core.append('glfw')
    if tests:
        core.append('googletest')
    dependencies = _run(['brew', 'deps', '--formula', '--union', '--topological', *core],
                        capture_output=True, text=True).stdout
    for formula in dependencies.splitlines():
        if formula:
            _run(['brew', 'install', '--formula', '--force-bottle', '--ignore-dependencies', formula])
    _run(['brew', 'install', '--formula', '--force-bottle', '--ignore-dependencies', *core])
    installed = _run(['brew', 'info', '--json=v2', '--installed'], capture_output=True, text=True).stdout
    (output_dir / 'homebrew-packages.json').write_text(installed, encoding='utf-8')
    root = Path(_run(['brew', '--prefix', 'lua@5.4'], capture_output=True, text=True).stdout.strip())
    return root / 'include/lua5.4', root / 'lib/liblua.dylib', Path(
        _run(['brew', '--prefix'], capture_output=True, text=True).stdout.strip())


def restore(platform, scope, tests, output_dir, github_env):
    output_dir.mkdir(parents=True, exist_ok=True)
    if platform == 'MAC-X64':
        _install_macports()
        ports = macports_ports(scope, tests)
        _run(macports_install_command(scope, tests))
        contents = _run([str(MACPORTS_PREFIX / 'bin/port'), 'contents', 'lua54'],
                        capture_output=True, text=True).stdout
        lua_include, lua_library = _lua_paths(contents)
        port_version = _run([str(MACPORTS_PREFIX / 'bin/port'), 'version'],
                             capture_output=True, text=True).stdout.strip()
        installed = _run([str(MACPORTS_PREFIX / 'bin/port'), '-q', 'installed'],
                         capture_output=True, text=True).stdout
        (output_dir / 'macports-packages.txt').write_text(installed, encoding='utf-8')
        (output_dir / 'macports-installer.json').write_text(json.dumps({
            'url': MACPORTS_URL,
            'sha256': MACPORTS_SHA256,
            'signer_sha256': MACPORTS_SIGNER_FINGERPRINT,
            'version': port_version,
            'prefix': str(MACPORTS_PREFIX),
            'requested_ports': ports,
            'binary_only': True,
        }, indent=2) + '\n', encoding='utf-8')
        prefix = MACPORTS_PREFIX
    elif platform == 'MAC-ARM64':
        lua_include, lua_library, prefix = _brew_dependencies(scope, tests, output_dir)
        if not lua_include.joinpath('lua.h').is_file():
            raise RuntimeError('Homebrew Lua 5.4 headers are missing')
    else:
        raise ValueError('Unsupported macOS R1 platform: ' + platform)
    if not lua_include.joinpath('lua.h').is_file() or not lua_library.is_file():
        raise RuntimeError('Lua 5.4 headers or library are missing')
    with github_env.open('a', encoding='utf-8') as env:
        env.write(f'R1_LUA_INCLUDE={lua_include}\nR1_LUA_LIBRARY={lua_library}\nR1_MAC_PREFIX={prefix}\n')
        if platform == 'MAC-X64':
            env.write('PKG_CONFIG_LIBDIR=/opt/local/lib/pkgconfig:/opt/local/share/pkgconfig\n')
    if platform == 'MAC-X64':
        with Path(os.environ['GITHUB_PATH']).open('a', encoding='utf-8') as path:
            path.write('/opt/local/bin\n')


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--platform', required=True, choices=('MAC-X64', 'MAC-ARM64'))
    parser.add_argument('--scope', required=True,
                        choices=('libraries', 'cli', 'cli-persistence', 'ui', 'both'))
    parser.add_argument('--tests', required=True, choices=('ON', 'OFF'))
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--github-env', type=Path, default=Path(os.environ['GITHUB_ENV']))
    args = parser.parse_args()
    restore(args.platform, args.scope, args.tests == 'ON', args.output_dir, args.github_env)


if __name__ == '__main__':
    main()
