"""清单驱动器的故障隔离测试；不启动进程，也不替代正式控件集成用例。"""

import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.dont_write_bytecode = True
SCRIPT = Path(__file__).resolve().parents[1] / "scripts/run_wms_probe.py"
SPEC = importlib.util.spec_from_file_location("wms_probe_driver", SCRIPT)
DRIVER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(DRIVER)


class WmsProbeDriverTests(unittest.TestCase):
    def test_timeout_exit_and_bad_report_still_cover_every_url(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            listing = root / "urls.txt"
            listing.write_text("\ufeff\n" + "\n".join(f"https://maps.example.invalid/{index}" for index in range(4)) + "\n", encoding="utf-8")
            output = root / "report"
            calls = []

            def fake_process(command, **_):
                calls.append(command)
                path = Path(command[command.index("--output") + 1])
                if len(calls) == 1:
                    raise subprocess.TimeoutExpired(command, 1)
                if len(calls) == 2:
                    return subprocess.CompletedProcess(command, 9)
                if len(calls) == 3:
                    path.write_text("[]", encoding="utf-8")
                else:
                    path.write_text(json.dumps({"result": "frame_complete", "stage": "finished", "platform": "offscreen", "nativeDialogsDisabled": True,
                                                "closed": True, "screenshotsSaved": True, "frameCurrent": True, "rgba8Generated": True, "numSucceededLayers": 1}), encoding="utf-8")
                return subprocess.CompletedProcess(command, 0)

            arguments = [str(SCRIPT), "--program", sys.executable, "--resources", str(root), "--qt-prefix", str(root), "--qt-test-prefix", str(root),
                         "--urls", str(listing), "--output", str(output), "--timeout", "1", "--pause", "0"]
            with patch.object(sys, "argv", arguments), patch.object(DRIVER.subprocess, "run", fake_process):
                self.assertEqual(DRIVER.main(), 1)
            summary = json.loads((output / "summary.json").read_text(encoding="utf-8"))
            self.assertTrue(summary["finished"])
            self.assertEqual(len(calls), 4)
            self.assertEqual([item["result"] for item in summary["services"]], ["probe_timeout", "workflow_error", "probe_report_error", "frame_complete"])
            self.assertEqual([item["index"] for item in summary["services"]], [1, 2, 3, 4])


if __name__ == "__main__":
    unittest.main()
