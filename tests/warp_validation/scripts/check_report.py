"""报告/身份/原件隔离的负向检查；合成回执只用于报告程序自身。"""

import copy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]


class ReportTests(unittest.TestCase):
    def evidence(self):
        from run_validation import REQUIRED_TESTS
        labels = {label: {"exitCode": 0, "tests": {name: {"outcome": "Passed", "output": ""} for name in names}} for label, names in REQUIRED_TESTS.items()}
        labels["contract"]["tests"]["validation_memory.AllNativePathsMustBeMetered"]["output"] = 'WARP_COVERAGE {"allocationComplete":1,"nativeAllocations":10}'
        labels["contract"]["tests"]["validation_lifecycle.AllStopWindowsMustBeCovered"]["output"] = 'WARP_COVERAGE {"stopComplete":1}'
        samples = {
            "RotatedAverageMustUseTargetArea": {"red": 0.5},
            "NonlinearAverageMustUseTargetArea": {"red": 1.0 - 1.0 / 2.0 ** 0.5},
            "InvalidCenterCannotBorrowValidNeighbors": {"alpha": 0.0, "coverage": 0.0},
            "OutsideBilinearNeighborMustNotClamp": {"alpha": 0.75},
            "HalfOutsideAreaMustKeepFullDenominator": {"red": 0.5, "alpha": 0.5},
        }
        for name, values in samples.items():
            labels["contract"]["tests"]["validation_sampling." + name]["output"] = "WARP_VALUE " + json.dumps(values)
        labels["fault"]["tests"]["validation_fault.NativeAllocationFaults"]["output"] = json.dumps({"records": [{"ordinal": value, "classification": "Returned-ResourceExhausted", "returnCode": 0, "timedOut": False} for value in (1, 2, 8)]})
        return {"variant": "Adapted", "labels": labels, "identityVerified": True, "productVerified": True}

    def test_CoexistenceWithoutOperationAccountingCannotBecomeSatisfied(self):
        from run_validation import evaluate
        for variant in ("Baseline", "Adapted"):
            with self.subTest(variant=variant):
                evidence = self.evidence()
                evidence["variant"] = variant
                result = evaluate(evidence)
                self.assertEqual(result["groups"]["V07"]["state"], "Unproven")
                self.assertEqual(result["verdict"], "No-Go")
                self.assertEqual(result["exitCode"], 2)

    def test_ReportCannotPromoteMismatchOrUnknown(self):
        from run_validation import evaluate
        good = self.evidence()
        result = evaluate(good)
        self.assertEqual(result["exitCode"], 2)
        self.assertTrue(all(row["state"] == "Satisfied" for group, row in result["groups"].items() if group != "V07"))
        mismatch = copy.deepcopy(good)
        mismatch["labels"]["contract"]["exitCode"] = 8
        mismatch["labels"]["contract"]["tests"]["validation_sampling.RotatedAverageMustUseTargetArea"]["outcome"] = "Failed"
        mismatch["labels"]["contract"]["tests"]["validation_sampling.RotatedAverageMustUseTargetArea"]["output"] = 'WARP_VALUE {"red":1}'
        self.assertEqual(evaluate(mismatch)["exitCode"], 2)
        self.assertEqual(evaluate(mismatch)["groups"]["V04"]["state"], "Unsatisfied")
        unknown = copy.deepcopy(good)
        unknown["labels"]["contract"]["exitCode"] = 8
        row = unknown["labels"]["contract"]["tests"]["validation_memory.AllNativePathsMustBeMetered"]
        row.update(outcome="Failed", output='WARP_COVERAGE {"allocationComplete":0,"nativeAllocations":0}')
        self.assertEqual(evaluate(unknown)["groups"]["V05"]["state"], "Unproven")
        self.assertEqual(evaluate(unknown)["exitCode"], 2)
        missing_exit = copy.deepcopy(good)
        del missing_exit["labels"]["contract"]["exitCode"]
        with self.assertRaises(ValueError):
            evaluate(missing_exit)
        missing_case = copy.deepcopy(good)
        del missing_case["labels"]["characterization"]["tests"]["validation_geometry.NonSquareAxesAndExactCallback"]
        with self.assertRaises(ValueError):
            evaluate(missing_case)
        contradictory = self.evidence()
        contradictory["labels"]["contract"]["tests"]["validation_sampling.RotatedAverageMustUseTargetArea"]["output"] = 'WARP_VALUE {"red":1}'
        with self.assertRaises(ValueError):
            evaluate(contradictory)

    def test_FatalAndSkippedTestsCannotBecomeSatisfied(self):
        from run_validation import evaluate
        fatal = self.evidence()
        fatal["labels"]["fault"]["exitCode"] = 8
        row = fatal["labels"]["fault"]["tests"]["validation_fault.NativeAllocationFaults"]
        row["outcome"] = "Failed"
        rows = json.loads(row["output"])
        rows["records"][1].update(classification="Fatal-native-exit", returnCode=3221225477)
        row["output"] = json.dumps(rows)
        self.assertEqual(evaluate(fatal)["groups"]["V05"]["state"], "Unsatisfied")
        skipped = self.evidence()
        skipped["labels"]["contract"]["tests"]["validation_sampling.RotatedAverageMustUseTargetArea"]["outcome"] = "Skipped"
        with self.assertRaises(ValueError):
            evaluate(skipped)
        corrupt = self.evidence()
        corrupt["labels"]["contract"]["tests"]["validation_memory.AllNativePathsMustBeMetered"]["output"] = 'WARP_COVERAGE {"allocationComplete":true}'
        with self.assertRaises(ValueError):
            evaluate(corrupt)
        timed_out = self.evidence()
        row = timed_out["labels"]["fault"]["tests"]["validation_fault.NativeAllocationFaults"]
        records = json.loads(row["output"])
        records["records"][1].update(timedOut=True, returnCode=None)
        row["output"] = json.dumps(records)
        with self.assertRaises(ValueError):
            evaluate(timed_out)

    def test_VariantIdentityCannotBeMixed(self):
        from run_validation import verify_variant
        root = ROOT / ".local/warp-validation"
        verify_variant("Baseline", "Baseline", root / "deps/baseline/Release/lib/gdal.lib", root)
        with self.assertRaises(ValueError):
            verify_variant("Adapted", "Baseline", root / "deps/baseline/Release/lib/gdal.lib", root)
        with self.assertRaises(ValueError):
            verify_variant("Adapted", "Adapted", root / "deps/baseline/Release/lib/gdal.lib", root)

    def test_JunitErrorsAreNotAnEmptySuccess(self):
        from run_validation import parse_junit
        valid = '<testsuite tests="1"><testcase name="required" status="run"><properties><property name="cmake_labels" value="contract"/></properties></testcase></testsuite>'
        self.assertEqual(parse_junit(valid, {"required"}, "contract", 0)["tests"]["required"]["outcome"], "Passed")
        with self.assertRaises(ValueError):
            parse_junit('<testsuite tests="0"/>', {"required"}, "contract", 0)
        with self.assertRaises(ValueError):
            parse_junit('<testsuite tests="1"><testcase name="required" status="notrun"><skipped/></testcase></testsuite>', {"required"}, "contract", 0)
        with self.assertRaises(ValueError):
            parse_junit(valid.replace('status="run"', 'status="fail"').replace('<properties>', '<failure message="Failed"/><properties>'), {"required"}, "contract", 0)

    def test_IsolationRejectsProductOrOriginalMutation(self):
        output = ROOT / ".local/warp-validation/self-tests"
        output.mkdir(parents=True, exist_ok=True)
        directory = Path(tempfile.mkdtemp(prefix="report-", dir=output))
        product = directory / "protected"
        original = ROOT / ".local/warp-validation/sources" / ("original-guard-" + directory.name)
        product.mkdir()
        original.mkdir()
        (product / "product").write_bytes(b"original-product")
        (original / "source").write_bytes(b"original-source")
        snapshot = directory / "isolation.json"
        checker = ROOT / "tests/warp_validation/scripts/check_isolation.py"
        created = subprocess.run([sys.executable, "-B", str(checker), "--capture", str(snapshot), "--prefix", str(product), "--original", str(original)], capture_output=True, text=True)
        self.assertEqual(created.returncode, 0, created.stdout + created.stderr)
        for target in (product / "product", original / "source"):
            before = target.read_bytes()
            target.write_bytes(b"changed")
            changed = subprocess.run([sys.executable, "-B", str(checker), "--compare", str(snapshot)], capture_output=True, text=True)
            self.assertNotEqual(changed.returncode, 0)
            self.assertIn("ProtectedContentChanged", changed.stdout + changed.stderr)
            target.write_bytes(before)

    def test_ProductReceiptCannotDeclareItselfVerified(self):
        from run_validation import verify_product_receipt
        root = ROOT / ".local/warp-validation"
        directory = Path(tempfile.mkdtemp(prefix="product-negative-", dir=root / "evidence"))
        receipt = directory / "product-run.json"
        receipt.write_text('{"schemaVersion":1,"verified":true}', encoding="utf-8")
        with self.assertRaises(ValueError):
            verify_product_receipt(receipt, root, {"products": {}})


if __name__ == "__main__":
    unittest.main(verbosity=2)
