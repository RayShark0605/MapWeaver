"""故障报告驱动的内部分类测试，不计为原生后端通过数。"""

import contextlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import run_faults


class FaultDriverTests(unittest.TestCase):
    def setUp(self):
        parent = Path(__file__).resolve().parents[3] / ".local/p3-m01-b/fault-driver-self-tests"
        parent.mkdir(parents=True, exist_ok=True)
        self.directory = Path(tempfile.mkdtemp(prefix="case-", dir=parent))
        self.executable = self.directory / "synthetic.exe"
        self.executable.write_bytes(b"report driver fixture, never executed")
        self.identity = self.directory / "identity.json"
        self.identity.write_text("{}", encoding="utf-8")
        self.arguments = ["run_faults.py", "--executable", str(self.executable), "--identity", str(self.identity), "--evidence", str(self.directory / "evidence")]

    def test_InvalidBaselineCannotStartFaultSweep(self):
        def native(command, **_):
            ordinal = int(command[-1])
            payload = {"passed": True, "clean": True, "faultOrdinal": ordinal, "allocationAttempts": 4 if ordinal == 0 else ordinal, "nativeAllocations": 0, "unchanged": True, "status": 0 if ordinal == 0 else 3}
            return subprocess.CompletedProcess(command, 0, json.dumps(payload), "")
        with patch.object(sys, "argv", self.arguments), patch.object(run_faults.subprocess, "run", side_effect=native) as invoked, contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(run_faults.main(), 1)
            self.assertEqual(invoked.call_count, 2, "each sampling must stop after its invalid native baseline")

    def test_CrashAndTimeoutCannotBecomePassingProcesses(self):
        for outcome in (subprocess.CompletedProcess([], 0xC0000005, "", "native crash"), subprocess.TimeoutExpired([], 20)):
            with self.subTest(outcome=type(outcome).__name__), patch.object(sys, "argv", self.arguments), patch.object(run_faults.subprocess, "run", side_effect=outcome if isinstance(outcome, Exception) else None, return_value=outcome) as invoked, contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(run_faults.main(), 1)
                self.assertEqual(invoked.call_count, 2)

    def test_BaselineFailureStatusCannotBeCalledSuccess(self):
        def native(command, **_):
            ordinal = int(command[-1])
            payload = {"passed": True, "clean": True, "faultOrdinal": ordinal, "allocationAttempts": 8 if ordinal == 0 else ordinal, "nativeAllocations": 4, "nativeFrees": 4, "unchanged": True, "status": 3}
            return subprocess.CompletedProcess(command, 0, json.dumps(payload), "")
        with patch.object(sys, "argv", self.arguments), patch.object(run_faults.subprocess, "run", side_effect=native) as invoked, contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(run_faults.main(), 1)
            self.assertEqual(invoked.call_count, 2)


if __name__ == "__main__":
    unittest.main(verbosity=2)
