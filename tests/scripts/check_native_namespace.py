"""Exercise the real Perl COFF name adapter with generated binary structures."""

import argparse
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest


class NativeCoffTests(unittest.TestCase):
    source_dir: Path
    work_root: Path
    perl: str

    @staticmethod
    def fixture(big=False):
        symbol_size = 20 if big else 18
        if big:
            header = bytearray(56)
            struct.pack_into("<HHHH", header, 0, 0, 65535, 2, 34404)
            struct.pack_into("<II", header, 48, 56, 3)
        else:
            header = bytearray(20)
            struct.pack_into("<H", header, 0, 34404)
            struct.pack_into("<II", header, 8, 20, 3)
        weak = bytearray(symbol_size)
        weak[:5] = b"alias"
        weak[-2:] = bytes((105, 1))
        auxiliary = bytearray(symbol_size)
        struct.pack_into("<II", auxiliary, 0, 2, 3)
        target = bytearray(symbol_size)
        target[:5] = b"owned"
        target[-2:] = bytes((2, 0))
        return bytes(header + weak + auxiliary + target + struct.pack("<I", 4))

    def rewrite(self, content):
        with tempfile.TemporaryDirectory(prefix="coff-", dir=self.work_root) as temporary:
            directory = Path(temporary)
            source = directory / "original.obj"
            output = directory / "private.obj"
            source.write_bytes(content)
            script = 'use NamespaceCoff qw(RewriteObject); open(my $in,"<:raw",$ARGV[0]) or die; local $/; my $bytes=<$in>; my $output=RewriteObject($bytes,{alias=>"MapWeaverPrivate_alias",owned=>"MapWeaverPrivate_owned"}); open(my $out,">:raw",$ARGV[1]) or die; print {$out} $output;'
            result = subprocess.run([self.perl, "-I" + str(self.source_dir / "dependencies/network"), "-e", script, str(source), str(output)], capture_output=True, timeout=15)
            self.assertEqual(source.read_bytes(), content)
            return result, output.read_bytes() if output.exists() else None

    def test_regular_coff_preserves_weak_alias_auxiliary_index(self):
        original = self.fixture()
        result, output = self.rewrite(original)
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors="replace"))
        self.assertEqual(output[:20], original[:20])
        self.assertEqual(output[38:56], original[38:56])
        self.assertEqual(struct.unpack_from("<II", output, 38), (2, 3))
        self.assertIn(b"MapWeaverPrivate_owned\0", output)

    def test_bigobj_preserves_weak_alias_and_symbol_positions(self):
        original = self.fixture(True)
        result, output = self.rewrite(original)
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors="replace"))
        self.assertEqual(output[:56], original[:56])
        self.assertEqual(output[76:96], original[76:96])
        self.assertEqual(struct.unpack_from("<II", output, 76), (2, 3))

    def test_truncated_symbol_table_fails_without_output(self):
        result, output = self.rewrite(self.fixture()[:40])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"CoffNamespaceInvalid", result.stderr)
        self.assertIsNone(output)

    def test_auxiliary_count_cannot_escape_symbol_table(self):
        invalid = bytearray(self.fixture())
        invalid[37] = 8
        result, output = self.rewrite(invalid)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"CoffNamespaceInvalid", result.stderr)
        self.assertIsNone(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--source-dir", type=Path, required=True)
    parser.add_argument("--work-root", type=Path, required=True)
    parser.add_argument("--perl", required=True)
    arguments = parser.parse_args()
    NativeCoffTests.source_dir = arguments.source_dir.resolve()
    NativeCoffTests.work_root = arguments.work_root.resolve()
    NativeCoffTests.work_root.mkdir(parents=True, exist_ok=True)
    NativeCoffTests.perl = arguments.perl
    unittest.main(argv=[__file__])
