"""DMS小数点观察回执的负向身份门；微型文件不冒充原生库。"""

import hashlib
import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest


SUPPORT = Path(__file__).with_name('support')


class AngularIdentityTests(unittest.TestCase):
    def setUp(self):
        spec = importlib.util.spec_from_file_location('angular_preparer', SUPPORT / 'prepare_angular_observation.py')
        self.helper = importlib.util.module_from_spec(spec)
        sys.path.insert(0, str(SUPPORT))
        try:
            spec.loader.exec_module(self.helper)
        finally:
            sys.path.pop(0)
        temporary = tempfile.TemporaryDirectory(prefix='angular-identity-')
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name)
        self.source = self.directory / 'source'
        self.output = self.directory / 'output'
        for name in self.helper.SOURCE_INPUTS:
            path = self.source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode('ascii'))
        files = {
            'original/proj-9.9.0/src/dmstor.cpp': b'original angle',
            'derived/proj-9.9.0/src/dmstor.cpp': b'approved ASCII angle',
            'original/proj-9.9.0/unchanged.hpp': b'original unchanged',
            'derived/proj-9.9.0/unchanged.hpp': b'original unchanged',
        }
        for variant in ['baseline', 'adapted']:
            files[variant + '/prefix/lib/proj.lib'] = variant.encode('ascii')
            files[variant + '/prefix/include/proj.h'] = b'header'
            files[variant + '/build/compile_commands.json'] = b'compile'
        for name, data in files.items():
            path = self.output / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        self.receipt = {
            'schemaVersion': 1, 'kind': 'operation-angular-ascii-observation', 'qualification': 'NotQualified',
            'completeDirectory': False, 'realBackendPrepared': False, 'sourceChanges': ['src/dmstor.cpp'],
            'sourceInputs': {name: hashlib.sha256((self.source / name).read_bytes()).hexdigest() for name in self.helper.SOURCE_INPUTS},
            'files': {name: hashlib.sha256(data).hexdigest() for name, data in files.items()},
            'originalFiles': ['src/dmstor.cpp', 'unchanged.hpp'], 'derivedFiles': ['src/dmstor.cpp', 'unchanged.hpp'],
        }

    def Verify(self):
        self.helper.VerifyBindings(self.receipt, self.source, self.output)

    def test_observation_remains_unqualified(self):
        self.Verify()
        for key, value in [('qualification', 'Satisfied'), ('realBackendPrepared', True), ('completeDirectory', True)]:
            old = self.receipt[key]
            self.receipt[key] = value
            with self.assertRaisesRegex(self.helper.LookupObservationError, 'qualification'):
                self.Verify()
            self.receipt[key] = old

    def test_changed_tool_source_is_not_rebound(self):
        (self.source / self.helper.SOURCE_INPUTS[1]).write_bytes(b'changed')
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'source identity'):
            self.Verify()

    def test_wrong_actual_library_is_rejected(self):
        (self.output / 'adapted/prefix/lib/proj.lib').write_bytes(b'old library')
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'file identity'):
            self.Verify()

    def test_foreign_profile_or_path_is_not_followed(self):
        self.receipt['files']['../foreign'] = '0' * 64
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'relative|path'):
            self.Verify()

    def test_undeclared_source_or_installed_file_is_rejected(self):
        for name in ['derived/proj-9.9.0/foreign.cpp', 'adapted/prefix/foreign.bin']:
            path = self.output / name
            path.write_bytes(b'foreign')
            with self.assertRaisesRegex(self.helper.LookupObservationError, 'tree'):
                self.Verify()
            path.unlink()

    def test_second_file_difference_cannot_expand_scope(self):
        name = 'derived/proj-9.9.0/unchanged.hpp'
        (self.output / name).write_bytes(b'changed')
        self.receipt['files'][name] = hashlib.sha256(b'changed').hexdigest()
        with self.assertRaisesRegex(self.helper.LookupObservationError, 'differences'):
            self.Verify()


if __name__ == '__main__':
    unittest.main()
