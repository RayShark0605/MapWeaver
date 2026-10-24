"""只改独立副本的数值候选缓存负向测试；原候选、源码和头文件不写入。"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
PREPARED = None
CMAKE = None


class NumericCacheTests(unittest.TestCase):
    def setUp(self):
        parent = ROOT / ".local/p3-m01-b/numeric-cache-self-tests"
        parent.mkdir(parents=True, exist_ok=True)
        self.directory = Path(tempfile.mkdtemp(prefix="case-", dir=parent))
        self.root = self.directory / "candidate"
        self.prefix = self.root / "deps/fixed-copy"
        self.receipt = json.loads((PREPARED / "accepted-numeric.json").read_text(encoding="utf-8"))
        shutil.copytree(Path(self.receipt["prefix"]), self.prefix)
        shutil.copyfile(PREPARED / "numeric-owner.txt", self.root / "numeric-owner.txt")
        self.receipt["prefix"] = self.prefix.as_posix()
        self.save_receipt()
        self.input = self.directory / "input"
        self.input.mkdir()
        self.assertEqual(self.check().returncode, 0)

    def save_receipt(self):
        (self.root / "accepted-numeric.json").write_text(json.dumps(self.receipt), encoding="utf-8")

    def check(self):
        result = subprocess.run([CMAKE, f"-DMAPWEAVER_NUMERIC_ROOT={self.root.as_posix()}", f"-DMAPWEAVER_CORE_DEPENDENCY_PREFIX={self.input.as_posix()}", "-DMAPWEAVER_NUMERIC_ACTION=CheckCache", "-P", str(ROOT / "dependencies/numeric/Prepare.cmake")], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30)
        index = len(list(self.directory.glob("run-*.json")))
        (self.directory / f"run-{index}.json").write_text(json.dumps({"exit": result.returncode, "stdout": result.stdout, "stderr": result.stderr}), encoding="utf-8")
        return result

    def test_HeaderTamperIsRejected(self):
        with (self.prefix / "include/boost/multiprecision/cpp_int.hpp").open("ab") as output:
            output.write(b"\n/* modified copy */\n")
        self.assertNotEqual(self.check().returncode, 0)

    def test_LicenseTamperIsRejected(self):
        (self.prefix / "share/licenses/Boost/LICENSE_1_0.txt").write_bytes(b"not the upstream license")
        self.assertNotEqual(self.check().returncode, 0)

    def test_EmptyManifestCannotQualifyAnything(self):
        (self.prefix / "headers.sha256").write_bytes(b"")
        self.receipt["headerManifestSha256"] = hashlib.sha256(b"").hexdigest()
        self.save_receipt()
        self.assertNotEqual(self.check().returncode, 0)

    def test_ExtraUnmanifestedHeaderCannotBeConsumed(self):
        (self.prefix / "include/boost/foreign_header.hpp").write_bytes(b"// unrecorded include\n")
        self.assertNotEqual(self.check().returncode, 0)

    def test_ForeignOwnershipIsRejected(self):
        (self.root / "numeric-owner.txt").write_bytes(b"foreign")
        self.assertNotEqual(self.check().returncode, 0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--prepared", type=Path, required=True)
    parser.add_argument("--cmake", required=True)
    options = parser.parse_args()
    PREPARED = options.prepared.resolve(strict=True)
    CMAKE = options.cmake
    unittest.main(argv=["numeric-cache"], verbosity=2)
