"""检查实际归档门会拒绝CRT拥有入口，不以源码文本替代对象行为。"""

import hashlib
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from support.coff_fixture import MakeArchive, MakeObject, Section, Symbol


CHECKER = Path(__file__).resolve().parent / 'support/check_numeric_imports.py'


class NumericImportTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(CHECKER.is_file(), 'Missing implementation: numeric archive import gate')
        spec = importlib.util.spec_from_file_location('numeric_import_gate', CHECKER)
        self.checker = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.checker)
        directory = tempfile.TemporaryDirectory(prefix='operation-numeric-import-')
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def Archive(self, imports=(), *, startup=False, numeric=True):
        sections = [Section('.text', b'\xc3', characteristics=0x60500020)]
        if startup:
            sections.append(Section('.CRT$XCU', relocations=[(0, 0, 1)]))
        text = MakeObject(sections, [Symbol('TextEntry', section=1)] + [Symbol(name) for name in imports])
        objects = [('OperationText.cpp.obj', text)]
        if numeric:
            objects.append(('OperationNumeric.cpp.obj', MakeObject([Section('.text')], [Symbol('NumericEntry', section=1)])))
        archive = self.root / 'native.lib'
        archive.write_bytes(MakeArchive(objects))
        return archive

    def test_pod_only_components_keep_observation_status(self):
        archive = self.Archive(('MapWeaverOperationCheckStop', 'memcpy', '__imp_fegetround'))
        result = self.checker.Check(archive)
        self.assertEqual(result['qualification'], 'NotQualified')
        self.assertEqual(result['sourceSha256'], hashlib.sha256(archive.read_bytes()).hexdigest())
        self.assertEqual(result['numNumericObjects'], 2)

    def test_crt_owning_and_unknown_imports_are_rejected(self):
        for name in ('__imp_strtod', 'strtod', '__imp__errno', '_errno', '__imp__strtod_l', 'UnknownNumericOwner'):
            with self.subTest(name=name):
                with self.assertRaisesRegex(ValueError, 'unclassified numeric import'):
                    self.checker.Check(self.Archive((name,)))

    def test_startup_state_and_missing_numeric_object_are_rejected(self):
        with self.assertRaisesRegex(ValueError, 'numeric startup'):
            self.checker.Check(self.Archive(startup=True))
        with self.assertRaisesRegex(ValueError, 'numeric object set'):
            self.checker.Check(self.Archive(numeric=False))

    def test_cli_preserves_nonzero_and_does_not_emit_pass_for_bad_archive(self):
        result = subprocess.run([sys.executable, '-X', 'utf8', '-B', str(CHECKER), str(self.Archive(('__imp_strtod',)))], capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(result.returncode, 3)
        self.assertEqual(result.stdout, '')
        self.assertIn('unclassified numeric import', result.stderr)


if __name__ == '__main__':
    unittest.main()
