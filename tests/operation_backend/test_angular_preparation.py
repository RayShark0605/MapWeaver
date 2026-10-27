"""固定DMS小数点兼容切片的真实派生门；不是完整资源准入。"""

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
PATCH = ROOT / 'dependencies/operation/PatchProj.cmake'
MANIFEST = ROOT / 'dependencies/operation/source-adaptation.json'
RELATIVE = 'src/dmstor.cpp'


class AngularPreparationTests(unittest.TestCase):
    archive = None
    cmake = None
    outputRoot = None

    @classmethod
    def setUpClass(cls):
        lock = json.loads((ROOT / 'dependencies/sources.lock.json').read_text(encoding='utf-8'))
        item = next(value for value in lock['artifacts'] if value['name'] == 'proj-9.9.0.tar.gz')
        data = cls.archive.read_bytes()
        if len(data) != item['bytes'] or hashlib.sha256(data).hexdigest() != item['sha256']:
            raise ValueError('Test archive must match the fixed PROJ source lock')
        with tarfile.open(cls.archive, 'r:gz') as package:
            cls.original = package.extractfile('proj-9.9.0/' + RELATIVE).read()

    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix='angular-ascii-', dir=self.outputRoot)
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name)
        self.source = self.directory / 'original'
        (self.source / 'src').mkdir(parents=True)
        (self.source / RELATIVE).write_bytes(self.original)
        (self.source / 'unchanged.bin').write_bytes(b'unchanged marker')
        self.derived = self.directory / 'derived'

    def RunPatch(self, module=PATCH, source=None, output=None):
        source = self.source if source is None else source
        output = self.derived if output is None else output
        script = self.directory / 'invoke.cmake'
        script.write_text('include([==[' + module.as_posix() + ']==])\nMapWeaverPatchOperationAngularAscii([==[' + source.as_posix() + ']==] [==[' + output.as_posix() + ']==])\n', encoding='utf-8')
        return subprocess.run([str(self.cmake), '-P', str(script)], capture_output=True, text=True, encoding='utf-8', timeout=30)

    def ModifiedManifest(self, change):
        directory = self.directory / 'module'
        directory.mkdir()
        shutil.copyfile(PATCH, directory / PATCH.name)
        manifest = json.loads(MANIFEST.read_text(encoding='utf-8'))
        change(manifest.setdefault('angularAsciiPatch', {}))
        (directory / MANIFEST.name).write_text(json.dumps(manifest), encoding='utf-8')
        return directory / PATCH.name

    def test_only_direct_degree_conversion_changes_and_original_survives(self):
        result = self.RunPatch()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual((self.source / RELATIVE).read_bytes(), self.original)
        self.assertEqual((self.derived / RELATIVE).read_bytes(), self.original.replace(b'result = strtod(nptr, endptr);', b'result = pj_strtod(nptr, endptr);'))
        self.assertEqual((self.derived / 'unchanged.bin').read_bytes(), b'unchanged marker')
        self.assertEqual(sorted(path.relative_to(self.source) for path in self.source.rglob('*') if path.is_file()), sorted(path.relative_to(self.derived) for path in self.derived.rglob('*') if path.is_file()))

    def test_changed_original_is_rejected_before_output(self):
        (self.source / RELATIVE).write_bytes(self.original + b'\nforeign\n')
        result = self.RunPatch()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('source identity mismatch', result.stdout + result.stderr)
        self.assertFalse(self.derived.exists())

    def test_existing_output_is_never_overwritten(self):
        self.derived.mkdir()
        marker = self.derived / 'owner.bin'
        marker.write_bytes(b'preserve')
        result = self.RunPatch()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('refusing to overwrite', result.stdout + result.stderr)
        self.assertEqual(marker.read_bytes(), b'preserve')

    def test_overlapping_tree_is_rejected(self):
        output = self.source / 'nested'
        result = self.RunPatch(output=output)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('overlap', result.stdout + result.stderr)
        self.assertFalse(output.exists())

    def test_modified_source_cannot_be_reapplied_as_original(self):
        result = self.RunPatch()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        output = self.directory / 'twice'
        result = self.RunPatch(source=self.derived, output=output)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('source identity mismatch', result.stdout + result.stderr)
        self.assertFalse(output.exists())

    def test_foreign_semantics_cannot_be_silently_enabled(self):
        module = self.ModifiedManifest(lambda value: value.update(semanticPolicy='host-locale'))
        result = self.RunPatch(module=module)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('manifest', result.stdout + result.stderr)
        self.assertFalse(self.derived.exists())

    def test_extra_file_or_function_cannot_expand_the_patch(self):
        module = self.ModifiedManifest(lambda value: value.update(sources=[{'path': 'foreign.cpp', 'functions': ['foreign'] }]))
        result = self.RunPatch(module=module)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('manifest', result.stdout + result.stderr)
        self.assertFalse(self.derived.exists())

    def test_observation_cannot_be_promoted_to_qualified(self):
        module = self.ModifiedManifest(lambda value: value.update(qualification='Satisfied', completeDirectory=True))
        result = self.RunPatch(module=module)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('manifest', result.stdout + result.stderr)
        self.assertFalse(self.derived.exists())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', type=Path, required=True)
    parser.add_argument('--cmake', type=Path, required=True)
    parser.add_argument('--output-root', type=Path, required=True)
    arguments, remaining = parser.parse_known_args()
    AngularPreparationTests.archive = arguments.archive.resolve()
    AngularPreparationTests.cmake = arguments.cmake.resolve()
    AngularPreparationTests.outputRoot = arguments.output_root.resolve()
    unittest.main(argv=[__file__] + remaining)
