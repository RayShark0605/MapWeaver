"""私有SQLite组件的逐符号/源码身份门；微型COFF不代替实际后端。"""

import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest
from copy import deepcopy

ROOT = Path(__file__).resolve().parents[2]
SUPPORT = Path(__file__).with_name('support')
sys.path.insert(0, str(SUPPORT))
sys.path.insert(0, str(ROOT / 'dependencies/operation'))
from coff_fixture import MakeArchive, MakeObject, Section, Symbol
from ArchiveInventory import InspectArchive
from NamespaceArchives import RewriteArchive


class SqliteComponentTests(unittest.TestCase):
    def setUp(self):
        module = SUPPORT / 'prepare_sqlite_component.py'
        self.assertTrue(module.is_file(), 'Missing implementation: private SQLite component preparation')
        spec = importlib.util.spec_from_file_location('sqlite_component', module)
        self.helper = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.helper)
        self.temporary = tempfile.TemporaryDirectory(prefix='sqlite-component-')
        self.addCleanup(self.temporary.cleanup)
        self.directory = Path(self.temporary.name)

    def Archive(self, extra=(), startup=False, directive=None, foreignObject=False):
        names = ['OperationSqlite.c.obj', 'OperationSqliteMutex.cpp.obj', 'OperationDatabaseVfs.cpp.obj', 'SqliteProbe.cpp.obj']
        if foreignObject:
            names[-1] = 'Foreign.cpp.obj'
        objects = []
        indices = []
        for index, name in enumerate(names):
            sections = [Section('.text', b'\x90' * 8, characteristics=0x60500020)]
            symbols = [Symbol('sqlite3_open_v2' if index == 0 else 'Owned' + str(index), section=1, symbolType=0x20)]
            if index == 0:
                symbols.extend(Symbol(item) for item in extra)
                if startup:
                    sections.append(Section('.CRT$XCU', relocations=[(0, 0, 1)]))
                if directive is not None:
                    sections.append(Section('.drectve', directive.encode('utf-8')))
            objects.append((name, MakeObject(sections, symbols)))
            indices.append((symbols[0]['name'], index))
        data = MakeArchive(objects, indices)
        path = self.directory / 'raw.lib'
        path.write_bytes(data)
        return InspectArchive(path, hashlib.sha256(data).hexdigest()), data

    def test_sqlite_definitions_are_renamed_not_given_to_host(self):
        record, data = self.Archive(extra=['memcpy', 'MapWeaverOperationMalloc'])
        policy = self.helper.BuildPolicy(record, data)
        self.assertEqual(policy['rename']['sqlite3_open_v2'], 'MapWeaverOperationSqlitePrivate_sqlite3_open_v2')
        self.assertEqual(policy['preserve']['MapWeaverOperationMalloc'], 'bridge-entry')
        self.assertEqual(policy['preserve']['memcpy'], 'platform-primitive')

    def test_unclassified_heap_import_is_rejected(self):
        record, data = self.Archive(extra=['malloc'])
        with self.assertRaisesRegex(self.helper.SqliteComponentError, 'unclassified'):
            self.helper.BuildPolicy(record, data)

    def test_unclassified_runtime_import_is_rejected(self):
        record, data = self.Archive(extra=['__imp_UnknownRuntime'])
        with self.assertRaisesRegex(self.helper.SqliteComponentError, 'unclassified'):
            self.helper.BuildPolicy(record, data)

    def test_std_spelling_does_not_authorize_unknown_import(self):
        record, data = self.Archive(extra=['?UnknownOwned@std@@YAXXZ'])
        with self.assertRaisesRegex(self.helper.SqliteComponentError, 'unclassified'):
            self.helper.BuildPolicy(record, data)

    def test_known_localtime_import_remains_deferred(self):
        record, data = self.Archive(extra=['__imp__localtime64_s'])
        policy = self.helper.BuildPolicy(record, data)
        self.assertEqual(policy['preserve']['__imp__localtime64_s'], 'runtime-owned-deferred')

    def test_startup_registration_is_rejected(self):
        record, data = self.Archive(startup=True)
        with self.assertRaisesRegex(self.helper.SqliteComponentError, 'startup'):
            self.helper.BuildPolicy(record, data)

    def test_foreign_object_is_rejected(self):
        record, data = self.Archive(foreignObject=True)
        with self.assertRaisesRegex(self.helper.SqliteComponentError, 'objects'):
            self.helper.BuildPolicy(record, data)

    def test_foreign_default_library_directive_is_rejected(self):
        record, data = self.Archive(directive=' /DEFAULTLIB:"foreign.lib" ')
        with self.assertRaisesRegex(self.helper.SqliteComponentError, 'directive'):
            self.helper.BuildPolicy(record, data)

    def test_source_identity_changes_with_header_and_tool(self):
        source = self.directory / 'source'
        for name in self.helper.SOURCE_INPUTS:
            path = source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode('ascii'))
        before = self.helper.SourceIdentity(source)
        (source / 'src/warp/native/OperationSqlite.h').write_bytes(b'changed owning contract')
        after = self.helper.SourceIdentity(source)
        self.assertNotEqual(before['signature'], after['signature'])
        self.assertEqual(set(before['inputs']), set(self.helper.SOURCE_INPUTS))
        (source / 'tests/operation_backend/support/prepare_sqlite_component.py').write_bytes(b'changed helper')
        self.assertNotEqual(after['signature'], self.helper.SourceIdentity(source)['signature'])

    def test_source_signature_is_bound_into_actual_object_bytes(self):
        signature = 'a' * 64
        data = MakeArchive([('identity.obj', MakeObject([Section('.rdata', signature.encode('ascii') + b'\0')], [Symbol('MapWeaverOperationSqliteBuildIdentity', section=1)]))], [('MapWeaverOperationSqliteBuildIdentity', 0)])
        path = self.directory / 'identity.lib'
        path.write_bytes(data)
        record = InspectArchive(path, hashlib.sha256(data).hexdigest())
        self.helper.VerifyBuildIdentity(record, data, signature)
        with self.assertRaisesRegex(self.helper.SqliteComponentError, 'identity'):
            self.helper.VerifyBuildIdentity(record, data, 'b' * 64)


    def CompileCommands(self):
        definitions = ' '.join('-D' + value for value in ('SQLITE_THREADSAFE=1','SQLITE_OS_OTHER=1','SQLITE_OMIT_SHARED_CACHE=1','SQLITE_OMIT_LOAD_EXTENSION=1',
            'SQLITE_DEFAULT_CACHE_SIZE=-2048','SQLITE_MAX_MMAP_SIZE=0','SQLITE_USE_URI=0','SQLITE_TEMP_STORE=3','SQLITE_ZERO_MALLOC=1','SQLITE_OMIT_DESERIALIZE=1'))
        names = ('src/warp/native/OperationSqlite.c','src/warp/native/OperationSqliteMutex.cpp','src/warp/native/OperationDatabaseVfs.cpp','tests/operation_backend/support/SqliteProbe.cpp')
        return [{'file':str(ROOT / name), 'command':'cl.exe /O2 /DNDEBUG -MD ' + definitions + (' -std:c++17' if name.endswith('.cpp') else '')} for name in names]

    def test_compile_profile_requires_exact_sqlite_definitions(self):
        commands = self.CompileCommands()
        self.helper.VerifyCompileCommands(commands, ROOT)
        for changed in (' -DSQLITE_THREADSAFE=0',' -DSQLITE_OMIT_PROGRESS_CALLBACK=1',' -DSQLITE_WIN32_MALLOC=1',' -DOTHER=1'):
            altered = deepcopy(commands)
            altered[0]['command'] += changed
            with self.assertRaisesRegex(self.helper.SqliteComponentError, 'compile definition'):
                self.helper.VerifyCompileCommands(altered, ROOT)

    def test_compile_profile_rejects_wrong_crt_language_or_source(self):
        for field, replacement in (('MD','MT'),('c++17','c++20'),('OperationSqliteMutex.cpp','Foreign.cpp')):
            commands = self.CompileCommands()
            index = 0 if field == 'MD' else 1
            key = 'file' if field.endswith('.cpp') else 'command'
            commands[index][key] = commands[index][key].replace(field,replacement)
            with self.assertRaises(self.helper.SqliteComponentError):
                self.helper.VerifyCompileCommands(commands, ROOT)

    def test_private_payload_must_match_actual_namespace_rewrite(self):
        record,data = self.Archive(extra=['memcpy','MapWeaverOperationMalloc'])
        policy = self.helper.BuildPolicy(record,data)
        output = self.directory / 'private.lib'
        rewritten = RewriteArchive((self.directory / 'raw.lib').resolve(),record['sourceSha256'],policy,output.resolve())
        privateData = output.read_bytes()
        private = InspectArchive(output,rewritten['outputSha256'])
        self.helper.VerifyRewrite(record,data,private,privateData,policy)
        changed = bytearray(privateData)
        obj = private['objects'][0]
        changed[obj['dataOffset'] + obj['sections'][0]['rawOffset']] ^= 1
        output.write_bytes(changed)
        tampered = InspectArchive(output,hashlib.sha256(changed).hexdigest())
        with self.assertRaisesRegex(self.helper.SqliteComponentError, 'rewrite'):
            self.helper.VerifyRewrite(record,data,tampered,changed,policy)

    def LinkMap(self):
        rows = []
        for name in ('sqlite3_config','sqlite3_initialize','sqlite3_shutdown','sqlite3_open_v2','sqlite3_close','sqlite3_step','sqlite3_mutex_enter'):
            rows.append(' 0001:00000000 MapWeaverOperationSqlitePrivate_' + name + ' 0000000140001000 f private:OperationSqlite.c.obj')
        for name in ('sqlite3_open_v2','sqlite3_step','sqlite3_finalize','sqlite3_close'):
            rows.append(' 0001:00000000 ' + name + ' 0000000140002000 f sqlite3:sqlite3.c.obj')
        for name in ('MapWeaverOperationMalloc','MapWeaverOperationAlignedMalloc','MapWeaverOperationRealloc','MapWeaverOperationFree'):
            rows.append(' 0001:00000000 ' + name + ' 0000000140004000 f OperationMemory.cpp.obj')
        rows.append(' 0001:00000000 MapWeaverOperationCreateSqliteDatabase 0000000140003000 f private:OperationDatabaseVfs.cpp.obj')
        return '\n'.join(rows)

    def test_link_map_keeps_private_and_host_sqlite_separate(self):
        self.helper.VerifyLinkMap(self.LinkMap())

    def test_link_map_rejects_private_function_from_host(self):
        text = self.LinkMap().replace('private:OperationSqlite.c.obj','sqlite3:sqlite3.c.obj')
        with self.assertRaisesRegex(self.helper.SqliteComponentError, 'link map'):
            self.helper.VerifyLinkMap(text)

    def test_link_map_rejects_missing_or_duplicate_host_function(self):
        for text in (self.LinkMap().replace(' sqlite3_step ',' missing_host_step '), self.LinkMap() + '\n 0001:00000000 sqlite3_step 0000000140002000 f private:OperationSqlite.c.obj'):
            with self.assertRaisesRegex(self.helper.SqliteComponentError, 'link map'):
                self.helper.VerifyLinkMap(text)

    def IdentityArchive(self, signatures, swapped=False):
        identities = [('OperationSqlite.c.obj','MapWeaverOperationSqliteBuildIdentity'),
            ('OperationSqliteMutex.cpp.obj','MapWeaverOperationSqliteMutexBuildIdentity'),
            ('OperationDatabaseVfs.cpp.obj','MapWeaverOperationDatabaseVfsBuildIdentity'),
            ('SqliteProbe.cpp.obj','OperationSqliteProbeBuildIdentity')]
        objects = []
        for index,(member,symbol) in enumerate(identities):
            if swapped and index in (1,2):
                symbol = identities[3 - index][1]
            objects.append((member,MakeObject([Section('.rdata',signatures[index].encode('ascii') + b'\0')],[Symbol(symbol,section=1)])))
        data = MakeArchive(objects,[(symbol,index) for index,(_,symbol) in enumerate(identities)])
        # 交换标记的变体同时保持真实linker索引，避免把解析错误误当身份拒绝。
        if swapped:
            indices = [(identities[3 - index][1] if index in (1,2) else symbol,index) for index,(_,symbol) in enumerate(identities)]
            data = MakeArchive(objects,indices)
        path = self.directory / 'identities.lib'
        path.write_bytes(data)
        return InspectArchive(path,hashlib.sha256(data).hexdigest()),data

    def test_every_compilation_unit_binds_its_own_source_identity(self):
        record,data = self.IdentityArchive(['a' * 64] * 4)
        self.helper.VerifyBuildIdentities(record,data,'a' * 64)

    def test_new_c_identity_cannot_rebind_any_old_cpp_member(self):
        for staleIndex in (1,2,3):
            signatures = ['a' * 64] * 4
            signatures[staleIndex] = 'b' * 64
            record,data = self.IdentityArchive(signatures)
            with self.assertRaisesRegex(self.helper.SqliteComponentError,'identity'):
                self.helper.VerifyBuildIdentities(record,data,'a' * 64)

    def test_identity_symbol_must_reside_in_its_own_member(self):
        record,data = self.IdentityArchive(['a' * 64] * 4,swapped=True)
        with self.assertRaisesRegex(self.helper.SqliteComponentError,'identity'):
            self.helper.VerifyBuildIdentities(record,data,'a' * 64)

    def test_receipt_cannot_hide_known_deferred_runtime_or_counts(self):
        record,data = self.Archive(extra=['__imp__localtime64_s'])
        policy = self.helper.BuildPolicy(record,data)
        receipt = {'runtimeOwnedDeferred':['__imp__localtime64_s'],'numRenamedSymbols':len(policy['rename']),'numPreservedSymbols':len(policy['preserve'])}
        self.helper.VerifyPolicyReceipt(receipt,policy)
        for field,value in [('runtimeOwnedDeferred',[]),('numRenamedSymbols',0),('numPreservedSymbols',0)]:
            changed = dict(receipt)
            changed[field] = value
            with self.assertRaisesRegex(self.helper.SqliteComponentError,'policy'):
                self.helper.VerifyPolicyReceipt(changed,policy)


if __name__ == '__main__':
    unittest.main(verbosity=2)
