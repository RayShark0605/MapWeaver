"""验证专用准备入口的真实失败副作用；所有临时文件留在显式忽略输出。"""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
import uuid


ROOT = Path(__file__).resolve().parents[3]
OUTPUT = (ROOT / ".local/warp-validation/self-tests").resolve()
PREPARE = ROOT / "tests/warp_validation/dependencies/Prepare.cmake"


class PreparationBoundaryTests(unittest.TestCase):
    def setUp(self):
        OUTPUT.mkdir(parents=True, exist_ok=True)
        assert OUTPUT.is_relative_to((ROOT / ".local/warp-validation").resolve())
        self.directory = Path(tempfile.mkdtemp(prefix="lock-", dir=OUTPUT)).resolve()
        self.product = self.directory / "protected-product"
        self.product.mkdir()
        (self.product / "sentinel").write_bytes(b"unchanged-product")
        self.validation = self.directory / "validation"
        self.numInvocations = 0

    def invoke(self, validation=None):
        command = [
            shutil.which("cmake") or "cmake",
            "-DMAPWEAVER_VALIDATION_ACTION=CheckCache",
            "-DMAPWEAVER_VALIDATION_VARIANT=Baseline",
            "-DMAPWEAVER_VALIDATION_ROOT=" + str(validation or self.validation),
            "-DMAPWEAVER_CORE_DEPENDENCY_PREFIX=" + str(self.product),
            "-P", str(PREPARE),
        ]
        result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, timeout=30)
        self.numInvocations += 1
        (self.directory / f"command-{self.numInvocations}.json").write_text(json.dumps(command, indent=2), encoding="utf-8")
        (self.directory / f"output-{self.numInvocations}.txt").write_text(result.stdout + result.stderr, encoding="utf-8")
        return result

    def test_PublishedLockAndMismatchStopBeforeExtract(self):
        cache = self.validation / "cache"
        cache.mkdir(parents=True)
        (cache / "gdal-3.13.3.tar.xz").write_bytes(b"invalid-source")
        result = self.invoke()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("IntegrityMismatch", result.stdout + result.stderr)
        self.assertFalse((self.validation / "sources").exists())
        self.assertFalse((self.validation / "deps").exists())

    def test_SameLengthWrongDigestStopsBeforeExtract(self):
        cache = self.validation / "cache"
        cache.mkdir(parents=True)
        with (cache / "gdal-3.13.3.tar.xz").open("wb") as stream:
            stream.truncate(9982976)
        result = self.invoke()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("IntegrityMismatch", result.stdout + result.stderr)
        self.assertFalse((self.validation / "sources").exists())

    def test_ExistingPrefixesAreNeverInstallTargets(self):
        before = hashlib.sha256((self.product / "sentinel").read_bytes()).hexdigest()
        for candidate in (self.product, self.product / "nested", self.directory):
            with self.subTest(candidateKind=candidate.name):
                result = self.invoke(candidate)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("ValidationRootOverlapsDependency", result.stdout + result.stderr)
        self.assertEqual(hashlib.sha256((self.product / "sentinel").read_bytes()).hexdigest(), before)
        self.assertFalse((self.product / "cache").exists())

    def test_RootOutsideIgnoredValidationTreeIsRejected(self):
        result = self.invoke(ROOT / ".local/warp-validation-other")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("ValidationRootOutsideWorkspace", result.stdout + result.stderr)
        self.assertFalse((ROOT / ".local/warp-validation-other").exists())

    def test_CheckCacheNeverDownloadsMissingArchive(self):
        result = self.invoke()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("SourceCacheMissing", result.stdout + result.stderr)
        self.assertFalse((self.validation / "sources").exists())

    def test_ProtectedPrefixMutationIsDetected(self):
        snapshot = self.directory / "snapshot.json"
        checker = ROOT / "tests/warp_validation/scripts/check_isolation.py"
        command = [sys.executable, "-B", str(checker), "--capture", str(snapshot), "--prefix", str(self.product)]
        captured = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, timeout=30)
        self.assertEqual(captured.returncode, 0, captured.stdout + captured.stderr)
        unchanged = subprocess.run([sys.executable, "-B", str(checker), "--compare", str(snapshot)], cwd=ROOT, capture_output=True, text=True, timeout=30)
        self.assertEqual(unchanged.returncode, 0, unchanged.stdout + unchanged.stderr)
        (self.product / "sentinel").write_bytes(b"changed-product")
        changed = subprocess.run([sys.executable, "-B", str(checker), "--compare", str(snapshot)], cwd=ROOT, capture_output=True, text=True, timeout=30)
        self.assertNotEqual(changed.returncode, 0)
        self.assertIn("ProtectedContentChanged", changed.stdout + changed.stderr)

    def test_InstrumentationRejectsWrongOriginalAndEscapingRoot(self):
        derived_parent = ROOT / ".local/warp-validation/sources"
        derived_parent.mkdir(parents=True, exist_ok=True)
        derived = derived_parent / ("derived-guard_with_underscore-" + uuid.uuid4().hex)
        derived.mkdir()
        (derived / "port").mkdir()
        original = derived / "port/cpl_vsisimple.cpp"
        original.write_bytes(b"wrong-original")
        applier = ROOT / "tests/warp_validation/dependencies/ApplyInstrumentation.cmake"
        for directory, error in ((derived, "InstrumentationOriginalMismatch"), (ROOT / ".local/warp-validation-other", "InstrumentationDerivedRootRejected")):
            result = subprocess.run(["cmake", "-DMAPWEAVER_DERIVED_SOURCE=" + str(directory), "-P", str(applier)], cwd=ROOT, capture_output=True, text=True, timeout=30)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(error, result.stdout + result.stderr)
        self.assertEqual(original.read_bytes(), b"wrong-original")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--self-test", action="store_true", required=True)
    parser.parse_args()
    unittest.main(argv=[__file__], verbosity=2)
