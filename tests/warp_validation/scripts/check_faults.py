"""串行独立故障进程：保存原生终态，绝不将fatal声称为可恢复OOM。"""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def classify(return_code, output, timed_out=False):
    if timed_out:
        return "Unproven-timeout"
    if return_code != 0:
        return "Fatal-native-exit"
    lines = [line[len("WARP_FAULT "):] for line in output.splitlines() if line.startswith("WARP_FAULT ")]
    if len(lines) != 1:
        raise ValueError("MissingOrDuplicateFaultReceipt")
    record = json.loads(lines[0])
    if not isinstance(record, dict) or any(type(record.get(key)) is not int for key in ("status", "ordinal", "allocations", "adapted")):
        raise ValueError("InvalidFaultReceipt")
    if record["status"] not in range(6) or record["ordinal"] not in (1, 2, 8) or record["adapted"] not in (0, 1) or record["allocations"] < 0:
        raise ValueError("InvalidFaultReceipt")
    if record["adapted"] == 0:
        return "Unproven-no-native-hook"
    if record["status"] == 2:
        return "Returned-ResourceExhausted"
    if record["status"] == 0 and record["allocations"] >= record["ordinal"]:
        return "Completed-after-injection-with-checked-pixels"
    return "Unproven-no-recoverable-evidence"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--executable", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    options = parser.parse_args()
    allowed = (Path(__file__).resolve().parents[3] / ".local/warp-validation").resolve()
    executable = options.executable.resolve()
    evidence = options.evidence.resolve()
    if not executable.is_relative_to(allowed) or not evidence.is_relative_to(allowed):
        raise ValueError("FaultPathsOutsideValidationTree")
    evidence.mkdir(parents=True, exist_ok=True)
    attempt = Path(tempfile.mkdtemp(prefix="fault-", dir=evidence))
    records = []
    for ordinal in (1, 2, 8):
        command = [str(executable), "--fault-ordinal", str(ordinal)]
        timed_out = False
        try:
            result = subprocess.run(command, capture_output=True, timeout=15)
            stdout, stderr, return_code = result.stdout, result.stderr, result.returncode
        except subprocess.TimeoutExpired as error:
            stdout, stderr, return_code = error.stdout or b"", error.stderr or b"", None
            timed_out = True
        (attempt / f"{ordinal}-stdout.txt").write_bytes(stdout)
        (attempt / f"{ordinal}-stderr.txt").write_bytes(stderr)
        records.append({"ordinal": ordinal, "command": command, "returnCode": return_code, "timedOut": timed_out, "classification": classify(return_code, stdout.decode("utf-8", errors="replace"), timed_out)})
    receipt = {"attemptDirectory": str(attempt), "executableSha256": hashlib.sha256(executable.read_bytes()).hexdigest(), "records": records}
    (attempt / "faults.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(receipt, indent=2))
    return 2 if any(item["classification"].startswith(("Fatal", "Unproven")) for item in records) else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        print(str(error), file=sys.stderr)
        sys.exit(3)
