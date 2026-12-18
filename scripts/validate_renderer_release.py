#!/usr/bin/env python3
"""Validate trusted GitHub renderer receipts for a release candidate.

Run only from a protected workflow using a reviewed policy from the protected
revision. A passing result is evidence for that caller; it grants no credentials
and does not publish anything.
"""
import argparse
import hashlib
import json
import math
import re
import subprocess
import tempfile
import zipfile
from pathlib import Path, PurePosixPath

from renderer_evidence import validate_production_device
from validate_renderer_inventory import _json_bytes, read_json

PLATFORMS = ('LINUX-X64', 'LINUX-ARM64', 'WIN-X64', 'MAC-ARM64', 'MAC-X64')
ROLES = ('source', 'package', 'hardware')
PACKAGES = {'LINUX-X64': {'install', 'appimage', 'snap'}, 'LINUX-ARM64': {'install'},
            'WIN-X64': {'nsis'}, 'MAC-ARM64': {'bundle'}, 'MAC-X64': {'bundle'}}
WORKLOADS = {'mixed-warm', 'mixed-cold', 'asset-heavy', 'lifecycle', 'idle'}
SOURCE_CHECKS = {'options', 'cpu', 'offscreen', 'widget', 'cli', 'python-on', 'python-off', 'cleanup'}
PACKAGE_CHECKS = {'offscreen', 'widget', 'python-on', 'python-off', 'assets', 'closure', 'relocation'}
HARDWARE_CHECKS = {'offscreen', 'widget', 'recovery', 'lifecycle', 'session'}
MIN_SAMPLES = {'mixed-warm': 600, 'mixed-cold': 30, 'asset-heavy': 600, 'lifecycle': 200, 'idle': 1}
SHA = re.compile(r'[0-9a-f]{40}')
HASH = re.compile(r'[0-9a-f]{64}')
MAX_RECEIPT = 2 * 1024 * 1024


def require(condition, message):
    if not condition:
        raise ValueError(message)


def api(path, output=None):
    if output is None:
        return json.loads(subprocess.check_output(['gh', 'api', path], timeout=120))
    subprocess.run(['gh', 'api', path], stdout=output, check=True, timeout=300)


