"""错误接缝的实际COFF导入差分门；不把同名ISO19111成员当成根internal对象。"""

import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from support.coff_fixture import MakeArchive, MakeObject, Section, Symbol


CHECKER = Path(__file__).with_name('support') / 'check_context_imports.py'
MEMBERS = (r'src\CMakeFiles\proj.dir\ctx.cpp.obj', r'src\CMakeFiles\proj.dir\internal.cpp.obj')


class ContextImportTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(CHECKER.is_file(), 'Missing implementation: context import difference gate')
        spec = importlib.util.spec_from_file_location('context_imports', CHECKER)
        self.helper = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.helper)
        temporary = tempfile.TemporaryDirectory(prefix='context-import-')
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name)

    def Archive(self, name, *, adapted=False, extra=(), missing=False, startup=False):
        members = []
        for index, member in enumerate(MEMBERS):
            if missing and index == 1:
                continue
            imports = ('MapWeaverOperationCheckStop', 'MapWeaverOperationWriteErrno') if adapted else ('__imp__errno',)
            sections = [Section('.text', b'\xc3', characteristics=0x60500020)]
            if startup:
                sections.append(Section('.CRT$XCU', relocations=[(0, 0, 1)]))
            members.append((member, MakeObject(sections, [Symbol('Entry' + str(index), section=1), Symbol('UnchangedImport')] + [Symbol(value) for value in imports + extra])))
        members.append((r'src\CMakeFiles\proj.dir\iso19111\internal.cpp.obj', MakeObject([Section('.text')], [Symbol('UnrelatedOwner')])))
        path = self.directory / name
        path.write_bytes(MakeArchive(members))
        return path

    def test_exact_two_root_objects_remain_unqualified(self):
        result = self.helper.Check(self.Archive('baseline.lib'), self.Archive('adapted.lib', adapted=True))
        self.assertEqual(result['qualification'], 'NotQualified')
        self.assertEqual(set(result['objects']), set(MEMBERS))

    def test_original_crt_writer_or_unknown_new_import_is_rejected(self):
        original = self.Archive('baseline.lib')
        for imports in [('__imp__errno',), ('ForeignOwningImport',)]:
            with self.subTest(imports=imports), self.assertRaisesRegex(ValueError, 'import'):
                self.helper.Check(original, self.Archive('adapted.lib', adapted=True, extra=imports))

    def test_same_basename_does_not_supply_missing_root_member(self):
        with self.assertRaisesRegex(ValueError, 'member'):
            self.helper.Check(self.Archive('baseline.lib'), self.Archive('adapted.lib', adapted=True, missing=True))

    def test_new_lifetime_state_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'lifetime|startup'):
            self.helper.Check(self.Archive('baseline.lib'), self.Archive('adapted.lib', adapted=True, startup=True))

    def test_cli_bad_pair_has_no_success_output(self):
        result = subprocess.run([sys.executable, '-X', 'utf8', '-B', str(CHECKER), str(self.Archive('baseline.lib')), str(self.Archive('adapted.lib'))], capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(result.returncode, 3)
        self.assertEqual(result.stdout, '')
        self.assertIn('import', result.stderr)


if __name__ == '__main__':
    unittest.main(verbosity=2)
