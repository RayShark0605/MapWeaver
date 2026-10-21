"""Execute the real locked-fetch recipe against isolated local inputs."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class LockedFetchTests(unittest.TestCase):
    source_dir: Path
    work_root: Path
    cmake: str

    def run_recipe(self, *, digest: str, name: str = "payload.txt", cached: bytes | None = None, expected_bytes: int = 16, algorithm: str = "sha256"):
        with tempfile.TemporaryDirectory(prefix="locked-fetch-", dir=self.work_root) as directory:
            root = Path(directory)
            self.assertTrue(root.resolve().is_relative_to(self.work_root))
            payload = root / "input.txt"
            payload.write_bytes(b"verified source\n")
            cache = root / "cache"
            cache.mkdir()
            if cached is not None:
                (cache / "payload.txt").write_bytes(cached)
            lock = root / "sources.json"
            lock.write_text(json.dumps({"schemaVersion": 1, "artifacts": [{
                "name": name, "url": payload.as_uri(), "bytes": expected_bytes, algorithm: digest
            }]}), encoding="utf-8")
            script = root / "fetch.cmake"
            script.write_text(
                f'include("{(self.source_dir / "dependencies/FetchLocked.cmake").as_posix()}")\n'
                f'MapWeaverFetchLockedFile("{lock.as_posix()}" "{name}" "{cache.as_posix()}" fetched)\n'
                f'file(WRITE "{(root / "build-reached").as_posix()}" "unexpected compilation")\n',
                encoding="utf-8",
            )
            result = subprocess.run([self.cmake, "-P", str(script)], capture_output=True, text=True, timeout=30)
            return result, (cache / "payload.txt").read_bytes() if (cache / "payload.txt").exists() else None, (root / "build-reached").exists()

    def test_lock_mismatch_stops_before_build(self):
        result, cached, built = self.run_recipe(digest="0" * 64)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("IntegrityMismatch", result.stdout + result.stderr)
        self.assertIsNone(cached)
        self.assertFalse(built)

    def test_verified_bytes_can_be_used(self):
        digest = hashlib.sha256(b"verified source\n").hexdigest()
        result, cached, built = self.run_recipe(digest=digest)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(cached, b"verified source\n")
        self.assertTrue(built)

    def test_invalid_name_cannot_escape_cache(self):
        result, cached, built = self.run_recipe(digest="0" * 64, name="../escape.txt")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("InvalidArtifactName", result.stdout + result.stderr)
        self.assertFalse(built)

    def test_corrupt_existing_cache_is_not_used(self):
        digest = hashlib.sha256(b"verified source\n").hexdigest()
        result, cached, built = self.run_recipe(digest=digest, cached=b"corrupt")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("IntegrityMismatch", result.stdout + result.stderr)
        self.assertEqual(cached, b"corrupt")
        self.assertFalse(built)

    def test_wrong_expected_length_stops_before_build(self):
        digest = hashlib.sha256(b"verified source\n").hexdigest()
        result, cached, built = self.run_recipe(digest=digest, expected_bytes=17)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("IntegrityMismatch", result.stdout + result.stderr)
        self.assertIsNone(cached)
        self.assertFalse(built)

    def test_published_sha3_256_is_verified_as_sha3(self):
        digest = hashlib.sha3_256(b"verified source\n").hexdigest()
        result, cached, built = self.run_recipe(digest=digest, algorithm="sha3_256")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(cached, b"verified source\n")
        self.assertTrue(built)

    def test_sha256_cannot_impersonate_sha3_256(self):
        digest = hashlib.sha256(b"verified source\n").hexdigest()
        result, cached, built = self.run_recipe(digest=digest, algorithm="sha3_256")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("IntegrityMismatch", result.stdout + result.stderr)
        self.assertIsNone(cached)
        self.assertFalse(built)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--source-dir", type=Path, required=True)
    parser.add_argument("--work-root", type=Path, required=True)
    parser.add_argument("--cmake", default="cmake")
    arguments = parser.parse_args()
    LockedFetchTests.source_dir = arguments.source_dir.resolve()
    LockedFetchTests.work_root = arguments.work_root.resolve()
    LockedFetchTests.work_root.mkdir(parents=True, exist_ok=True)
    LockedFetchTests.cmake = arguments.cmake
    unittest.main(argv=["check_dependency_lock"], verbosity=2)
