"""局部static/guard的源锚点测试；不证明拥有闭包或后端准入。"""

import copy
import hashlib
import importlib.util
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[2]
MODULE = ROOT / 'dependencies/operation/SourceDirectory.py'


class LocalStaticDirectoryTests(unittest.TestCase):
    def setUp(self):
        spec = importlib.util.spec_from_file_location('local_static_directory', MODULE)
        self.directory = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.directory)
        self.assertTrue(hasattr(self.directory, 'FindLocalStaticDefinition'), 'Missing implementation: local static source anchors')
        self.assertTrue(hasattr(self.directory, 'GroupGuardedLocals'), 'Missing implementation: exact local guard grouping')

    def MakeArchive(self):
        guard = '?$TSS0@?1??Build@Example@@SAXXZ@4HA'
        local = '?value@?1??Build@Example@@SAXXZ@4VValue@@A'
        storage = [{'name': guard, 'symbolIndex': 5, 'sectionIndex': 1, 'sectionName': '.bss', 'offset': 0},
                   {'name': local, 'symbolIndex': 9, 'sectionIndex': 2, 'sectionName': '.data', 'offset': 0}]
        record = {'schemaVersion': 1, 'kind': 'archive-observation', 'qualification': 'NotQualified', 'sourceSha256': 'a' * 64,
                  'objects': [{'memberName': 'src/proj.dir/source.cpp.obj', 'sourceSha256': 'b' * 64, 'storageDefinitions': storage}]}
        names = {guard: "int `public: static void __cdecl Example::Build(void)'::`2'::$TSS0",
                 local: "class Value `public: static void __cdecl Example::Build(void)'::`2'::value"}
        return record, names

    def test_source_type_initializer_and_utf8_span_are_original_bytes(self):
        source = '// 中文\nvoid Build()\n{\n    static const std::set<std::string> value = Make("a;b");\n}\n'.encode('utf-8')
        entry = self.directory.FindLocalStaticDefinition(source, 'value', 'Build')
        self.assertEqual(entry['type'], 'const std::set<std::string>')
        self.assertEqual(entry['definition'], '    static const std::set<std::string> value = Make("a;b");')
        actual = source[entry['byteOffset']:entry['byteOffset'] + entry['numBytes']]
        self.assertEqual(actual.decode('utf-8'), entry['definition'])
        self.assertEqual(entry['definitionSha256'], hashlib.sha256(actual).hexdigest())
        self.assertEqual(entry['line'], 4)
        self.assertIn('void Build()', entry['scopeHeader'])

    def test_same_short_local_name_is_selected_only_in_the_requested_function(self):
        source = b'void Other()\n{\n static Thing value;\n}\nvoid Build()\n{\n static OtherThing value(Make());\n}\n'
        self.assertEqual(self.directory.FindLocalStaticDefinition(source, 'value', 'Build')['type'], 'OtherThing')

    def test_comments_raw_literals_and_nonstatic_locals_are_not_declarations(self):
        source = b'void Build()\n{\n/*\n static Thing value;\n*/\n auto text=R"tag(\n static Thing value;\n)tag";\n Thing value;\n static Thing value{};\n}\n'
        self.assertEqual(self.directory.FindLocalStaticDefinition(source, 'value', 'Build')['definition'], ' static Thing value{};')

    def test_nested_blocks_are_not_guessed_as_a_function_scope(self):
        source = b'void Build()\n{\n if (ready)\n {\n  static Thing value;\n }\n}\n'
        with self.assertRaisesRegex(self.directory.DirectoryError, 'scope|missing'):
            self.directory.FindLocalStaticDefinition(source, 'value', 'Build')

    def test_missing_ambiguous_and_broken_declarations_fail_closed(self):
        cases = [(b'void Build(){\n static Thing other;\n}', 'missing'),
                 (b'void Build(){\n static Thing value;\n}\nvoid Build(int){\n static Thing value;\n}', 'ambiguous'),
                 (b'void Build(){\n static Thing value(Make({1,2});\n}', 'unterminated')]
        for source, reason in cases:
            with self.subTest(source=source), self.assertRaisesRegex(self.directory.DirectoryError, reason):
                self.directory.FindLocalStaticDefinition(source, 'value', 'Build')

    def test_group_keeps_exact_symbols_indices_and_member_identity(self):
        record, names = self.MakeArchive()
        groups = self.directory.GroupGuardedLocals(record, names)
        self.assertEqual(len(groups), 1)
        self.assertEqual(groups[0]['scopeName'], 'public: static void __cdecl Example::Build(void)')
        self.assertEqual(groups[0]['guards'][0]['symbolIndex'], 5)
        self.assertEqual(groups[0]['locals'][0]['symbolIndex'], 9)
        self.assertEqual(groups[0]['locals'][0]['originalSymbol'], record['objects'][0]['storageDefinitions'][1]['name'])
        self.assertEqual(groups[0]['objectSha256'], 'b' * 64)
        self.assertEqual(groups[0]['guardAssociation'], 'FunctionScopeOnly')

    def test_same_spelling_in_two_objects_is_not_merged(self):
        record, names = self.MakeArchive()
        other = copy.deepcopy(record['objects'][0])
        other.update(memberName='src/proj.dir/other.cpp.obj', sourceSha256='c' * 64)
        record['objects'].append(other)
        groups = self.directory.GroupGuardedLocals(record, names)
        self.assertEqual(len(groups), 2)
        self.assertEqual({group['objectSha256'] for group in groups}, {'b' * 64, 'c' * 64})

    def test_multiple_guards_and_objects_do_not_invent_ordinal_pairing(self):
        record, names = self.MakeArchive()
        guard = '?$TSS1@?1??Build@Example@@SAXXZ@4HA'
        local = '?other@?1??Build@Example@@SAXXZ@4VValue@@A'
        record['objects'][0]['storageDefinitions'].extend([{'name': guard, 'symbolIndex': 12}, {'name': local, 'symbolIndex': 15}])
        names[guard] = "int `public: static void __cdecl Example::Build(void)'::`2'::$TSS1"
        names[local] = "class Value `public: static void __cdecl Example::Build(void)'::`2'::other"
        group = self.directory.GroupGuardedLocals(record, names)[0]
        self.assertEqual((len(group['guards']), len(group['locals'])), (2, 2))
        self.assertNotIn('guard', group['locals'][0])
        self.assertEqual(group['guardAssociation'], 'FunctionScopeOnly')

    def test_guard_without_a_same_scope_object_is_rejected(self):
        record, names = self.MakeArchive()
        local = record['objects'][0]['storageDefinitions'][1]['name']
        names[local] = "class Value `void __cdecl Different::Build(void)'::`2'::value"
        with self.assertRaisesRegex(self.directory.DirectoryError, 'local object'):
            self.directory.GroupGuardedLocals(record, names)

    def test_unknown_guard_missing_demangling_and_no_guards_are_not_success(self):
        record, names = self.MakeArchive()
        with self.assertRaisesRegex(self.directory.DirectoryError, 'demangl'):
            self.directory.GroupGuardedLocals(record, {})
        broken = copy.deepcopy(record)
        broken['objects'][0]['storageDefinitions'][0]['name'] = '?$TSSunknown@unsupported'
        with self.assertRaisesRegex(self.directory.DirectoryError, 'guard'):
            self.directory.GroupGuardedLocals(broken, names)
        with self.assertRaisesRegex(self.directory.DirectoryError, 'guard'):
            self.directory.GroupGuardedLocals({**record, 'objects': []}, {})

    def test_anonymous_scope_identity_is_not_normalized(self):
        record, names = self.MakeArchive()
        for name, value in names.items():
            names[name] = value.replace('Example::', "osgeo::proj::`anonymous namespace'::Example::")
        group = self.directory.GroupGuardedLocals(record, names)[0]
        self.assertIn("`anonymous namespace'", group['scopeName'])


if __name__ == '__main__':
    unittest.main()