def file_hash(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def member(archive, name):
    require(isinstance(name, str) and name and '\\' not in name and
            not PurePosixPath(name).is_absolute() and '..' not in PurePosixPath(name).parts and
            PurePosixPath(name).as_posix() == name, 'Invalid receipt member')
    matches = [info for info in archive.infolist() if info.filename == name]
    require(len(matches) == 1 and not matches[0].is_dir(), 'Missing or duplicate receipt member: ' + name)
    return matches[0]


def receipt(archive):
    info = member(archive, 'renderer-receipt.json')
    require(info.file_size <= MAX_RECEIPT, 'Oversized renderer receipt')
    return _json_bytes(archive.read(info))


def archive_hash(archive, name):
    digest = hashlib.sha256()
    with archive.open(member(archive, name)) as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def trusted_archive(repo, branch, revision, role, policy, reference, directory):
    require(type(reference.get('run')) is int and reference['run'] > 0 and
            type(reference.get('artifact')) is int and reference['artifact'] > 0, 'Invalid run or artifact ID')
    run = api(f"repos/{repo}/actions/runs/{reference['run']}")
    require(run.get('repository', {}).get('full_name') == repo and
            run.get('head_repository', {}).get('full_name') == repo and
            run.get('head_sha') == revision and run.get('head_branch') == branch and
            run.get('event') in ('push', 'workflow_dispatch') and
            run.get('path') == policy['workflow'] and run.get('status') == 'completed' and
            run.get('conclusion') == 'success', 'Untrusted or incomplete ' + role + ' run')
    artifact = api(f"repos/{repo}/actions/artifacts/{reference['artifact']}")
    require(artifact.get('name') == policy['artifact'] and artifact.get('expired') is False and
            artifact.get('workflow_run', {}).get('id') == reference['run'] and
            artifact.get('workflow_run', {}).get('head_sha') == revision and
            re.fullmatch(r'sha256:[0-9a-f]{64}', str(artifact.get('digest', ''))),
            'Invalid ' + role + ' artifact metadata')
    path = directory / (role + '.zip')
    with path.open('xb') as stream:
        api(f"repos/{repo}/actions/artifacts/{reference['artifact']}/zip", stream)
    require('sha256:' + file_hash(path) == artifact['digest'], 'Artifact digest mismatch: ' + role)
    return path


def percentile95(values):
    require(isinstance(values, list) and values and all(type(x) in (int, float) and
            math.isfinite(x) and x > 0 for x in values), 'Invalid timing samples')
    return sorted(values)[math.ceil(len(values) * .95) - 1]


def validate_receipts(platform, revision, policy, records, packages):
    for role, record in records.items():
        require(record.get('schema') == 1 and record.get('role') == role and
                record.get('platform') == platform and record.get('revision') == revision and
                record.get('provider') == policy['provider'], 'Receipt identity mismatch: ' + role)
    source_checks = SOURCE_CHECKS - ({'cli'} if platform == 'WIN-X64' else set())
    require(records['source'].get('configuration') == policy['configuration'] and
            records['source'].get('checks_passed') is True and
            source_checks <= set(records['source'].get('checks', [])), 'Source configuration not qualified')
    package, hardware = records['package'], records['hardware']
    require(package.get('checks_passed') is True and hardware.get('checks_passed') is True,
            'Package or hardware checks incomplete')
    require(set(packages) == PACKAGES[platform] and package.get('artifacts') == packages and
            all(isinstance(v, str) and HASH.fullmatch(v) for v in packages.values()),
            'Package payload digest mismatch')
    require(set(package.get('checks', {})) == set(packages) and
            all(PACKAGE_CHECKS <= set(checks) for checks in package['checks'].values()),
            'Incomplete package checks')
    require(set(package.get('signatures', {})) == set(packages) and
            all(policy['signatures'][kind] in ('signed', 'notarized', 'repository-verified') and
                package['signatures'][kind] == policy['signatures'][kind] for kind in packages),
            'Package signing policy mismatch')
    devices = hardware.get('packages')
    require(isinstance(devices, dict) and set(devices) == set(packages), 'Missing hardware package checks')
    budgets = policy['workloads']
    require(isinstance(budgets, dict) and set(budgets) == WORKLOADS, 'Incomplete workload policy')
    for kind, check in devices.items():
        require(check.get('artifact_sha256') == packages[kind] and check.get('checks_passed') is True and
                HARDWARE_CHECKS <= set(check.get('checks', [])),
                'Hardware tested a different or failing package')
        validate_production_device(check.get('device'), platform, 'hardware')
        workloads = check.get('workloads')
        require(isinstance(workloads, dict) and set(workloads) == WORKLOADS, 'Incomplete hardware workloads')
        for name, budget in budgets.items():
            samples = workloads[name]
            count = budget['samples']
            require(type(count) is int and count >= MIN_SAMPLES[name] and samples.get('count') == count,
                    'Wrong sample count: ' + name)
            require(type(budget.get('max_ratio')) in (int, float) and math.isfinite(budget['max_ratio']) and
                    0 < budget['max_ratio'] <= 1.2, 'Invalid ratio budget: ' + name)
            if name not in ('idle', 'lifecycle'):
                require(type(budget.get('max_ms')) in (int, float) and math.isfinite(budget['max_ms']) and
                        budget['max_ms'] > 0, 'Invalid timing budget: ' + name)
            if name == 'idle':
                require(samples.get('seconds', 0) >= 30 and samples.get('unsolicited') == 0,
                        'Idle redraw budget exceeded')
            elif name == 'lifecycle':
                require(count >= 200 and samples.get('errors') == 0 and
                        0 < samples['settled_bytes'] <= samples['baseline_bytes'] * budget['max_ratio'],
                        'Lifecycle budget exceeded')
            else:
                candidate, legacy = samples['candidate_ms'], samples['legacy_ms']
                require(len(candidate) == count and len(legacy) == count, 'Wrong sample count: ' + name)
                p95 = percentile95(candidate)
                require(p95 <= budget['max_ms'] and p95 <= percentile95(legacy) * budget['max_ratio'],
                        'Performance budget exceeded: ' + name)


def validate_release(policy, refs, revision):
    require(policy.get('schema') == 1 and policy.get('approved') is True and
            isinstance(policy.get('repository'), str) and policy['repository'] and
            isinstance(policy.get('branch'), str) and policy['branch'] and SHA.fullmatch(revision),
            'Release policy is unapproved or incomplete')
    decisions = policy.get('decisions')
    require(isinstance(decisions, dict) and set(decisions) == {'D1', 'D2', 'D3', 'D4', 'D5', 'D6'} and
            all(isinstance(value, str) and value.strip() for value in decisions.values()),
            'All six reviewed decision records are required')
    require(set(policy['platforms']) == set(PLATFORMS) and set(refs) == set(PLATFORMS),
            'Release requires every supported platform')
    for platform in PLATFORMS:
        rules = policy['platforms'][platform]
        require(set(rules['roles']) == set(ROLES) and set(refs[platform]) == set(ROLES),
                'Release requires source, package and hardware runs')
        records = {}
        package_hashes = {}
        with tempfile.TemporaryDirectory() as temp:
            for role in ROLES:
                path = trusted_archive(policy['repository'], policy['branch'], revision, role,
                                       rules['roles'][role], refs[platform][role], Path(temp))
                with zipfile.ZipFile(path) as archive:
                    records[role] = receipt(archive)
                    if role == 'package':
                        members = records[role]['package_members']
                        require(set(members) == PACKAGES[platform], 'Incomplete package archive')
                        package_hashes = {kind: archive_hash(archive, name) for kind, name in members.items()}
            validate_receipts(platform, revision, rules, records, package_hashes)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--policy', type=Path, required=True)
    parser.add_argument('--runs', type=Path, required=True)
    parser.add_argument('--revision', required=True)
    args = parser.parse_args()
    try:
        validate_release(read_json(args.policy), read_json(args.runs), args.revision)
    except (ValueError, KeyError, TypeError, OSError, subprocess.SubprocessError, zipfile.BadZipFile) as error:
        parser.exit(1, 'Renderer release evidence rejected: ' + str(error) + '\n')
    print('Renderer release evidence: PASS')


if __name__ == '__main__':
    main()
