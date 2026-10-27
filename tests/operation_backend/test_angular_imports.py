"""DMS单对象导入差分门；不为原pj_strtod或剩余CRT签发准入。"""

import importlib.util
from pathlib import Path
import tempfile
import unittest

from support.coff_fixture import MakeArchive, MakeObject, Section, Symbol


CHECKER = Path(__file__).with_name('support') / 'check_angular_imports.py'
MEMBER = r'src\CMakeFiles\proj.dir\dmstor.cpp.obj'


class AngularImportTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(CHECKER.is_file(), 'Missing implementation: angular import difference gate')
        spec = importlib.util.spec_from_file_location('angular_imports', CHECKER)
        self.helper = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.helper)
        temporary = tempfile.TemporaryDirectory(prefix='angular-import-')
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name)

    def Archive(self, name, *, adapted=False, extra=(), missing=False, startup=False):
        imports = () if adapted else ('__imp_strtod',)
        sections = [Section('.text', b'\xc3', characteristics=0x60500020)]
        if startup:
            sections.append(Section('.CRT$XCU', relocations=[(0, 0, 1)]))
        symbols = [Symbol('AngleEntry', section=1), Symbol('OriginalPrefix')] + [Symbol(value) for value in imports + extra]
        member = r'foreign\dmstor.cpp.obj' if missing else MEMBER
        path = self.directory / name
        path.write_bytes(MakeArchive([(member, MakeObject(sections, symbols))]))
        return path

    def test_only_direct_crt_conversion_is_removed(self):
        result = self.helper.Check(self.Archive('raw.lib'), self.Archive('derived.lib', adapted=True))
        self.assertEqual(result['qualification'], 'NotQualified')
        self.assertFalse(result['remainingImportsQualified'])
        self.assertEqual(result['objects'][MEMBER]['removed'], ['__imp_strtod'])

    def test_restored_or_unknown_import_cannot_enter(self):
        original = self.Archive('raw.lib')
        for extra in [('__imp_strtod',), ('UnknownOwner',)]:
            with self.subTest(extra=extra), self.assertRaisesRegex(ValueError, 'import'):
                self.helper.Check(original, self.Archive('derived.lib', adapted=True, extra=extra))

    def test_same_basename_is_not_the_original_member(self):
        with self.assertRaisesRegex(ValueError, 'member'):
            self.helper.Check(self.Archive('raw.lib'), self.Archive('derived.lib', adapted=True, missing=True))

    def test_new_lifetime_state_cannot_hide_behind_numeric_change(self):
        with self.assertRaisesRegex(ValueError, 'lifetime|startup'):
            self.helper.Check(self.Archive('raw.lib'), self.Archive('derived.lib', adapted=True, startup=True))


if __name__ == '__main__':
    unittest.main()
