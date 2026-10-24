"""数值候选准备的真实CMake边界检查；不以缺脚本造成的总失败冒充通过。"""

import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
ENTRY = ROOT / "dependencies/numeric/Prepare.cmake"
ARCHIVE = None
CMAKE = None


class NumericPreparationTests(unittest.TestCase):
    def setUp(self):
        parent = ROOT / ".local/p3-m01-b/numeric-preparation-self-tests"
        parent.mkdir(parents=True, exist_ok=True)
        self.directory = Path(tempfile.mkdtemp(prefix="case-", dir=parent))
        self.input = self.directory / "input"
        self.input.mkdir()
        self.sentinel = self.input / "protected.txt"
        self.sentinel.write_bytes(b"explicit dependency input must not change\n")

    def invoke(self, output, archive=None, action="CheckArchive"):
        command = [CMAKE, f"-DMAPWEAVER_NUMERIC_ROOT={output.as_posix()}", f"-DMAPWEAVER_CORE_DEPENDENCY_PREFIX={self.input.as_posix()}", f"-DMAPWEAVER_NUMERIC_ACTION={action}"]
        if archive is not None:
            command.append(f"-DMAPWEAVER_NUMERIC_ARCHIVE={archive.as_posix()}")
        command.extend(["-P", str(ENTRY)])
        result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=40)
        ordinal = len(list(self.directory.glob("run-*.json")))
        (self.directory / f"run-{ordinal}.json").write_text(json.dumps({"command": command, "exit": result.returncode, "stdout": result.stdout, "stderr": result.stderr}, ensure_ascii=False, indent=2), encoding="utf-8")
        return result

    def verify_positive(self):
        output = self.directory / "valid"
        result = self.invoke(output, ARCHIVE)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertTrue((output / "numeric-owner.txt").is_file())
        self.assertFalse((output / "sources").exists())
        self.assertFalse((output / "build").exists())
        self.assertEqual(self.sentinel.read_bytes(), b"explicit dependency input must not change\n")

    def test_NumericPreparationCannotOverwriteExplicitInputs(self):
        for output in (self.input, self.input / "child", self.directory):
            result = self.invoke(output, ARCHIVE)
            self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertEqual(list(self.input.iterdir()), [self.sentinel])
        self.verify_positive()

    def test_NumericArchiveMismatchStopsBeforeExtraction(self):
        invalid = self.directory / "wrong-source.tar.bz2"
        invalid.write_bytes(b"not the locked numeric archive")
        output = self.directory / "wrong"
        result = self.invoke(output, invalid)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(output.exists())
        self.verify_positive()

    def test_NumericCheckCacheCannotImplicitlyPrepare(self):
        output = self.directory / "unprepared"
        result = self.invoke(output, action="CheckCache")
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(output.exists())
        self.verify_positive()

    def test_NumericArchiveAndOwnerMustBeExplicit(self):
        output = self.directory / "missing-archive"
        self.assertNotEqual(self.invoke(output).returncode, 0)
        self.assertFalse(output.exists())
        foreign = self.directory / "foreign"
        foreign.mkdir()
        (foreign / "kernel-owner.txt").write_bytes(b"other candidate")
        self.assertNotEqual(self.invoke(foreign, ARCHIVE).returncode, 0)
        self.assertEqual(list(foreign.iterdir()), [foreign / "kernel-owner.txt"])
        self.verify_positive()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--archive", type=Path, required=True)
    parser.add_argument("--cmake", default=shutil.which("cmake"))
    options = parser.parse_args()
    ARCHIVE = options.archive.resolve(strict=True)
    CMAKE = options.cmake
    if not CMAKE:
        raise SystemExit("Explicit CMake unavailable")
    unittest.main(argv=[sys.argv[0]], verbosity=2)
