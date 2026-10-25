"""实际重写后再独立读字节/符号；不以名称替换次数冒充链接隔离。"""

import hashlib
import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest

from support.coff_fixture import MakeArchive, MakeObject, Section, SectionAux, StartupObject, Symbol


ROOT = Path(__file__).resolve().parents[2]
MODULE = ROOT / 'dependencies/operation/NamespaceArchives.py'


class NamespaceArchiveTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(MODULE.is_file(), 'Missing implementation: explicit private archive mapper')
        sys.path.insert(0, str(MODULE.parent))
        self.addCleanup(sys.path.remove, str(MODULE.parent))
        spec = importlib.util.spec_from_file_location('namespace_archives', MODULE)
        self.mapper = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.mapper)
        self.directory = tempfile.TemporaryDirectory(prefix='operation-namespace-')
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.input = self.root / 'original.lib'
        self.output = self.root / 'private.lib'
        self.data = MakeArchive([('objects/startup.cpp.obj', StartupObject())], [('InitializeOwnedObject', 0)])
        self.input.write_bytes(self.data)
        self.digest = hashlib.sha256(self.data).hexdigest()
        self.policy = {'schemaVersion': 1, 'sourceSha256': self.digest,
                       'rename': {'InitializeOwnedObject': 'PrivateInitialize', 'ExternalAllocation': 'PrivateAllocate',
                                  'WeakAllocation': 'PrivateWeak', 'FallbackAllocation': 'PrivateFallback'},
                       'preserve': {}, 'preserveDirectives': []}

    def Rewrite(self):
        return self.mapper.RewriteArchive(self.input, self.digest, self.policy, self.output)

    def Reject(self, reason):
        with self.assertRaisesRegex(self.mapper.NamespaceError, reason):
            self.Rewrite()
        self.assertFalse(self.output.exists())

    def test_rewrite_preserves_indices_auxiliary_and_actual_sections(self):
        receipt = self.Rewrite()
        self.assertEqual(self.input.read_bytes(), self.data)
        original = self.mapper.InspectArchive(self.input, self.digest)
        result = self.mapper.InspectArchive(self.output, receipt['outputSha256'])
        self.assertEqual(receipt['qualification'], 'NotQualified')
        old = original['objects'][0]
        new = result['objects'][0]
        self.assertEqual(new['memberName'], old['memberName'])
        self.assertEqual([value['index'] for value in new['symbols']], [0, 2, 3, 4, 6, 7, 9])
        self.assertEqual(new['externalDefinitions'], ['PrivateInitialize'])
        self.assertEqual(new['undefinedExternals'], ['PrivateAllocate', 'PrivateFallback'])
        self.assertEqual(new['weakReferences'], [{'symbolIndex': 4, 'name': 'PrivateWeak', 'targetIndex': 6, 'targetName': 'PrivateFallback', 'search': 3}])
        self.assertEqual(new['startupReferences'][0]['symbolName'], 'PrivateInitialize')
        self.assertEqual(new['startupReferences'][0]['symbolIndex'], 2)
        self.assertEqual([value['auxiliary'] for value in new['symbols']], [value['auxiliary'] for value in old['symbols']])
        oldBytes = self.data[old['dataOffset']:old['dataOffset'] + old['numBytes']]
        newData = self.output.read_bytes()
        newBytes = newData[new['dataOffset']:new['dataOffset'] + new['numBytes']]
        self.assertEqual(newBytes[:old['symbolTableOffset']], oldBytes[:old['symbolTableOffset']])
        self.assertEqual(result['linkerMembers'][0]['symbols'][0]['name'], 'PrivateInitialize')
        self.assertEqual(result['linkerMembers'][1]['symbols'][0]['memberOffset'], new['memberOffset'])

    def test_unclassified_external_does_not_fall_back_to_host(self):
        del self.policy['rename']['ExternalAllocation']
        self.Reject('unclassified')

    def test_preservation_requires_an_explicit_reviewed_category(self):
        del self.policy['rename']['ExternalAllocation']
        self.policy['preserve']['ExternalAllocation'] = 'platform-primitive'
        receipt = self.Rewrite()
        result = self.mapper.InspectArchive(self.output, receipt['outputSha256'])
        self.assertEqual(result['objects'][0]['undefinedExternals'], ['ExternalAllocation', 'PrivateFallback'])

    def test_unknown_preservation_or_unused_mapping_is_rejected(self):
        self.policy['preserve']['Unknown'] = 'anything'
        self.Reject('preserv|unused|unknown')

    def test_private_definitions_cannot_collapse_into_one_symbol(self):
        data = MakeArchive([('definitions.obj', MakeObject([Section('.text')], [Symbol('Left', section=1), Symbol('Right', section=1)]))], [('Left', 0), ('Right', 0)])
        self.input.write_bytes(data)
        self.digest = hashlib.sha256(data).hexdigest()
        self.policy = {'schemaVersion': 1, 'sourceSha256': self.digest, 'rename': {'Left': 'PrivateSame', 'Right': 'PrivateSame'}, 'preserve': {}, 'preserveDirectives': []}
        self.Reject('collision')

    def test_mapping_identity_must_match_original_archive(self):
        self.policy['sourceSha256'] = '0' * 64
        self.Reject('identity')

    def test_rewrite_cannot_overwrite_original_or_existing_output(self):
        for target in (self.input, self.output):
            if target == self.output:
                target.write_bytes(b'previous owned output')
            before = target.read_bytes()
            with self.subTest(target=target.name), self.assertRaisesRegex(self.mapper.NamespaceError, 'exist|overwrite'):
                self.mapper.RewriteArchive(self.input, self.digest, self.policy, target)
            self.assertEqual(target.read_bytes(), before)

    def test_owned_linker_directive_cannot_keep_an_unmapped_alias(self):
        obj = MakeObject([Section('.text'), Section('.drectve', b' /include:Entry ', characteristics=0x00100A00)], [Symbol('Entry', section=1)])
        data = MakeArchive([('directive.obj', obj)], [('Entry', 0)])
        self.input.write_bytes(data)
        self.digest = hashlib.sha256(data).hexdigest()
        self.policy = {'schemaVersion': 1, 'sourceSha256': self.digest, 'rename': {'Entry': 'PrivateEntry'}, 'preserve': {}, 'preserveDirectives': [' /include:Entry ']}
        self.Reject('directive')

    def test_unknown_linker_directive_is_not_a_compiler_default(self):
        obj = MakeObject([Section('.text'), Section('.drectve', b' /DEFAULTLIB:unexpected ', characteristics=0x00100A00)], [Symbol('Entry', section=1)])
        data = MakeArchive([('directive.obj', obj)], [('Entry', 0)])
        self.input.write_bytes(data)
        self.digest = hashlib.sha256(data).hexdigest()
        self.policy = {'schemaVersion': 1, 'sourceSha256': self.digest, 'rename': {'Entry': 'PrivateEntry'}, 'preserve': {}, 'preserveDirectives': []}
        self.Reject('directive')

    def test_associative_comdat_and_relocation_targets_survive_rewrite(self):
        obj = MakeObject([Section('.text', characteristics=0x60501020), Section('.xdata', relocations=[(0, 2, 1)], characteristics=0x40301040)],
                         [Symbol('.text', section=1, storage=3, auxiliary=[SectionAux(8, selection=2)]), Symbol('Entry', section=1),
                          Symbol('.xdata', section=2, storage=3, auxiliary=[SectionAux(8, 1, selection=5, association=1)])])
        data = MakeArchive([('comdat.obj', obj)], [('Entry', 0)])
        self.input.write_bytes(data)
        self.digest = hashlib.sha256(data).hexdigest()
        self.policy = {'schemaVersion': 1, 'sourceSha256': self.digest, 'rename': {'Entry': 'PrivateEntry'}, 'preserve': {}, 'preserveDirectives': []}
        receipt = self.Rewrite()
        new = self.mapper.InspectArchive(self.output, receipt['outputSha256'])['objects'][0]
        self.assertEqual(new['sections'][1]['comdat'], {'selection': 5, 'associatedSection': 1})
        self.assertEqual(new['sections'][1]['relocations'][0]['symbolIndex'], 2)
        self.assertEqual(new['sections'][1]['relocations'][0]['symbolName'], 'PrivateEntry')

    def test_import_alias_can_bind_an_explicit_bridge_definition(self):
        obj = MakeObject([Section('.text')], [Symbol('Bridge', section=1), Symbol('OriginalImport')])
        data = MakeArchive([('bridge.obj', obj)], [('Bridge', 0)])
        self.input.write_bytes(data)
        self.digest = hashlib.sha256(data).hexdigest()
        self.policy = {'schemaVersion': 1, 'sourceSha256': self.digest, 'rename': {'OriginalImport': 'Bridge'}, 'preserve': {'Bridge': 'bridge-entry'}, 'preserveDirectives': []}
        receipt = self.Rewrite()
        new = self.mapper.InspectArchive(self.output, receipt['outputSha256'])['objects'][0]
        self.assertEqual(new['externalDefinitions'], ['Bridge'])
        self.assertEqual(new['undefinedExternals'], ['Bridge'])


if __name__ == '__main__':
    unittest.main()
