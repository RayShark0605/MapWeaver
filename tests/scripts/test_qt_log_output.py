"""Exercise fixture-runner diagnostics with mixed Qt/Windows text encodings."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--openssl", type=Path, required=True)
    parser.add_argument("--work-root", type=Path, required=True)
    arguments = parser.parse_args()
    arguments.work_root.mkdir(parents=True, exist_ok=True)
    runner = Path(__file__).with_name("run_fixture.py")
    with tempfile.TemporaryDirectory(prefix="qt-log-encoding-", dir=arguments.work_root) as temporary:
        root = Path(temporary)
        for exit_code in (0, 3):
            program = root / f"qt_log_writer_{exit_code}.py"
            program.write_text(
                "from pathlib import Path\n"
                "import sys\n"
                "output = Path(sys.argv[sys.argv.index('-o') + 1].removesuffix(',txt'))\n"
                "output.write_bytes(b'QWARN : Windows theme: \\xbe\\xe4\\xb1\\xfa\\xce\\xde\\xd0\\xa7\\xa1\\xa3\\nTotals: 1 passed, 0 failed\\n')\n"
                f"raise SystemExit({exit_code})\n",
                encoding="utf-8",
            )
            environment = os.environ.copy()
            environment["PYTHONIOENCODING"] = "gbk:strict"
            result = subprocess.run(
                [sys.executable, str(runner), "--openssl", str(arguments.openssl), "--program", sys.executable,
                 "--case", str(program), "--work-root", str(root / f"fixtures-{exit_code}"), "--qt-test"],
                env=environment, capture_output=True, timeout=45,
            )
            assert result.returncode == exit_code, (exit_code, result.returncode, result.stdout, result.stderr)
            assert b"QWARN : Windows theme:" in result.stdout
            assert b"\\xbe\\xe4" in result.stdout, "Non-UTF8 warning bytes must remain losslessly visible"
            assert b"Totals: 1 passed, 0 failed" in result.stdout
            assert b"UnicodeEncodeError" not in result.stderr
            if exit_code:
                logs = list((root / f"fixtures-{exit_code}").glob("*/qt-test.txt"))
                assert len(logs) == 1 and b"\xbe\xe4" in logs[0].read_bytes()
    print("Fixture runner preserves non-UTF8 warning bytes and child exit status")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
