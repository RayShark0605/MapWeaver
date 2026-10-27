"""context错误接缝观察的文件/范围身份门；合成字节不构成原生后端证据。"""

import hashlib
import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest


SUPPORT = Path(__file__).with_name('support')
MODULE = SUPPORT / 'prepare_context_observation.py'
INPUTS = (
    'dependencies/sources.lock.json', 'dependencies/operation/PatchProj.cmake', 'dependencies/operation/source-adaptation.json',
    'tests/operation_backend/observation/ContextErrorObservation.cpp', 'tests/operation_backend/observation/context/CMakeLists.txt',
    'tests/operation_backend/support/prepare_context_observation.py', 'tests/operation_backend/support/prepare_lookup_observation.py',
    'src/warp/OperationBridge.h', 'src/warp/OperationMemory.h', 'src/warp/OperationMemory.cpp',
    'tests/warp_kernel/support/NewObserver.h', 'tests/warp_kernel/support/NewObserver.cpp',
)


class ContextIdentityTests(unittest.TestCase):
    def setUp(self):
        spec = importlib.util.spec_from_file_location('context_identity', MODULE)
        self.helper = importlib.util.module_from_spec(spec)
        sys.path.insert(0, str(SUPPORT))
        try:
            spec.loader.exec_module(self.helper)
        finally:
            sys.path.pop(0)
        self.temporary = tempfile.TemporaryDirectory(prefix='context-identity-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.source = self.root / 'source'
        self.output = self.root / 'output'
        for name in INPUTS:
            path = self.source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode('ascii'))
        self.files = {
            'original/proj-9.9.0/src/ctx.cpp': b'original',
            'derived/proj-9.9.0/src/ctx.cpp': b'approved derived',
            'original/proj-9.9.0/src/internal.cpp': b'original internal',
            'derived/proj-9.9.0/src/internal.cpp': b'approved internal',
            'original/proj-9.9.0/include/unchanged.hpp': b'unchanged',
            'derived/proj-9.9.0/include/unchanged.hpp': b'unchanged',
            'baseline/prefix/lib/proj.lib': b'baseline library',
            'adapted/prefix/lib/proj.lib': b'adapted library',
            'baseline/prefix/include/proj.h': b'baseline header',
            'adapted/prefix/include/proj.h': b'adapted header',
            'baseline/build/compile_commands.json': b'baseline compile commands',
            'adapted/build/compile_commands.json': b'adapted compile commands',
        }
        for name, data in self.files.items():
            path = self.output / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        self.receipt = {
            'schemaVersion': 1, 'kind': 'operation-context-error-observation', 'qualification': 'NotQualified', 'completeDirectory': False,
            'realBackendPrepared': False, 'sourceChanges': ['src/ctx.cpp', 'src/internal.cpp'],
            'sourceInputs': {name: hashlib.sha256((self.source / name).read_bytes()).hexdigest() for name in INPUTS},
            'files': {name: hashlib.sha256(data).hexdigest() for name, data in self.files.items()},
            'originalFiles': ['include/unchanged.hpp', 'src/ctx.cpp', 'src/internal.cpp'],
            'derivedFiles': ['include/unchanged.hpp', 'src/ctx.cpp', 'src/internal.cpp'],
        }

    def Verify(self):
        self.helper.VerifyBindings(self.receipt, self.source, self.output)

    def test_exact_observation_does_not_claim_backend_qualification(self):
        self.Verify()
        self.assertEqual(self.receipt['qualification'], 'NotQualified')

    def test_changed_patch_or_test_source_is_rejected(self):
        (self.source / INPUTS[1]).write_bytes(b'changed patch')
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'source'):
            self.Verify()

    def test_wrong_library_header_or_compile_commands_is_rejected(self):
        for name in ['adapted/prefix/lib/proj.lib', 'baseline/build/compile_commands.json', 'adapted/prefix/include/proj.h']:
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
        for key, value in [('qualification', 'Satisfied'), ('completeDirectory', True), ('realBackendPrepared', True)]:
            original = self.receipt[key]
            self.receipt[key] = value
            with self.assertRaisesRegex(self.helper.LookupObservationError, 'qualification|observation'):
                self.Verify()
            self.receipt[key] = original

    def test_undeclared_source_file_is_not_hidden(self):
        (self.output / 'derived/proj-9.9.0/foreign.cpp').write_bytes(b'undeclared extra source')
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'tree|source'):
            self.Verify()

    def test_undeclared_installed_file_is_not_hidden(self):
        (self.output / 'adapted/prefix/lib/foreign.lib').write_bytes(b'undeclared installed library')
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'prefix|installed|tree'):
            self.Verify()

    def test_rehashed_foreign_source_change_is_rejected(self):
        name = 'derived/proj-9.9.0/include/unchanged.hpp'
        data = b'foreign change with updated receipt digest'
        (self.output / name).write_bytes(data)
        self.receipt['files'][name] = hashlib.sha256(data).hexdigest()
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'differences|scope'):
            self.Verify()


if __name__ == '__main__':
    unittest.main(verbosity=2)
