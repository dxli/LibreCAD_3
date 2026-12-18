"""Release gate tests use synthetic receipts and mocked GitHub metadata."""
import copy
import io
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import validate_renderer_release as gate


class ReleaseGateTests(unittest.TestCase):
    def setUp(self):
        self.revision = 'a' * 40
        self.platform = 'MAC-ARM64'
        self.hashes = {'bundle': 'b' * 64}
        self.budgets = {name: dict(samples=count, max_ms=100, max_ratio=1.1)
                        for name, count in [('mixed-warm', 600), ('mixed-cold', 30),
                                            ('asset-heavy', 600), ('lifecycle', 200), ('idle', 1)]}
        device = dict(api='metal', device='hardware', name='GPU', shaderHash='c' * 64,
                      nativeType=1, registryClass='AppleAGX', registryId='123')
        workloads = {}
        for name, budget in self.budgets.items():
            count = budget['samples']
            workloads[name] = dict(count=count)
            if name == 'idle':
                workloads[name].update(seconds=30, unsolicited=0)
            elif name == 'lifecycle':
                workloads[name].update(errors=0, baseline_bytes=100, settled_bytes=105)
            else:
                workloads[name].update(candidate_ms=[10] * count, legacy_ms=[10] * count)
        common = dict(schema=1, platform=self.platform, revision=self.revision, provider='pinned')
        self.records = {
            'source': dict(common, role='source', configuration='qualified', checks_passed=True,
                           checks=list(gate.SOURCE_CHECKS)),
            'package': dict(common, role='package', artifacts=self.hashes, checks_passed=True,
                            checks={'bundle': list(gate.PACKAGE_CHECKS)}, signatures={'bundle': 'repository-verified'}),
            'hardware': dict(common, role='hardware', checks_passed=True,
                             packages={'bundle': dict(artifact_sha256='b' * 64, checks_passed=True,
                                                      checks=list(gate.HARDWARE_CHECKS),
                                                      device=device, workloads=workloads)})}
        self.policy = dict(provider='pinned', configuration='qualified', workloads=self.budgets,
                           signatures={'bundle': 'repository-verified'})

    def validate(self):
        gate.validate_receipts(self.platform, self.revision, self.policy, self.records, self.hashes)

    def test_valid_and_rejects_mutations(self):
        self.validate()
        original = copy.deepcopy(self.records)
        for mutation in ('revision', 'virtual', 'package', 'workload', 'budget', 'idle', 'lifecycle'):
            self.records = copy.deepcopy(original)
            hardware = self.records['hardware']['packages']['bundle']
            if mutation == 'revision':
                self.records['source']['revision'] = 'd' * 40
            elif mutation == 'virtual':
                hardware['device']['registryClass'] = 'AppleParavirtGPU'
            elif mutation == 'package':
                hardware['artifact_sha256'] = 'd' * 64
            elif mutation == 'workload':
                del hardware['workloads']['mixed-cold']
            elif mutation == 'budget':
                hardware['workloads']['mixed-warm']['candidate_ms'] = [200] * 600
            elif mutation == 'idle':
                hardware['workloads']['idle']['unsolicited'] = 1
            else:
                hardware['workloads']['lifecycle']['settled_bytes'] = 200
            with self.subTest(mutation=mutation), self.assertRaises(ValueError):
                self.validate()

    def test_unapproved_policy_and_invalid_samples(self):
        with self.assertRaises(ValueError):
            gate.validate_release({'schema': 1, 'approved': False}, {}, self.revision)
        for samples in ([], [float('nan')], [float('inf')], [0], [True]):
            with self.subTest(samples=samples), self.assertRaises(ValueError):
                gate.percentile95(samples)

    def test_archive_members_are_unique_and_contained(self):
        data = io.BytesIO()
        with zipfile.ZipFile(data, 'w') as archive:
            archive.writestr('renderer-receipt.json', '{}')
            archive.writestr('../outside', 'bad')
        with zipfile.ZipFile(data) as archive:
            self.assertEqual({}, gate.receipt(archive))
            with self.assertRaises(ValueError):
                gate.member(archive, '../outside')

    @patch.object(gate, 'api')
    def test_rejects_untrusted_run_before_download(self, api):
        api.return_value = dict(repository={'full_name': 'a/b'}, head_repository={'full_name': 'fork/b'},
                                head_sha=self.revision, head_branch='master', event='push',
                                path='.github/workflows/test.yml', status='completed', conclusion='success')
        with tempfile.TemporaryDirectory() as temp, self.assertRaisesRegex(ValueError, 'Untrusted'):
            gate.trusted_archive('a/b', 'master', self.revision, 'source',
                                 dict(workflow='.github/workflows/test.yml', artifact='receipt'),
                                 dict(run=1, artifact=2), Path(temp))
        self.assertEqual(1, api.call_count)


if __name__ == '__main__':
    unittest.main()
