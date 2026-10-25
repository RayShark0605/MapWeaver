"""源目录观察的真实字节/拒绝行为；不是完整资源或后端准入测试。"""

import hashlib
import importlib.util
from pathlib import Path
import tarfile
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
MODULE = ROOT / 'dependencies/operation/SourceDirectory.py'


class SourceDirectoryTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(MODULE.is_file(), 'Missing implementation: source anchor observation')
        spec = importlib.util.spec_from_file_location('operation_source_directory', MODULE)
        self.directory = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.directory)

    def test_initializer_span_ignores_semicolons_in_strings_comments_and_nested_bodies(self):
        source = b'// not a declaration\nstatic const std::string value(Build([](){return "a;b";}));\n'
        entry = self.directory.FindDefinition(source, 'value')
        self.assertEqual(entry['type'], 'const std::string')
        self.assertEqual(entry['sourceName'], 'value')
        self.assertEqual((entry['line'], entry['byteOffset'], entry['numBytes']), (2, 21, 59))
        self.assertEqual(entry['definition'], 'static const std::string value(Build([](){return "a;b";}));')

    def test_short_member_does_not_match_a_suffix_or_another_class(self):
        source = b'const std::string Other::Y("wrong");\nconst std::string Expected::KEY("wrong");\nconst std::string Expected::Y("right");\n'
        entry = self.directory.FindDefinition(source, 'osgeo::proj::Expected::Y')
        self.assertEqual((entry['sourceName'], entry['definition']), ('Expected::Y', 'const std::string Expected::Y("right");'))

    def test_fake_declarations_inside_comments_regular_or_raw_strings_are_ignored(self):
        source = b'/*\nconst std::string item("comment");\n*/\nconst char* text=R"tag(\nconst std::string item("raw string");\n)tag";\nconst std::string item("actual");\n'
        entry = self.directory.FindDefinition(source, 'item')
        self.assertEqual(entry['definition'], 'const std::string item("actual");')

    def test_prefixed_character_literal_and_digit_separator_do_not_hide_the_definition(self):
        source = b"const wchar_t marker=L'x';\nconst long number=10'000;\nconst Thing item{};\n"
        self.assertEqual(self.directory.FindDefinition(source, 'item')['definition'], 'const Thing item{};')

    def test_utf8_source_location_is_a_byte_offset_and_roundtrips_the_actual_definition(self):
        source = '// \u4e2d\u6587\nconst std::string value("text");\n'.encode('utf-8')
        entry = self.directory.FindDefinition(source, 'value')
        self.assertEqual((entry['byteOffset'], entry['numBytes'], entry['line']), (10, 32, 2))
        actual = source[entry['byteOffset']:entry['byteOffset'] + entry['numBytes']]
        self.assertEqual(actual, b'const std::string value("text");')
        self.assertEqual(entry['definitionSha256'], hashlib.sha256(actual).hexdigest())

    def test_ambiguous_missing_and_unclosed_initializers_fail_without_guessing(self):
        for source, name, reason in ((b'const Thing item{};\nconst Thing item{};', 'item', 'ambiguous'),
                                     (b'const Thing other{};', 'item', 'missing'),
                                     (b'const Thing item(Build({1,2});', 'item', 'unterminated')):
            with self.subTest(source=source), self.assertRaisesRegex(self.directory.DirectoryError, reason):
                self.directory.FindDefinition(source, name)

    def test_macro_invocation_keeps_its_original_anchor_and_does_not_invent_a_type(self):
        source = b'DEFINE_WKT_CONSTANT(AXIS);\n'
        with self.assertRaisesRegex(self.directory.DirectoryError, 'missing'):
            self.directory.FindDefinition(source, 'WKTConstants::AXIS')
        entry = self.directory.FindDefinition(source, 'WKTConstants::AXIS', wktMacro=True)
        self.assertEqual((entry['kind'], entry['type'], entry['definition']), ('macro-invocation', 'const std::string', 'DEFINE_WKT_CONSTANT(AXIS);'))

    def test_source_file_and_original_package_member_must_match_before_inspection(self):
        with tempfile.TemporaryDirectory(prefix='operation-source-directory-') as temporary:
            root = Path(temporary)
            (root / 'src').mkdir()
            path = root / 'src/source.cpp'
            path.write_bytes(b'const Thing item{};')
            self.assertEqual(self.directory.ReadOriginalSource(root, 'src/source.cpp', b'const Thing item{};'), b'const Thing item{};')
            with self.assertRaisesRegex(self.directory.DirectoryError, 'package'):
                self.directory.ReadOriginalSource(root, 'src/source.cpp', b'const Thing different{};')
            for relative in ('../source.cpp', 'src/../source.cpp', '/source.cpp', '<drive>:/source.cpp', 'src\\source.cpp'):
                with self.subTest(relative=relative), self.assertRaisesRegex(self.directory.DirectoryError, 'relative'):
                    self.directory.ReadOriginalSource(root, relative, b'')

    def test_dynamic_initializer_identity_is_not_replaced_by_a_normalized_binary_name(self):
        raw = "void __cdecl `anonymous namespace'::`dynamic initializer for 'item''(void)"
        self.assertEqual(self.directory.GetInitializerName(raw), 'item')
        qualified = "void __cdecl `dynamic initializer for 'public: static class Example const A::B''(void)"
        self.assertEqual(self.directory.GetInitializerName(qualified), 'A::B')
        with self.assertRaisesRegex(self.directory.DirectoryError, 'initializer'):
            self.directory.GetInitializerName('not a recognized initializer')

    def test_wrong_archive_without_startup_targets_is_not_a_successful_source_catalogue(self):
        with tempfile.TemporaryDirectory(prefix='operation-source-targets-') as temporary:
            root = Path(temporary)
            package = root / 'source.tar.gz'
            with tarfile.open(package, 'w:gz'):
                pass
            tool = root / 'unused-tool'
            tool.write_bytes(b'not executed when there are no targets')
            lock = {'bytes': package.stat().st_size, 'sha256': hashlib.sha256(package.read_bytes()).hexdigest()}
            with self.assertRaisesRegex(self.directory.DirectoryError, 'startup targets'):
                self.directory.ObserveSources(root, package, {'objects': [], 'sourceSha256': '0' * 64}, tool, lock)


if __name__ == '__main__':
    unittest.main()
