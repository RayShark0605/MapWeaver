"""仅验证独立查询观察的真实文件绑定，不签发完整后端资格。"""

import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
MODULE = Path(__file__).with_name('support') / 'prepare_lookup_observation.py'
INPUTS = (
    'dependencies/sources.lock.json', 'dependencies/operation/PatchProj.cmake',
    'dependencies/operation/source-adaptation.json', 'tests/operation_backend/NoexceptLookupTests.cpp',
    'tests/operation_backend/observation/lookup/CMakeLists.txt',
    'tests/operation_backend/support/prepare_lookup_observation.py',
)


class LookupIdentityTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(MODULE.is_file(), 'Missing implementation: lookup observation identity')
        spec = importlib.util.spec_from_file_location('lookup_identity', MODULE)
        self.helper = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.helper)
        self.temporary = tempfile.TemporaryDirectory(prefix='lookup-identity-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.source = self.root / 'source'
        self.output = self.root / 'output'
        for name in INPUTS:
            path = self.source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode('ascii'))
        self.files = {
            'original/proj-9.9.0/src/iso19111/coordinatesystem.cpp': b'original',
            'derived/proj-9.9.0/src/iso19111/coordinatesystem.cpp': b'approved derived',
            'baseline/prefix/lib/proj.lib': b'baseline library',
            'adapted/prefix/lib/proj.lib': b'adapted library',
            'baseline/build/compile_commands.json': b'baseline compile commands',
            'adapted/build/compile_commands.json': b'adapted compile commands',
        }
        for name, data in self.files.items():
            path = self.output / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        self.receipt = {
            'schemaVersion': 1, 'kind': 'operation-lookup-observation', 'qualification': 'NotQualified', 'completeDirectory': False,
            'sourceInputs': {name: hashlib.sha256((self.source / name).read_bytes()).hexdigest() for name in INPUTS},
            'files': {name: hashlib.sha256(data).hexdigest() for name, data in self.files.items()},
            'originalFiles': ['src/iso19111/coordinatesystem.cpp'], 'derivedFiles': ['src/iso19111/coordinatesystem.cpp'],
        }

    def Verify(self):
        self.helper.VerifyObservationBindings(self.receipt, self.source, self.output)

    def test_exact_observation_does_not_claim_backend_qualification(self):
        self.Verify()
        self.assertEqual(self.receipt['qualification'], 'NotQualified')

    def test_changed_patch_or_test_source_is_rejected(self):
        (self.source / INPUTS[1]).write_bytes(b'changed patch')
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'source'):
            self.Verify()

    def test_wrong_library_or_compile_commands_is_rejected(self):
        for name in ['adapted/prefix/lib/proj.lib', 'baseline/build/compile_commands.json']:
            original = (self.output / name).read_bytes()
            (self.output / name).write_bytes(b'changed identity')
            with self.assertRaisesRegex(self.helper.LookupObservationError, 'file|identity'):
                self.Verify()
            (self.output / name).write_bytes(original)

    def test_missing_file_cannot_hide_old_library(self):
        del self.receipt['files']['adapted/prefix/lib/proj.lib']
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'library|incomplete'):
            self.Verify()

    def test_foreign_source_manifest_entry_is_not_followed(self):
        self.receipt['sourceInputs']['../foreign'] = '0' * 64
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'source|manifest'):
            self.Verify()

    def test_foreign_output_path_is_rejected(self):
        self.receipt['files']['../outside'] = '0' * 64
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'path|relative'):
            self.Verify()

    def test_incomplete_directory_cannot_be_reported_as_accepted(self):
        self.receipt['qualification'] = 'Satisfied'
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'qualification|observation'):
            self.Verify()

    def test_undeclared_source_file_is_not_hidden(self):
        path = self.output / 'derived/proj-9.9.0/foreign.cpp'
        path.write_bytes(b'undeclared extra source')
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'tree|source'):
            self.Verify()


if __name__ == '__main__':
    unittest.main(verbosity=2)
