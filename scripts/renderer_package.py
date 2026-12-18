#!/usr/bin/env python3
"""Bind installed renderer checks to an independently extracted package tree.

The caller must extract/install the supplied package into the supplied root first.
This record does not attest the extraction, signing, hardware or workflow identity.
"""
import argparse
import json
import re
from pathlib import Path, PurePosixPath

from renderer_evidence import INSTALLED_QPAS, installed_file_digest, verify_installed_renderer
from validate_renderer_inventory import read_json


def contained(root, name):
    if not isinstance(name, str) or not name or '\\' in name:
        raise ValueError('Invalid package member')
    relative = PurePosixPath(name)
    if relative.is_absolute() or '..' in relative.parts or relative.as_posix() != name:
        raise ValueError('Invalid package member')
    path = (root / name).resolve(strict=True)
    if not path.is_relative_to(root):
        raise ValueError('Package member escapes root')
    return path


def package_record(artifact, root, launchers, assets, checks, evidence_root, revision, platform, device, qpa):
    root, evidence_root = root.resolve(strict=True), evidence_root.resolve(strict=True)
    if (not root.is_dir() or not evidence_root.is_dir() or not assets or not launchers or
            set(launchers) != set(checks) or device not in ('hardware', 'software') or
            qpa not in INSTALLED_QPAS.get(platform, ())):
        raise ValueError('Package requires assets and matching launcher/check pairs')
    if set(launchers) - {'widget', 'cli'} or 'widget' not in launchers:
        raise ValueError('Invalid package renderer kinds')
    members = {}
    for name, expected in sorted(assets.items()):
        if not re.fullmatch(r'[0-9a-f]{64}', expected):
            raise ValueError('Package asset requires an expected SHA256')
        members[name] = installed_file_digest(contained(root, name))
        if members[name] != expected:
            raise ValueError('Package asset differs from expected identity: ' + name)
    renderers = {}
    for kind in sorted(launchers):
        launcher = contained(root, launchers[kind])
        directory = contained(evidence_root, checks[kind])
        record = verify_installed_renderer(directory, artifact, revision, platform)
        digest = installed_file_digest(launcher)
        if (record['kind'] != 'installed-' + kind + '-check' or record.get('launcher_sha256') != digest or
                record.get('expected_device') != device or record.get('qpa') != qpa):
            raise ValueError('Packaged launcher differs from tested launcher')
        renderers[kind] = dict(launcher=launchers[kind], launcher_sha256=digest,
                               check=checks[kind], record_sha256=installed_file_digest(
                                   directory / ('installed-' + kind + '.json')))
    return dict(schema=1, kind='renderer-package-candidate', accepted=False, revision=revision,
                platform=platform, device=device, qpa=qpa, artifact_sha256=installed_file_digest(artifact),
                assets=members, renderers=renderers)


def pairs(values):
    result = {}
    for value in values:
        key, sep, path = value.partition('=')
        if not sep or key in result or not path:
            raise ValueError('Expected unique kind=relative-path pairs')
        result[key] = path
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('record', 'verify'))
    for name in ('artifact', 'root', 'evidence-root', 'manifest'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--revision', required=True)
    parser.add_argument('--platform', required=True)
    parser.add_argument('--device', choices=('hardware', 'software'), required=True)
    parser.add_argument('--qpa', required=True)
    parser.add_argument('--launcher', action='append', required=True)
    parser.add_argument('--asset', action='append', required=True)
    parser.add_argument('--check', action='append', required=True)
    args = parser.parse_args()
    try:
        record = package_record(args.artifact, args.root, pairs(args.launcher), pairs(args.asset),
                                pairs(args.check), args.evidence_root, args.revision, args.platform, args.device, args.qpa)
        if args.action == 'record':
            args.manifest.write_text(json.dumps(record, indent=2, sort_keys=True) + '\n', encoding='utf-8')
        elif read_json(args.manifest) != record:
            raise ValueError('Package manifest differs from current artifact or evidence')
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, 'Package evidence failed: ' + str(error) + '\n')
    print('Package candidate evidence: PASS')


if __name__ == '__main__':
    main()
