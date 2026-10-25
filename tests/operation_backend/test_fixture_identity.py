"""验证具名私有夹具绑定，旧库/旧接缝不能靠残留CMake缓存接入。"""

import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
MODULE = Path(__file__).with_name('support') / 'prepare_native_fixture.py'


class FixtureIdentityTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(MODULE.is_file(), 'Missing implementation: native fixture identity gate')
        sys.path.insert(0, str(ROOT / 'dependencies/operation'))
        self.addCleanup(sys.path.remove, str(ROOT / 'dependencies/operation'))
        spec = importlib.util.spec_from_file_location('fixture_identity', MODULE)
        self.helper = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.helper)
        self.directory = tempfile.TemporaryDirectory(prefix='operation-identity-')
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.original = self.root / 'original.lib'
        self.output = self.root / 'private.lib'
        self.original.write_bytes(b'original identity fixture')
        self.output.write_bytes(b'derived identity fixture')
        self.paths = ['src/warp/OperationBridge.h', 'src/warp/native/OperationAllocators.cpp',
                      'src/warp/native/OperationBoundary.h',
                      'tests/operation_backend/support/NativeFixture.h', 'tests/operation_backend/support/NativeFixture.cpp',
                      'dependencies/operation/ArchiveInventory.py', 'dependencies/operation/NamespaceArchives.py',
                      'tests/operation_backend/support/prepare_native_fixture.py']
        identities = {}
        for name in self.paths:
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode())
            identities[name] = hashlib.sha256(path.read_bytes()).hexdigest()
        self.receipt = {'schemaVersion': 1, 'kind': 'operation-native-fixture', 'qualification': 'NotQualified',
                        'mode': 'closed',
                        'sourceSha256': hashlib.sha256(self.original.read_bytes()).hexdigest(),
                        'outputSha256': hashlib.sha256(self.output.read_bytes()).hexdigest(), 'sourceInputs': identities,
                        'configuration': {'language': 'C++17', 'crt': 'MD', 'configuration': 'Release', 'compiler': 'MSVC'}}

    def Verify(self):
        return self.helper.VerifyFixtureBindings(self.receipt, self.root, self.original, self.output)

    def test_exact_fixture_bindings_pass_without_claiming_backend_go(self):
        self.assertIsNone(self.Verify())
        self.assertEqual(self.receipt['qualification'], 'NotQualified')

    def test_changed_header_is_rejected_before_link(self):
        (self.root / 'src/warp/OperationBridge.h').write_bytes(b'changed layout')
        with self.assertRaisesRegex(self.helper.FixtureError, 'source'):
            self.Verify()

    def test_missing_manifest_entry_cannot_hide_a_changed_helper(self):
        del self.receipt['sourceInputs'][self.paths[-1]]
        with self.assertRaisesRegex(self.helper.FixtureError, 'source|manifest'):
            self.Verify()

    def test_foreign_manifest_entry_is_not_read(self):
        self.receipt['sourceInputs']['../foreign'] = '0' * 64
        with self.assertRaisesRegex(self.helper.FixtureError, 'source|manifest'):
            self.Verify()

    def test_wrong_original_or_private_library_is_rejected(self):
        for path in (self.original, self.output):
            before = path.read_bytes()
            path.write_bytes(b'wrong library')
            with self.subTest(path=path.name), self.assertRaisesRegex(self.helper.FixtureError, 'archive'):
                self.Verify()
            path.write_bytes(before)

    def test_debug_or_falsely_qualified_receipt_is_rejected(self):
        self.receipt['configuration']['crt'] = 'MDd'
        with self.assertRaisesRegex(self.helper.FixtureError, 'configuration'):
            self.Verify()
        self.receipt['configuration']['crt'] = 'MD'
        self.receipt['qualification'] = 'Satisfied'
        with self.assertRaisesRegex(self.helper.FixtureError, 'qualification'):
            self.Verify()

    def test_crossing_receipt_cannot_enter_closed_fixture(self):
        self.receipt['mode'] = 'crossing-observation'
        with self.assertRaisesRegex(self.helper.FixtureError, 'mode'):
            self.Verify()

    def test_legacy_missing_mode_is_not_implicitly_closed(self):
        del self.receipt['mode']
        with self.assertRaisesRegex(self.helper.FixtureError, 'mode'):
            self.Verify()


if __name__ == '__main__':
    unittest.main()
