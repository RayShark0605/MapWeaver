"""固定context错误接缝派生的真实CMake行为；不生成accepted后端。"""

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
RELATIVE = 'src/ctx.cpp'
INTERNAL = 'src/internal.cpp'
PATCH = ROOT / 'dependencies/operation/PatchProj.cmake'
MANIFEST = ROOT / 'dependencies/operation/source-adaptation.json'


class ContextErrorPreparationTests(unittest.TestCase):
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
            cls.internalBytes = archive.extractfile('proj-9.9.0/' + INTERNAL).read()

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='context-error-patch-', dir=self.outputRoot)
        self.directory = Path(self.temporary.name).resolve()
        self.addCleanup(self.temporary.cleanup)
        self.source = self.directory / 'original'
        target = self.source / RELATIVE
        target.parent.mkdir(parents=True)
        target.write_bytes(self.originalBytes)
        (self.source / INTERNAL).write_bytes(self.internalBytes)
        (self.source / 'unrelated-marker.bin').write_bytes(b'unchanged original marker')
        self.derived = self.directory / 'derived'

    def RunPatch(self, source=None, derived=None, module=None):
        source = self.source if source is None else source
        derived = self.derived if derived is None else derived
        module = PATCH if module is None else module
        script = self.directory / 'invoke.cmake'
        script.write_text('include([==[' + module.as_posix() + ']==])\nMapWeaverPatchOperationContextErrors([==[' + source.as_posix() + ']==] [==[' + derived.as_posix() + ']==])\n', encoding='utf-8')
        return subprocess.run([str(self.cmake), '-P', str(script)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding='utf-8', timeout=30)

    def ModifiedManifest(self, change):
        moduleRoot = self.directory / 'module'
        moduleRoot.mkdir()
        shutil.copyfile(PATCH, moduleRoot / PATCH.name)
        value = json.loads(MANIFEST.read_text(encoding='utf-8'))
        change(value.setdefault('contextErrorPatch', {}))
        (moduleRoot / MANIFEST.name).write_text(json.dumps(value), encoding='utf-8')
        return moduleRoot / PATCH.name

    def test_original_unchanged_and_only_context_file_differs(self):
        result = self.RunPatch()
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertEqual((self.source / RELATIVE).read_bytes(), self.originalBytes)
        source = {path.relative_to(self.source).as_posix(): path.read_bytes() for path in self.source.rglob('*') if path.is_file()}
        derived = {path.relative_to(self.derived).as_posix(): path.read_bytes() for path in self.derived.rglob('*') if path.is_file()}
        self.assertEqual(set(source), set(derived))
        self.assertEqual([name for name in sorted(source) if source[name] != derived[name]], [RELATIVE, INTERNAL])

    def test_changed_low_level_original_is_rejected_without_output(self):
        (self.source / INTERNAL).write_bytes(self.internalBytes + b'\nforeign source change\n')
        result = self.RunPatch()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('source identity mismatch', result.stdout)
        self.assertFalse(self.derived.exists())

    def test_foreign_low_level_function_is_rejected(self):
        module = self.ModifiedManifest(lambda value: value['sources'][1].update(functions=['foreign_context_writer']))
        result = self.RunPatch(module=module)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('manifest', result.stdout)
        self.assertFalse(self.derived.exists())

    def test_changed_original_is_rejected_without_output(self):
        (self.source / RELATIVE).write_bytes(self.originalBytes + b'\nforeign source change\n')
        result = self.RunPatch()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('source identity mismatch', result.stdout)
        self.assertFalse(self.derived.exists())

    def test_existing_output_is_not_overwritten(self):
        self.derived.mkdir()
        marker = self.derived / 'owner-marker.bin'
        marker.write_bytes(b'preserve existing output')
        result = self.RunPatch()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('refusing to overwrite', result.stdout)
        self.assertEqual(marker.read_bytes(), b'preserve existing output')
        self.assertEqual(list(self.derived.iterdir()), [marker])

    def test_derived_source_cannot_be_reapplied_as_original(self):
        result = self.RunPatch()
        self.assertEqual(result.returncode, 0, result.stdout)
        output = self.directory / 'second-derived'
        result = self.RunPatch(source=self.derived, derived=output)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('source identity mismatch', result.stdout)
        self.assertFalse(output.exists())

    def test_unknown_manifest_schema_is_rejected(self):
        module = self.ModifiedManifest(lambda value: value.update(schemaVersion=2))
        result = self.RunPatch(module=module)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('manifest', result.stdout)
        self.assertFalse(self.derived.exists())

    def test_extra_manifest_file_is_not_silently_authorized(self):
        module = self.ModifiedManifest(lambda value: value.setdefault('sources', []).append({'path': 'foreign.cpp', 'originalSha256': '0' * 64}))
        result = self.RunPatch(module=module)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('manifest', result.stdout)
        self.assertFalse(self.derived.exists())

    def test_incomplete_directory_cannot_be_promoted_to_accepted(self):
        module = self.ModifiedManifest(lambda value: value.update(qualification='Satisfied', completeDirectory=True))
        result = self.RunPatch(module=module)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('manifest', result.stdout)
        self.assertFalse(self.derived.exists())

    def test_nested_output_is_rejected_before_copy(self):
        output = self.source / 'nested-derived'
        result = self.RunPatch(derived=output)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('overlap', result.stdout)
        self.assertFalse(output.exists())

    def test_foreign_resource_kind_is_rejected(self):
        module = self.ModifiedManifest(lambda value: value.update(resourceKind='unbounded-rewrite'))
        result = self.RunPatch(module=module)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('manifest', result.stdout)
        self.assertFalse(self.derived.exists())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', required=True, type=Path)
    parser.add_argument('--cmake', required=True, type=Path)
    parser.add_argument('--output-root', required=True, type=Path)
    options = parser.parse_args()
    for path in (options.archive, options.cmake, options.output_root):
        if not path.is_absolute() or not path.exists():
            parser.error('all test inputs must be explicit existing absolute paths')
    ContextErrorPreparationTests.archive = options.archive
    ContextErrorPreparationTests.cmake = options.cmake
    ContextErrorPreparationTests.outputRoot = options.output_root
    unittest.main(argv=['test_context_preparation'], verbosity=2)
