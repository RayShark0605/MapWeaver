"""私有错误状态夹具的实际对象导入门，非完整后端准入。"""

import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from support.coff_fixture import MakeArchive, MakeObject, Section, Symbol


CHECKER = Path(__file__).resolve().parent / 'support/check_error_state_imports.py'


class ErrorStateImportTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(CHECKER.is_file(), 'Missing implementation: error-state actual import gate')
        spec = importlib.util.spec_from_file_location('error_state_imports', CHECKER)
        self.checker = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.checker)
        directory = tempfile.TemporaryDirectory(prefix='operation-error-state-import-')
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def Archive(self, imports=(), *, lifetime=False, member='ErrorStateFixture.cpp.obj'):
        sections = [Section('.text', b'\xc3', characteristics=0x60500020)]
        if lifetime:
            sections.append(Section('.tls', b'\0' * 8))
        data = MakeObject(sections, [Symbol('OperationErrorStateFixtureRun', section=1)] + [Symbol(name) for name in imports])
        archive = self.root / 'fixture.lib'
        archive.write_bytes(MakeArchive([(member, data)]))
        return archive

    def test_only_fixed_pod_imports_keep_not_qualified_status(self):
        result = self.checker.Check(self.Archive(('MapWeaverOperationReadErrno', 'MapWeaverOperationWriteErrno', 'OperationErrorStateFixturePause')))
        self.assertEqual(result['qualification'], 'NotQualified')
        self.assertFalse(result['completeDirectory'])

    def test_crt_owning_and_unknown_imports_are_rejected(self):
        for name in ('__imp__errno', '__imp_strtod', '__imp_localeconv', 'malloc', 'UnknownErrorOwner'):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'unclassified error-state import'):
                self.checker.Check(self.Archive((name,)))

    def test_new_lifetime_state_and_wrong_objects_are_rejected(self):
        with self.assertRaisesRegex(ValueError, 'lifetime'):
            self.checker.Check(self.Archive(lifetime=True))
        with self.assertRaisesRegex(ValueError, 'object set'):
            self.checker.Check(self.Archive(member='Unrelated.cpp.obj'))

    def test_cli_refuses_unknown_import_without_success_output(self):
        process = subprocess.run([sys.executable, '-X', 'utf8', '-B', str(CHECKER), str(self.Archive(('__imp__errno',)))], capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(process.returncode, 3)
        self.assertEqual(process.stdout, '')
        self.assertIn('unclassified error-state import', process.stderr)


if __name__ == '__main__':
    unittest.main()
