"""故障报告分类自身的负向检查，不是GDAL故障恢复通过声明。"""

import json
import unittest


class FaultClassificationTests(unittest.TestCase):
    def test_FatalExitNeverBecomesRecoverableOom(self):
        from check_faults import classify
        output = 'WARP_FAULT {"ordinal":1,"status":2,"allocations":0,"adapted":1}'
        self.assertEqual(classify(1, output), "Fatal-native-exit")
        self.assertEqual(classify(0, output, True), "Unproven-timeout")
        self.assertEqual(classify(0, output), "Returned-ResourceExhausted")

    def test_MissingHookAndUnreachedOrdinalRemainUnproven(self):
        from check_faults import classify
        record = {"ordinal": 8, "status": 0, "allocations": 0, "adapted": 0}
        self.assertEqual(classify(0, "WARP_FAULT " + json.dumps(record)), "Unproven-no-native-hook")
        record["adapted"] = 1
        self.assertEqual(classify(0, "WARP_FAULT " + json.dumps(record)), "Unproven-no-recoverable-evidence")
        record["allocations"] = 9
        self.assertEqual(classify(0, "WARP_FAULT " + json.dumps(record)), "Completed-after-injection-with-checked-pixels")

    def test_CorruptAndDuplicateReceiptAreDriverFailures(self):
        from check_faults import classify
        for output in ("", "WARP_FAULT {}", "WARP_FAULT {\"ordinal\":1,\"status\":true,\"allocations\":0,\"adapted\":1}", "WARP_FAULT {}\nWARP_FAULT {}"):
            with self.subTest(output=output):
                with self.assertRaises(ValueError):
                    classify(0, output)


if __name__ == "__main__":
    unittest.main(verbosity=2)
