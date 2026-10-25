"""对实际锁定源文件运行CMake派生，不以源码文本grep代替准备行为。"""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
RELATIVE = 'src/iso19111/coordinatesystem.cpp'
PATCH = ROOT / 'dependencies/operation/PatchProj.cmake'
MANIFEST = ROOT / 'dependencies/operation/source-adaptation.json'


class LookupPreparationTests(unittest.TestCase):
    archive = None
    cmake = None
    outputRoot = None

    @classmethod
    def setUpClass(cls):
        lock = json.loads((ROOT / 'dependencies/sources.lock.json').read_text(encoding='utf-8'))
        item = next(item for item in lock['artifacts'] if item['name'] == 'proj-9.9.0.tar.gz')
        data = cls.archive.read_bytes()
        if len(data) != item['bytes'] or hashlib.sha256(data).hexdigest() != item['sha256']:
            raise ValueError('Test archive must match the fixed PROJ source lock')
        with tarfile.open(cls.archive, 'r:gz') as archive:
            cls.originalBytes = archive.extractfile('proj-9.9.0/' + RELATIVE).read()

    def setUp(self):
        self.assertTrue(PATCH.is_file() and MANIFEST.is_file(), 'Missing implementation: fixed operation lookup patch')
        self.temporary = tempfile.TemporaryDirectory(prefix='lookup-patch-', dir=self.outputRoot)
        self.directory = Path(self.temporary.name).resolve()
        self.assertTrue(self.directory.is_relative_to(self.outputRoot.resolve()))
        self.addCleanup(self.temporary.cleanup)
        self.source = self.directory / 'original'
        target = self.source / RELATIVE
        target.parent.mkdir(parents=True)
        target.write_bytes(self.originalBytes)
        (self.source / 'unrelated-marker.bin').write_bytes(b'unchanged original marker')
        self.derived = self.directory / 'derived'

    def RunPatch(self, source=None, derived=None, module=None):
        source = self.source if source is None else source
        derived = self.derived if derived is None else derived
        module = PATCH if module is None else module
        script = self.directory / 'invoke.cmake'
        script.write_text('include([==[' + module.as_posix() + ']==])\nMapWeaverPatchOperationLookups([==[' + source.as_posix() + ']==] [==[' + derived.as_posix() + ']==])\n', encoding='utf-8')
        return subprocess.run([str(self.cmake), '-P', str(script)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding='utf-8', timeout=30)

    def test_original_unchanged_and_only_approved_file_differs(self):
        result = self.RunPatch()
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertEqual((self.source / RELATIVE).read_bytes(), self.originalBytes)
        source = {path.relative_to(self.source).as_posix(): path.read_bytes() for path in self.source.rglob('*') if path.is_file()}
        derived = {path.relative_to(self.derived).as_posix(): path.read_bytes() for path in self.derived.rglob('*') if path.is_file()}
        self.assertEqual(set(source), set(derived))
        self.assertEqual([name for name in sorted(source) if source[name] != derived[name]], [RELATIVE])

    def test_changed_original_is_rejected_before_creating_derived(self):
        target = self.source / RELATIVE
        target.write_bytes(target.read_bytes() + b'\nforeign source change\n')
        result = self.RunPatch()
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.derived.exists())

    def test_existing_output_is_not_overwritten(self):
        self.derived.mkdir()
        marker = self.derived / 'owner-marker.bin'
        marker.write_bytes(b'preserve existing output')
        result = self.RunPatch()
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(marker.read_bytes(), b'preserve existing output')
        self.assertEqual(list(self.derived.iterdir()), [marker])

    def test_derived_source_cannot_be_reapplied_as_original(self):
        result = self.RunPatch()
        self.assertEqual(result.returncode, 0, result.stdout)
        output = self.directory / 'second-derived'
        result = self.RunPatch(source=self.derived, derived=output)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(output.exists())

    def ModifiedManifest(self, change):
        moduleRoot = self.directory / 'module'
        moduleRoot.mkdir()
        shutil.copyfile(PATCH, moduleRoot / PATCH.name)
        value = json.loads(MANIFEST.read_text(encoding='utf-8'))
        change(value)
        (moduleRoot / MANIFEST.name).write_text(json.dumps(value), encoding='utf-8')
        return moduleRoot / PATCH.name

    def test_unknown_manifest_schema_is_rejected(self):
        module = self.ModifiedManifest(lambda value: value.update(schemaVersion=2))
        result = self.RunPatch(module=module)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.derived.exists())

    def test_extra_manifest_file_is_not_silently_authorized(self):
        module = self.ModifiedManifest(lambda value: value['sources'].append({'path': 'foreign.cpp', 'originalSha256': '0' * 64}))
        result = self.RunPatch(module=module)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.derived.exists())

    def test_incomplete_directory_cannot_be_promoted_to_accepted(self):
        module = self.ModifiedManifest(lambda value: value.update(qualification='Satisfied', completeDirectory=True))
        result = self.RunPatch(module=module)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.derived.exists())

    def test_nested_output_is_rejected_before_copy(self):
        output = self.source / 'nested-derived'
        result = self.RunPatch(derived=output)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(output.exists())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', required=True, type=Path)
    parser.add_argument('--cmake', required=True, type=Path)
    parser.add_argument('--output-root', required=True, type=Path)
    options = parser.parse_args()
    for path in (options.archive, options.cmake, options.output_root):
        if not path.is_absolute() or not path.exists():
            parser.error('all test inputs must be explicit existing absolute paths')
    LookupPreparationTests.archive = options.archive
    LookupPreparationTests.cmake = options.cmake
    LookupPreparationTests.outputRoot = options.output_root
    unittest.main(argv=['test_lookup_preparation'], verbosity=2)
