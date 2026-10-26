import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile
import unittest


class NumericReferenceTests(unittest.TestCase):
    cmake = None

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="operation-text-reference-")
        self.addCleanup(self.temporary.cleanup)
        self.directory = Path(self.temporary.name)
        self.original = self.directory / "original.lib"
        self.alias = self.directory / "alias.lib"
        self.map = self.directory / "reference.map"
        self.original.write_bytes(b"owned-identity-fixture")
        self.alias.write_bytes(self.original.read_bytes())
        self.digest = hashlib.sha256(self.original.read_bytes()).hexdigest()
        self.entries = [
            " 0001:00000010 ?c_locale_stod@internal@proj@osgeo@@YANA@Z 0000000140001010 f operation-numeric-reference:internal.cpp.obj",
            " 0001:00000020 ?toString@internal@proj@osgeo@@YA?AVtext@std@@H@Z 0000000140001020 f operation-numeric-reference:internal.cpp.obj",
            " 0001:00000030 ?toString@internal@proj@osgeo@@YA?AVtext@std@@NH@Z 0000000140001030 f operation-numeric-reference:internal.cpp.obj",
        ]
        self.map.write_text("\n".join(self.entries), encoding="utf-8")

    def RunCheck(self, accepted, *, original=None):
        script = Path(__file__).resolve().parent / "support/check_numeric_reference.cmake"
        result = subprocess.run(
            [str(self.cmake), f"-DMAPWEAVER_TEXT_ORIGINAL_LIBRARY={original or self.original}",
             f"-DMAPWEAVER_TEXT_REFERENCE_ALIAS={self.alias}", f"-DMAPWEAVER_TEXT_REFERENCE_MAP={self.map}",
             f"-DMAPWEAVER_TEXT_REFERENCE_EXPECTED_SHA256={self.digest}", "-P", str(script)],
            capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=20, check=False,
        )
        self.assertEqual(result.returncode == 0, accepted, result.stdout + result.stderr)

    def test_exact_three_bindings_are_accepted(self):
        self.RunCheck(True)

    def test_changed_original_is_rejected(self):
        self.original.write_bytes(b"different-original")
        self.RunCheck(False)

    def test_changed_alias_is_rejected(self):
        self.alias.write_bytes(b"different-alias")
        self.RunCheck(False)

    def test_missing_parse_binding_is_rejected(self):
        self.map.write_text("\n".join(self.entries[1:]), encoding="utf-8")
        self.RunCheck(False)

    def test_missing_integer_binding_is_rejected(self):
        self.map.write_text("\n".join([self.entries[0], self.entries[2]]), encoding="utf-8")
        self.RunCheck(False)

    def test_missing_double_binding_is_rejected(self):
        self.map.write_text("\n".join(self.entries[:2]), encoding="utf-8")
        self.RunCheck(False)

    def test_each_foreign_archive_binding_is_rejected(self):
        for index in range(len(self.entries)):
            with self.subTest(index=index):
                entries = self.entries.copy()
                entries[index] = entries[index].replace("operation-numeric-reference:", "foreign-reference:")
                self.map.write_text("\n".join(entries), encoding="utf-8")
                self.RunCheck(False)

    def test_additional_foreign_binding_is_rejected(self):
        entries = self.entries + [self.entries[0].replace("operation-numeric-reference:", "foreign-reference:")]
        self.map.write_text("\n".join(entries), encoding="utf-8")
        self.RunCheck(False)

    def test_relative_reference_path_is_rejected(self):
        self.RunCheck(False, original="relative.lib")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--cmake", type=Path, required=True)
    args, remaining = parser.parse_known_args()
    if not args.cmake.is_absolute() or not args.cmake.is_file():
        parser.error("an explicit absolute CMake executable is required")
    NumericReferenceTests.cmake = args.cmake
    unittest.main(argv=[__file__, *remaining])
