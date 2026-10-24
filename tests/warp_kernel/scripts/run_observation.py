"""核对低级观察程序的实际输出；驱动成功不把原生No-Go/2晋级为产品通过。"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[3]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--expect-cpp-allocations", type=int, required=True)
    options = parser.parse_args()
    executable = options.executable.resolve(strict=True)
    parent = options.evidence.resolve()
    if not parent.is_relative_to((ROOT / ".local/p3-m01-b").resolve()):
        raise ValueError("ObservationEvidenceOutsideBRoot")
    parent.mkdir(parents=True, exist_ok=True)
    evidence = Path(tempfile.mkdtemp(prefix="native-", dir=parent))
    environment = dict(os.environ)
    for key in list(environment):
        if key.upper().startswith(("GDAL_", "CPL_", "PROJ_", "VSI_")):
            environment.pop(key)
    environment["GDAL_CONFIG_FILE"] = str(evidence / "no-default-gdal-config.ini")
    environment["PROJ_NETWORK"] = "OFF"
    receipt = {"command": [str(executable)], "executableSha256": hashlib.sha256(executable.read_bytes()).hexdigest()}
    try:
        run = subprocess.run([str(executable)], cwd=ROOT, env=environment, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30)
        receipt.update(exit=run.returncode, stdout=run.stdout.decode("utf-8", errors="replace"), stderr=run.stderr.decode("utf-8", errors="replace"))
    except subprocess.TimeoutExpired as error:
        receipt.update(exit="Timeout", stdout=(error.stdout or b"").decode("utf-8", errors="replace"), stderr=(error.stderr or b"").decode("utf-8", errors="replace"))
    (evidence / "run.json").write_text(json.dumps(receipt, ensure_ascii=False, indent=2), encoding="utf-8")
    if receipt["exit"] != 2:
        raise AssertionError(f"Native observation did not return its explicit unqualified exit2: {receipt['exit']}; {evidence}")
    actual = json.loads(receipt["stdout"])
    assert actual["nativeStatus"] == 0 and actual["width"] == 2 and actual["height"] == 3
    assert actual["pixelsCorrect"] and actual["sourcePreserved"] and actual["sameThread"] and actual["directionCorrect"]
    assert actual["forwardCalls"] > 0 and actual["inverseCalls"] > 0 and actual["transformedPoints"] >= 6
    assert actual["ledgerLimit"] == 0 and actual["chargedAtTransform"] == 0
    assert actual["cppAllocations"] == options.expect_cpp_allocations, f"Unmetered C++ allocation count: actual={actual['cppAllocations']} expected={options.expect_cpp_allocations}; {evidence}"
    print(json.dumps({"observationVerified": True, "nativeExit": 2, "backendQualified": False, "actual": actual, "evidence": str(evidence)}, ensure_ascii=False))


if __name__ == "__main__":
    main()
