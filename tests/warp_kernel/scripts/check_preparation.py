"""通过真实CMake入口验证B候选的锁源和写入边界；所有回执保留在本轮本地目录。"""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]
ENTRY = ROOT / "dependencies/warp/Prepare.cmake"
ARCHIVE = None
CMAKE = None
EXPECTED_BYTES = 9982976
EXPECTED_SHA256 = "a3348c2102dd91962290007d7c293b467bb1b0cd89f086f24bb97b9b653a9804"


def fingerprint(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


class PreparationTests(unittest.TestCase):
    def setUp(self):
        parent = ROOT / ".local/p3-m01-b/preparation-self-tests"
        parent.mkdir(parents=True, exist_ok=True)
        self.directory = Path(tempfile.mkdtemp(prefix="case-", dir=parent))
        self.prefix = self.directory / "input"
        self.prefix.mkdir()
        self.sentinel = self.prefix / "protected.txt"
        self.sentinel.write_bytes(b"unchanged explicit dependency input\n")

    def invoke(self, destination, archive=ARCHIVE, action="CheckArchive"):
        command = [
            CMAKE,
            f"-DMAPWEAVER_KERNEL_ROOT={destination.as_posix()}",
            f"-DMAPWEAVER_CORE_DEPENDENCY_PREFIX={self.prefix.as_posix()}",
            f"-DMAPWEAVER_KERNEL_ACTION={action}",
        ]
        if archive is not None:
            command.append(f"-DMAPWEAVER_KERNEL_ARCHIVE={archive.as_posix()}")
        command.extend(["-P", str(ENTRY)])
        completed = subprocess.run(command, cwd=ROOT, text=True, encoding="utf-8", errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=30)
        ordinal = len(list(self.directory.glob("command-*.json"))) + 1
        (self.directory / f"command-{ordinal}.json").write_text(json.dumps({"command": command, "exit": completed.returncode, "output": completed.stdout}, ensure_ascii=False, indent=2), encoding="utf-8")
        return completed

    def assert_archive_check_works(self):
        destination = self.directory / "valid"
        result = self.invoke(destination, ARCHIVE)
        self.assertEqual(result.returncode, 0, result.stdout)
        receipts = list((destination / "evidence").glob("archive-*.json"))
        self.assertEqual(len(receipts), 1, result.stdout)
        receipt = json.loads(receipts[0].read_text(encoding="utf-8"))
        self.assertEqual(receipt["bytes"], EXPECTED_BYTES)
        self.assertEqual(receipt["sha256"], EXPECTED_SHA256)
        self.assertFalse((destination / "sources").exists())
        self.assertFalse((destination / "build").exists())

    def test_CheckCacheRejectsChangedPrivateSeam(self):
        destination = self.directory / "seam-changed"
        destination.mkdir()
        library = destination / "fake-native.lib"
        library.write_bytes(b"explicit synthetic identity-negative fixture\n")
        receipt = {"library": library.as_posix(), "librarySha256": fingerprint(library), "patchSha256": fingerprint(ROOT / "dependencies/warp/Kernel.patch"), "hookHeaderSha256": "0" * 64, "bridgeHeaderSha256": "0" * 64}
        (destination / "accepted-kernel.json").write_text(json.dumps(receipt), encoding="utf-8")
        result = self.invoke(destination, action="CheckCache")
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn("KernelPreparedSeamChanged", result.stdout)
        self.assert_archive_check_works()

    def test_PreparedCandidateCannotOverwriteOriginalPrefixes(self):
        before = self.sentinel.read_bytes()
        for destination in (self.prefix, self.prefix / "child", self.directory):
            result = self.invoke(destination, ARCHIVE)
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertEqual(self.sentinel.read_bytes(), before)
            self.assertEqual(list(self.prefix.iterdir()), [self.sentinel])
        self.assertFalse((self.directory / "sources").exists())
        self.assertFalse((self.directory / "build").exists())
        # 同一入口随后必须能处理合法输入，防止“脚本缺失所以总失败”形成伪GREEN。
        self.assert_archive_check_works()

    def test_FixedArchiveMismatchStopsBeforeBuild(self):
        invalid = self.directory / "corrupt.tar.xz"
        shutil.copyfile(ARCHIVE, invalid)
        with invalid.open("r+b") as stream:
            first = stream.read(1)
            stream.seek(0)
            stream.write(bytes([first[0] ^ 1]))
        destination = self.directory / "bad-source"
        result = self.invoke(destination, invalid)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        for name in ("sources", "build", "deps"):
            self.assertFalse((destination / name).exists(), name)
        self.assertEqual(fingerprint(ARCHIVE), EXPECTED_SHA256)
        self.assert_archive_check_works()

    def test_CheckCacheDoesNotPrepareMissingCandidate(self):
        destination = self.directory / "not-prepared"
        result = self.invoke(destination, ARCHIVE, "CheckCache")
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertFalse(destination.exists())
        self.assert_archive_check_works()

    def test_ArchiveIsExplicitAndCannotFallBackToHistoricalValidation(self):
        destination = self.directory / "no-archive"
        result = self.invoke(destination, None)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertFalse((destination / "sources").exists())
        self.assertFalse((destination / "build").exists())
        self.assert_archive_check_works()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--self-test", action="store_true", required=True)
    parser.add_argument("--archive", type=Path, required=True)
    parser.add_argument("--cmake", default=shutil.which("cmake"))
    options = parser.parse_args()
    ARCHIVE = options.archive.resolve(strict=True)
    CMAKE = options.cmake
    if not CMAKE or ARCHIVE.stat().st_size != EXPECTED_BYTES or fingerprint(ARCHIVE) != EXPECTED_SHA256:
        raise SystemExit("Explicit test CMake/archive input is unavailable or does not match the published lock")
    unittest.main(argv=[sys.argv[0]], verbosity=2)
