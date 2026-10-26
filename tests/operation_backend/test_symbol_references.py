"""通过真实微型COFF字节核对引用观察；不执行对象或把引用当调用图。"""

import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from support.coff_fixture import MakeArchive, MakeObject, Section, SectionAux, Symbol, WeakAux


ROOT = Path(__file__).resolve().parents[2]
MODULE = ROOT / 'dependencies/operation/SymbolReferences.py'


class SymbolReferenceTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(MODULE.is_file(), 'Missing implementation: static symbol-reference observation')
        sys.path.insert(0, str(MODULE.parent))
        self.addCleanup(sys.path.remove, str(MODULE.parent))
        spec = importlib.util.spec_from_file_location('operation_symbol_references', MODULE)
        self.observer = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.observer)
        self.directory = tempfile.TemporaryDirectory(prefix='operation-references-')
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.owner = MakeObject(
            [Section('.data', b'\0' * 16), Section('.text', b'\x90' * 8, [(0, 2, 4)], characteristics=0x60500020)],
            [Symbol('.data', section=1, storage=3, auxiliary=[SectionAux(16)]),
             Symbol('cachePointer', section=1, storage=3), Symbol('sameAddress', section=1, storage=3),
             Symbol('ReadCache', section=2, symbolType=0x20)])
        self.caller = MakeObject(
            [Section('.text', b'\x90' * 8, [(0, 0, 4)], characteristics=0x60500020),
             Section('.rdata', b'\0' * 8, [(0, 0, 1)]), Section('.debug$S', b'\0' * 8, [(0, 0, 2)])],
            [Symbol('ReadCache'), Symbol('ImportedOnly')])
        self.weak = MakeObject(
            [Section('.text', b'\x90' * 8, [(0, 0, 4)], characteristics=0x60500020)],
            [Symbol('WeakReadCache', storage=105, auxiliary=[WeakAux(2)]), Symbol('ReadCache')])
        self.data = MakeArchive([('owner.obj', self.owner), ('caller.obj', self.caller), ('weak.obj', self.weak)], [('ReadCache', 0)])
        self.archive = self.root / 'original.lib'
        self.archive.write_bytes(self.data)
        self.digest = hashlib.sha256(self.data).hexdigest()

    def Observe(self, symbols, data=None):
        if data is not None:
            self.archive.write_bytes(data)
        record = self.observer.InspectArchive(self.archive, hashlib.sha256(self.archive.read_bytes()).hexdigest())
        return self.observer.ObserveSymbolReferences(record, symbols)

    def Run(self, output, *extra, expected=0):
        process = subprocess.run(
            [sys.executable, '-X', 'utf8', '-B', str(MODULE), '--archive', str(self.archive), '--sha256', self.digest,
             '--symbol', 'ReadCache', '--output', str(output), *extra],
            capture_output=True, text=True, encoding='utf-8', timeout=20, check=False)
        self.assertEqual(process.returncode, expected, process.stdout + process.stderr)
        return process

    def test_data_definition_and_exact_auxiliary_symbol_indices_remain(self):
        result = self.Observe(['cachePointer'])
        target = result['targets'][0]
        self.assertEqual(target['name'], 'cachePointer')
        self.assertEqual([(row['memberName'], row['symbolIndex'], row['sectionIndex'], row['value']) for row in target['definitions']], [('owner.obj', 2, 1, 0)])
        self.assertEqual(target['definitions'][0]['objectSha256'], hashlib.sha256(self.owner).hexdigest())
        self.assertEqual([(row['symbolIndex'], row['sectionIndex'], row['offset'], row['type']) for row in target['relocations']], [(2, 2, 0, 4)])

    def test_executable_data_and_debug_relocations_are_distinct_observations(self):
        result = self.Observe(['ReadCache'])
        rows = result['targets'][0]['relocations']
        self.assertEqual([(row['memberName'], row['sectionName'], row['sectionHasExecutableFlag']) for row in rows],
                         [('caller.obj', '.text', True), ('caller.obj', '.rdata', False), ('caller.obj', '.debug$S', False)])
        self.assertEqual([row['symbolIndex'] for row in rows], [0, 0, 0])
        self.assertEqual(result['summary']['numRelocations'], 3)
        self.assertEqual(result['summary']['numExecutableSectionRelocations'], 1)

    def test_local_aliases_remain_separate_and_do_not_infer_object_size(self):
        result = self.Observe(['sameAddress', 'cachePointer'])
        self.assertEqual([row['name'] for row in result['targets']], ['sameAddress', 'cachePointer'])
        self.assertEqual([row['definitions'][0]['value'] for row in result['targets']], [0, 0])
        self.assertTrue(all('objectSize' not in row['definitions'][0] for row in result['targets']))

    def test_weak_alias_target_is_preserved_but_not_resolved_into_a_call(self):
        result = self.Observe(['WeakReadCache', 'ReadCache'])
        weak, target = result['targets']
        self.assertEqual(weak['weakAliases'][0]['symbolIndex'], 0)
        self.assertEqual(weak['weakAliases'][0]['targetIndex'], 2)
        self.assertEqual(weak['weakAliases'][0]['targetName'], 'ReadCache')
        self.assertEqual(weak['relocations'][0]['symbolIndex'], 0)
        self.assertEqual(len(target['relocations']), 3)
        self.assertEqual(target['weakAliases'][0]['name'], 'WeakReadCache')

    def test_import_without_definition_is_not_treated_as_resolved(self):
        result = self.Observe(['ImportedOnly'])
        target = result['targets'][0]
        self.assertEqual(target['definitions'], [])
        self.assertEqual([(row['memberName'], row['symbolIndex']) for row in target['undefinedDeclarations']], [('caller.obj', 1)])
        self.assertEqual(target['executionReachability'], 'Unproven')

    def test_same_local_name_in_different_objects_does_not_resolve_ownership(self):
        data = MakeArchive([('first.obj', self.owner), ('second.obj', self.owner)], [('ReadCache', 0)])
        result = self.Observe(['cachePointer'], data)
        target = result['targets'][0]
        self.assertEqual([row['memberName'] for row in target['definitions']], ['first.obj', 'second.obj'])
        self.assertEqual(target['ownershipClassification'], 'Unclassified')
        self.assertEqual(target['executionReachability'], 'Unproven')

    def test_a_symbol_prefix_is_not_an_exact_original_symbol(self):
        with self.assertRaisesRegex(self.observer.ReferenceError, 'not found'):
            self.Observe(['ReadCach'])

    def test_no_incoming_reference_never_proves_unreachable_or_ownership(self):
        result = self.Observe(['ReadCache'], MakeArchive([('owner.obj', self.owner)], [('ReadCache', 0)]))
        self.assertEqual(result['targets'][0]['relocations'], [])
        self.assertEqual(result['qualification'], 'NotQualified')
        self.assertFalse(result['completeDirectory'])
        self.assertEqual(result['targets'][0]['executionReachability'], 'Unproven')
        self.assertEqual(result['targets'][0]['ownershipClassification'], 'Unclassified')

    def test_absent_target_is_rejected_instead_of_empty_success(self):
        with self.assertRaisesRegex(self.observer.ReferenceError, 'not found'):
            self.Observe(['MissingTarget'])

    def test_empty_duplicate_or_invalid_requests_are_rejected(self):
        for symbols in ([], ['ReadCache', 'ReadCache'], [''], ['bad\0name'], 'ReadCache'):
            with self.subTest(symbols=symbols), self.assertRaises(self.observer.ReferenceError):
                self.Observe(symbols)

    def test_qualified_or_foreign_record_is_rejected(self):
        record = self.observer.InspectArchive(self.archive, self.digest)
        for key, value in [('kind', 'accepted-backend'), ('qualification', 'Satisfied'), ('schemaVersion', 2)]:
            changed = dict(record)
            changed[key] = value
            with self.subTest(key=key), self.assertRaises(self.observer.ReferenceError):
                self.observer.ObserveSymbolReferences(changed, ['ReadCache'])

    def test_cli_preserves_input_and_writes_only_unqualified_observation(self):
        output = self.root / 'result.json'
        self.Run(output)
        result = json.loads(output.read_text(encoding='utf-8'))
        self.assertEqual(result['kind'], 'symbol-reference-observation')
        self.assertEqual(result['qualification'], 'NotQualified')
        self.assertEqual(result['archiveSha256'], self.digest)
        self.assertEqual(self.archive.read_bytes(), self.data)

    def test_wrong_hash_or_absent_target_creates_no_success_file(self):
        for args in (('--sha256', '0' * 64), ('--symbol', 'MissingTarget')):
            with self.subTest(args=args):
                output = self.root / 'rejected.json'
                self.Run(output, *args, expected=2)
                self.assertFalse(output.exists())

    def test_owned_output_is_not_overwritten(self):
        output = self.root / 'owned.json'
        output.write_bytes(b'owned sentinel')
        self.Run(output, expected=2)
        self.assertEqual(output.read_bytes(), b'owned sentinel')

    def test_relative_cli_paths_are_rejected(self):
        output = self.root / 'relative.json'
        self.Run(output, '--archive', 'relative.lib', expected=2)
        self.assertFalse(output.exists())


if __name__ == '__main__':
    unittest.main()
