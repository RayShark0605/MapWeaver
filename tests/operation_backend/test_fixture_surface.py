"""映射消费已解析事实后的接受面门控；真实对象/链接另由原生工程检查。"""

import importlib.util
from pathlib import Path
import sys
import unittest


ROOT = Path(__file__).resolve().parents[2]
MODULE = Path(__file__).with_name('support') / 'prepare_native_fixture.py'


class FixtureSurfaceTests(unittest.TestCase):
    def setUp(self):
        sys.path.insert(0, str(ROOT / 'dependencies/operation'))
        self.addCleanup(sys.path.remove, str(ROOT / 'dependencies/operation'))
        spec = importlib.util.spec_from_file_location('fixture_surface', MODULE)
        self.helper = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.helper)
        self.names = ['OperationFixtureCreate', 'OperationFixtureChecksum', 'OperationFixtureDestroy',
                      'OperationFixtureAllocationProtocol', 'OperationFixtureCAllocation', 'OperationFixtureMemoryForms',
                      'OperationFixtureErrorCopies', 'OperationFixtureLengthError', 'OperationFixtureRunBoundary']

    def Record(self, extraDefinition=None, extraImport=None):
        names = self.names + ([extraDefinition] if extraDefinition else [])
        symbols = [{'name': name, 'storageClass': 2} for name in names + ([extraImport] if extraImport else [])]
        return {'sourceSha256': 'a' * 64, 'summary': {'numStartupReferences': 0}, 'objects': [
            {'memberName': 'NativeFixture.cpp.obj', 'externalDefinitions': names, 'weakReferences': [], 'symbols': symbols, 'sections': []},
            {'memberName': 'OperationAllocators.cpp.obj', 'externalDefinitions': [], 'weakReferences': [], 'symbols': [], 'sections': []}]}

    def test_exact_pod_surface_is_preserved_without_backend_qualification(self):
        policy = self.helper.BuildPolicy(self.Record(), b'')
        self.assertEqual(set(policy['preserve']), set(self.names))
        self.assertFalse(policy['rename'])

    def test_extra_throwing_bridge_is_rejected_not_just_renamed(self):
        with self.assertRaisesRegex(self.helper.FixtureError, 'entry surface'):
            self.helper.BuildPolicy(self.Record(extraDefinition='OperationFixtureThrowOwnedErrorToHost'), b'')

    def test_native_cannot_replace_fixed_host_observer(self):
        with self.assertRaisesRegex(self.helper.FixtureError, 'entry surface'):
            self.helper.BuildPolicy(self.Record(extraDefinition='OperationFixtureReadUsed'), b'')

    def test_new_terminate_import_is_rejected_in_closed_mode(self):
        with self.assertRaisesRegex(self.helper.FixtureError, 'unclassified'):
            self.helper.BuildPolicy(self.Record(extraImport='__std_terminate'), b'')

    def test_observation_object_cannot_be_relabelled_closed(self):
        record = self.Record()
        record['objects'][0]['memberName'] = 'CrossingObservation.cpp.obj'
        with self.assertRaisesRegex(self.helper.FixtureError, 'named fixture'):
            self.helper.BuildPolicy(record, b'')


if __name__ == '__main__':
    unittest.main()
