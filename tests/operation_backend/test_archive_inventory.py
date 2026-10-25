"""归档清点的实际字节/CLI行为；真值由微型格式字面量而非被测解析器产生。"""

import hashlib
import importlib.util
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from support.coff_fixture import MakeArchive, MakeObject, Member, Section, SectionAux, StartupObject, Symbol, WeakAux


ROOT = Path(__file__).resolve().parents[2]
MODULE = ROOT / 'dependencies/operation/ArchiveInventory.py'


class ArchiveInventoryTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(MODULE.is_file(), 'Missing implementation: read-only ArchiveInventory.py')
        spec = importlib.util.spec_from_file_location('operation_archive_inventory', MODULE)
        self.inventory = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.inventory)
        self.directory = tempfile.TemporaryDirectory(prefix='operation-inventory-')
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)

    def Inspect(self, data):
        path = self.root / 'input.lib'
        path.write_bytes(data)
        return self.inventory.InspectArchive(path, hashlib.sha256(data).hexdigest())

    def Reject(self, data, reason):
        with self.assertRaisesRegex(self.inventory.InventoryError, reason):
            self.Inspect(data)

    def OneObject(self, data=None, name='fixture.obj'):
        return MakeArchive([(name, data if data is not None else StartupObject())], [('InitializeOwnedObject', 0)])

    def test_real_symbol_indices_skip_auxiliary_records_and_resolve_startup(self):
        result = self.Inspect(self.OneObject())
        self.assertEqual((result['schemaVersion'], result['kind'], result['qualification']), (1, 'archive-observation', 'NotQualified'))
        obj = result['objects'][0]
        self.assertEqual(obj['format'], 'coff-x64')
        self.assertEqual([symbol['index'] for symbol in obj['symbols']], [0, 2, 3, 4, 6, 7, 9])
        self.assertEqual(obj['externalDefinitions'], ['InitializeOwnedObject'])
        self.assertEqual(obj['undefinedExternals'], ['ExternalAllocation', 'FallbackAllocation'])
        self.assertEqual(obj['weakReferences'], [{'symbolIndex': 4, 'name': 'WeakAllocation', 'targetIndex': 6, 'targetName': 'FallbackAllocation', 'search': 3}])
        self.assertEqual(obj['startupReferences'], [{'sectionIndex': 2, 'sectionName': '.CRT$XCU', 'offset': 0, 'symbolIndex': 2, 'symbolName': 'InitializeOwnedObject', 'type': 1}])
        self.assertEqual(result['summary']['numStartupReferences'], 1)
        self.assertEqual(result['summary']['numObjectMembers'], 1)

    def test_long_member_section_and_symbol_names_remain_exact(self):
        result = self.Inspect(self.OneObject(name='objects/long-compilation-unit.cpp.obj'))
        self.assertEqual(result['objects'][0]['memberName'], 'objects/long-compilation-unit.cpp.obj')
        self.assertEqual(result['objects'][0]['sections'][0]['name'], '.text$private')
        self.assertEqual(result['objects'][0]['symbols'][1]['name'], 'InitializeOwnedObject')

    def test_both_linker_indices_keep_actual_member_offsets(self):
        result = self.Inspect(self.OneObject())
        expected = [{'name': 'InitializeOwnedObject', 'memberOffset': result['objects'][0]['memberOffset']}]
        self.assertEqual(result['linkerMembers'][0]['symbols'], expected)
        self.assertEqual(result['linkerMembers'][1]['symbols'], expected)

    def test_comdat_association_is_a_section_index_not_a_symbol_index(self):
        obj = MakeObject([Section('.text', characteristics=0x60501020), Section('.xdata', characteristics=0x40301040)],
                         [Symbol('.text', section=1, storage=3, auxiliary=[SectionAux(8, selection=2)]),
                          Symbol('Entry', section=1, symbolType=0x20),
                          Symbol('.xdata', section=2, storage=3, auxiliary=[SectionAux(8, selection=5, association=1)])])
        result = self.Inspect(MakeArchive([('comdat.obj', obj)], [('Entry', 0)]))
        self.assertEqual(result['objects'][0]['sections'][1]['comdat'], {'selection': 5, 'associatedSection': 1})

    def test_data_definitions_include_local_raw_owners_without_startup_registration(self):
        data = MakeObject([Section('.data', b'\0' * 24, characteristics=0xC0400040),
                           Section('.rdata', b'literal\0', characteristics=0x40300040),
                           Section('.text', b'\x90' * 8, characteristics=0x60500020)],
                          [Symbol('cachePointer', section=1, storage=3),
                           Symbol('cacheCount', section=1, value=16, symbolType=4),
                           Symbol('literal', section=2),
                           Symbol('ReadCache', section=3, symbolType=0x20)])
        result = self.Inspect(MakeArchive([('cache.obj', data)]))
        obj = result['objects'][0]
        self.assertEqual(obj['startupReferences'], [])
        self.assertEqual(obj['storageDefinitions'], [
            {'symbolIndex': 0, 'name': 'cachePointer', 'storageClass': 3, 'sectionIndex': 1, 'sectionName': '.data', 'offset': 0, 'sectionNumBytes': 24, 'sectionAlignment': 8, 'writable': True, 'threadLocal': False},
            {'symbolIndex': 1, 'name': 'cacheCount', 'storageClass': 2, 'sectionIndex': 1, 'sectionName': '.data', 'offset': 16, 'sectionNumBytes': 24, 'sectionAlignment': 8, 'writable': True, 'threadLocal': False},
            {'symbolIndex': 2, 'name': 'literal', 'storageClass': 2, 'sectionIndex': 2, 'sectionName': '.rdata', 'offset': 0, 'sectionNumBytes': 8, 'sectionAlignment': 4, 'writable': False, 'threadLocal': False}])
        self.assertEqual(result['summary']['numStorageDefinitions'], 3)
        self.assertEqual(result['qualification'], 'NotQualified')

    def test_data_aliases_and_padding_do_not_turn_section_size_into_object_size(self):
        data = MakeObject([Section('.data', b'\0' * 32, characteristics=0xC0500040)],
                          [Symbol('first', section=1), Symbol('sameAddress', section=1),
                           Symbol('next', section=1, value=16), Symbol('end', section=1, value=32)])
        result = self.Inspect(MakeArchive([('aliases.obj', data)]))
        entries = result['objects'][0]['storageDefinitions']
        self.assertEqual([(entry['name'], entry['offset']) for entry in entries], [('first', 0), ('sameAddress', 0), ('next', 16), ('end', 32)])
        self.assertTrue(all(entry['sectionNumBytes'] == 32 and entry['sectionAlignment'] == 16 for entry in entries))
        self.assertTrue(all('numBytes' not in entry and 'alignment' not in entry and 'ownership' not in entry for entry in entries))

    def test_lifetime_sections_record_tls_and_nonrelocatable_crt_bytes(self):
        data = MakeObject([Section('.tls$AAA', b'\0' * 8, characteristics=0xC0400040),
                           Section('.CRT$XPU', b'\x01\0\0\0\0\0\0\0'),
                           Section('.CRT$XCU', b'')],
                          [Symbol('tlsPointer', section=1, storage=3), Symbol('_Init_thread_header'),
                           Symbol('_Init_thread_epoch'), Symbol('atexit'), Symbol('__tlregdtor'), Symbol('OtherImport')])
        result = self.Inspect(MakeArchive([('lifetime.obj', data)]))
        obj = result['objects'][0]
        self.assertEqual(obj['startupReferences'], [])
        self.assertEqual(obj['storageDefinitions'][0]['threadLocal'], True)
        self.assertEqual(obj['lifetimeImports'], ['_Init_thread_header', '_Init_thread_epoch', 'atexit', '__tlregdtor'])
        self.assertEqual(obj['lifetimeSections'], [
            {'sectionIndex': 1, 'sectionName': '.tls$AAA', 'numBytes': 8, 'dataSha256': hashlib.sha256(b'\0' * 8).hexdigest(), 'numRelocations': 0},
            {'sectionIndex': 2, 'sectionName': '.CRT$XPU', 'numBytes': 8, 'dataSha256': hashlib.sha256(b'\x01\0\0\0\0\0\0\0').hexdigest(), 'numRelocations': 0},
            {'sectionIndex': 3, 'sectionName': '.CRT$XCU', 'numBytes': 0, 'dataSha256': hashlib.sha256(b'').hexdigest(), 'numRelocations': 0}])
        self.assertEqual(result['summary']['numLifetimeSections'], 3)

    def test_unwind_metadata_is_not_misreported_as_owning_data(self):
        data = MakeObject([Section('.xdata', b'\0' * 8), Section('.pdata', b'\0' * 12), Section('.custom', b'\0' * 8)],
                          [Symbol('$unwind', section=1, storage=3), Symbol('$pdata', section=2, storage=3),
                           Symbol('unfamiliarData', section=3, storage=3)])
        result = self.Inspect(MakeArchive([('metadata.obj', data)]))
        self.assertEqual([entry['name'] for entry in result['objects'][0]['storageDefinitions']], ['unfamiliarData'])
        self.assertEqual(result['qualification'], 'NotQualified')

    def test_uninitialized_tls_extent_is_not_materialized_or_given_a_fake_file_digest(self):
        data = bytearray(MakeObject([Section('.tls$BSS', b'', characteristics=0xC0400080)], [Symbol('tlsBuffer', section=1, storage=3)]))
        struct.pack_into('<I', data, 20 + 16, 512 * 1024)
        result = self.Inspect(MakeArchive([('tlsbss.obj', data)]))
        self.assertEqual(result['objects'][0]['lifetimeSections'], [
            {'sectionIndex': 1, 'sectionName': '.tls$BSS', 'numBytes': 512 * 1024, 'dataSha256': None, 'numRelocations': 0}])

    def test_storage_symbol_outside_its_section_or_reserved_alignment_is_rejected(self):
        for position, flags, reason in ((9, 0xC0300040, 'storage.*range'), (0, 0xC0F00040, 'alignment')):
            with self.subTest(position=position, flags=flags):
                data = MakeObject([Section('.data', b'\0' * 8, characteristics=flags)], [Symbol('pointer', section=1, value=position)])
                self.Reject(MakeArchive([('badstorage.obj', data)]), reason)

    def test_unknown_digest_is_rejected_before_format_parsing(self):
        path = self.root / 'bad.lib'
        path.write_bytes(b'bad format')
        with self.assertRaisesRegex(self.inventory.InventoryError, 'digest'):
            self.inventory.InspectArchive(path, '0' * 64)

    def test_malformed_expected_digest_is_rejected(self):
        path = self.root / 'input.lib'
        path.write_bytes(self.OneObject())
        for digest in ('', 'f' * 63, 'g' * 64, 'f' * 64 + '\n'):
            with self.subTest(digest=digest), self.assertRaisesRegex(self.inventory.InventoryError, 'digest'):
                self.inventory.InspectArchive(path, digest)

    def test_duplicate_member_names_are_not_silently_collapsed(self):
        self.Reject(MakeArchive([('same.obj', StartupObject()), ('same.obj', StartupObject())]), 'duplicate')

    def test_unknown_member_and_non_coff_formats_fail_closed(self):
        for payload in (b'\x7fELF' + b'\0' * 80, b'BC\xc0\xde' + b'\0' * 80, b'\0\0\xff\xff' + b'\0' * 80):
            with self.subTest(payload=payload[:4]):
                self.Reject(MakeArchive([('foreign.obj', payload)]), 'unsupported')
        self.Reject(b'!<arch>\n' + Member('/<HYBRIDMAP>/', b'\0' * 12), 'unsupported')

    def test_truncation_at_headers_tables_and_odd_padding_is_rejected(self):
        data = self.OneObject()
        for length in (0, 7, 8, 20, 67, 70, len(data) - 1, len(data) - 19):
            with self.subTest(length=length):
                self.Reject(data[:length], 'archive|member|truncated|padding')

    def test_archive_header_size_and_signature_are_validated(self):
        data = bytearray(self.OneObject())
        data[8 + 48:8 + 58] = b'-1        '
        self.Reject(data, 'size')
        data = bytearray(self.OneObject())
        data[8 + 58:8 + 60] = b'xx'
        self.Reject(data, 'header')

    def test_long_member_reference_requires_a_name_boundary(self):
        data = b'!<arch>\n' + Member('//', b'long-object.obj\0') + Member('/1', StartupObject())
        self.Reject(data, 'long.*name')

    def test_symbol_table_and_string_offsets_cannot_escape_object(self):
        original = StartupObject()
        for position, value in ((8, 0xfffffff0), (12, 0xffffffff)):
            data = bytearray(original)
            struct.pack_into('<I', data, position, value)
            with self.subTest(position=position):
                self.Reject(self.OneObject(data), 'symbol')
        data = bytearray(original)
        symbolOffset = struct.unpack_from('<I', data, 8)[0]
        struct.pack_into('<II', data, symbolOffset, 0, 0xfffffff0)
        self.Reject(self.OneObject(data), 'string|name')

    def test_unterminated_long_symbol_name_is_rejected(self):
        data = bytearray(StartupObject())
        data[-1] = 65
        self.Reject(self.OneObject(data), 'unterminated|string')

    def test_auxiliary_count_cannot_escape_symbol_table(self):
        data = bytearray(StartupObject())
        symbolOffset = struct.unpack_from('<I', data, 8)[0]
        data[symbolOffset + 17] = 255
        self.Reject(self.OneObject(data), 'auxiliary')

    def test_weak_alias_cannot_reference_auxiliary_or_outside_symbol(self):
        for target in (1, 999):
            obj = MakeObject([Section('.text')], [Symbol('Weak', storage=105, auxiliary=[WeakAux(target)]), Symbol('Target')])
            with self.subTest(target=target):
                self.Reject(MakeArchive([('weak.obj', obj)]), 'weak.*target')

    def test_weak_alias_cycle_is_not_a_resolved_dependency(self):
        obj = MakeObject([Section('.text')], [Symbol('Left', storage=105, auxiliary=[WeakAux(2)]), Symbol('Right', storage=105, auxiliary=[WeakAux(0)])])
        self.Reject(MakeArchive([('cycle.obj', obj)]), 'weak.*cycle')

    def test_relocation_cannot_reference_auxiliary_or_outside_symbol(self):
        for target in (1, 999):
            obj = MakeObject([Section('.CRT$XCU', relocations=[(0, target, 1)])],
                             [Symbol('.CRT$XCU', section=1, storage=3, auxiliary=[SectionAux(8, 1)]), Symbol('Init', section=1)])
            with self.subTest(target=target):
                self.Reject(MakeArchive([('reloc.obj', obj)]), 'relocation.*symbol')

    def test_section_data_and_relocation_tables_cannot_overlap_symbols(self):
        for field in (20 + 20, 60 + 24):
            data = bytearray(StartupObject())
            struct.pack_into('<I', data, field, struct.unpack_from('<I', data, 8)[0])
            with self.subTest(field=field):
                self.Reject(self.OneObject(data), 'section|relocation|overlap')

    def test_comdat_association_requires_existing_different_section(self):
        for association in (0, 1, 8):
            obj = MakeObject([Section('.text', characteristics=0x60501020)],
                             [Symbol('.text', section=1, storage=3, auxiliary=[SectionAux(8, selection=5, association=association)])])
            with self.subTest(association=association):
                self.Reject(MakeArchive([('association.obj', obj)]), 'COMDAT')

    def test_relocation_pointer_must_cover_the_entire_encoded_value(self):
        obj = MakeObject([Section('.CRT$XCU', relocations=[(4, 0, 1)])], [Symbol('Init', section=1)])
        self.Reject(MakeArchive([('edge.obj', obj)]), 'relocation')

    def test_associative_comdat_cycle_cannot_be_an_owning_group(self):
        obj = MakeObject([Section('.text', characteristics=0x60501020), Section('.xdata', characteristics=0x40301040)],
                         [Symbol('.text', section=1, storage=3, auxiliary=[SectionAux(8, selection=5, association=2)]),
                          Symbol('.xdata', section=2, storage=3, auxiliary=[SectionAux(8, selection=5, association=1)])])
        self.Reject(MakeArchive([('cycle.obj', obj)]), 'COMDAT.*cycle')

    def test_duplicate_section_auxiliary_does_not_silently_replace_selection(self):
        obj = MakeObject([Section('.text', characteristics=0x60501020)],
                         [Symbol('.text', section=1, storage=3, auxiliary=[SectionAux(8, selection=2)]),
                          Symbol('.text', section=1, storage=3, auxiliary=[SectionAux(8, selection=1)])])
        self.Reject(MakeArchive([('duplicate.obj', obj)]), 'duplicate.*section')

    def test_overflow_relocations_exclude_the_count_marker(self):
        # 65535 条真正重定位加一条计数标记；不把标记的 65536 当成段内写入。
        obj = bytearray(MakeObject([Section('.text', relocations=[(0, 0, 1)] * 65535)], [Symbol('Entry', section=1)]))
        relocationOffset = struct.unpack_from('<I', obj, 44)[0]
        symbolOffset = struct.unpack_from('<I', obj, 8)[0]
        obj[relocationOffset:relocationOffset] = struct.pack('<IIH', 65536, 0, 0)
        struct.pack_into('<I', obj, 8, symbolOffset + 10)
        struct.pack_into('<I', obj, 56, 0x41300040)
        result = self.Inspect(MakeArchive([('overflow.obj', obj)], [('Entry', 0)]))
        section = result['objects'][0]['sections'][0]
        self.assertEqual((section['numRelocations'], section['relocationHeaderEntries']), (65535, 1))
        self.assertEqual(section['relocations'][0], {'offset': 0, 'symbolIndex': 0, 'symbolName': 'Entry', 'type': 1})
        self.assertEqual(len(section['relocations']), 65535)

    def test_overflow_flag_without_full_count_cannot_hide_relocations(self):
        obj = bytearray(StartupObject())
        struct.pack_into('<I', obj, 56, 0x61500020)
        self.Reject(self.OneObject(obj), 'overflow')

    def test_unknown_machine_optional_header_and_line_table_fail_closed(self):
        self.Reject(self.OneObject(MakeObject([Section('.text')], [Symbol('Entry', section=1)], machine=0x14c)), 'unsupported')
        for offset in (16, 20 + 34):
            data = bytearray(StartupObject())
            struct.pack_into('<H', data, offset, 1)
            with self.subTest(offset=offset):
                self.Reject(self.OneObject(data), 'unsupported|line')

    def test_linker_indices_must_reference_object_member_headers(self):
        data = bytearray(self.OneObject())
        struct.pack_into('>I', data, 8 + 60 + 4, 9)
        self.Reject(data, 'linker.*offset')

    def test_linker_name_must_be_an_actual_object_definition(self):
        self.Reject(MakeArchive([('fixture.obj', StartupObject())], [('MissingDefinition', 0)]), 'linker.*definition')

    def test_unreferenced_object_with_no_symbols_is_still_observed(self):
        obj = struct.pack('<HHIIIHH', 0x8664, 1, 0, 0, 0, 0, 0)
        obj += struct.pack('<8sIIIIIIHHI', b'.bss\0\0\0\0', 0, 0, 16, 0, 0, 0, 0, 0, 0xC0300080)
        result = self.Inspect(MakeArchive([('empty.obj', obj)]))
        self.assertEqual(result['objects'][0]['symbols'], [])
        self.assertEqual(result['objects'][0]['sections'][0]['numRawBytes'], 16)

    def RunCli(self, path, digest, output):
        return subprocess.run([sys.executable, '-X', 'utf8', '-B', str(MODULE), 'inspect', '--archive', str(path),
                               '--sha256', digest, '--output', str(output)], capture_output=True, text=True, encoding='utf-8', timeout=15)

    def test_cli_success_writes_observation_without_changing_input(self):
        data = self.OneObject()
        path = self.root / 'input.lib'
        path.write_bytes(data)
        output = self.root / 'result.json'
        result = self.RunCli(path, hashlib.sha256(data).hexdigest(), output)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(path.read_bytes(), data)
        record = json.loads(output.read_text(encoding='utf-8'))
        self.assertEqual(record['qualification'], 'NotQualified')
        self.assertEqual(record['sourceSha256'], hashlib.sha256(data).hexdigest())

    def test_cli_never_overwrites_existing_output_even_if_it_is_input(self):
        data = self.OneObject()
        path = self.root / 'input.lib'
        path.write_bytes(data)
        output = self.root / 'result.json'
        output.write_bytes(b'owned by another caller')
        for target in (output, path):
            with self.subTest(target=target.name):
                before = target.read_bytes()
                result = self.RunCli(path, hashlib.sha256(data).hexdigest(), target)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(target.read_bytes(), before)

    def test_cli_invalid_input_does_not_create_success_output(self):
        path = self.root / 'bad.lib'
        path.write_bytes(b'bad')
        output = self.root / 'result.json'
        result = self.RunCli(path, hashlib.sha256(b'bad').hexdigest(), output)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(output.exists())

    def test_module_import_has_no_file_or_stdout_side_effect(self):
        code = 'import importlib.util; s=importlib.util.spec_from_file_location("inventory",' + repr(str(MODULE)) + ');m=importlib.util.module_from_spec(s);s.loader.exec_module(m)'
        before = sorted(self.root.iterdir())
        result = subprocess.run([sys.executable, '-X', 'utf8', '-B', '-c', code], cwd=self.root, capture_output=True, timeout=15)
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b'', b''))
        self.assertEqual(sorted(self.root.iterdir()), before)


if __name__ == '__main__':
    unittest.main()
