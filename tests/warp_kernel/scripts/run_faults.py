"""每个真实核分配点单独启动原生子进程；崩溃、超时、错误状态和未清理分别保留。"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--identity", type=Path, required=True)
    options = parser.parse_args()
    executable = options.executable.resolve(strict=True)
    identity = options.identity.resolve(strict=True)
    parent = options.evidence.resolve()
    allowed = Path(__file__).resolve().parents[3] / ".local/p3-m01-b"
    if not parent.is_relative_to(allowed.resolve()):
        parser.error("fault evidence must stay in this B candidate workspace")
    parent.mkdir(parents=True, exist_ok=True)
    evidence = Path(tempfile.mkdtemp(prefix="native-faults-", dir=parent))
    environment = {key: value for key, value in os.environ.items() if not key.upper().startswith(("GDAL_", "CPL_", "PROJ_", "VSI_"))}
    environment["GDAL_CONFIG_FILE"] = str(evidence / "explicit-missing-gdal-config")
    environment["PROJ_NETWORK"] = "OFF"
    identities = json.loads(identity.read_text(encoding="utf-8"))
    hashes = {"executable": hashlib.sha256(executable.read_bytes()).hexdigest(), **{name: hashlib.sha256(Path(path).read_bytes()).hexdigest() for name, path in identities.items()}}
    (evidence / "identity.json").write_text(json.dumps({"paths": identities, "sha256": hashes}, indent=2), encoding="utf-8")
    failures = []
    runs = []
    for sampling in ("nearest", "bilinear"):
        num_allocations = None
        ordinal = 0
        while num_allocations is None or ordinal <= num_allocations:
            command = [str(executable), sampling, str(ordinal)]
            record = {"sampling": sampling, "ordinal": ordinal, "command": command}
            try:
                completed = subprocess.run(command, cwd=evidence, env=environment, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=20)
                record.update(exit=completed.returncode, stdout=completed.stdout, stderr=completed.stderr)
                payload = json.loads(completed.stdout)
                record["payload"] = payload
                if completed.returncode != 0 or payload["passed"] is not True or payload["clean"] is not True or payload["faultOrdinal"] != ordinal:
                    raise ValueError("native return/state/cleanup mismatch")
                if ordinal == 0:
                    observed_allocations = payload["allocationAttempts"]
                    if payload["status"] != 0 or type(observed_allocations) is not int or not 7 <= observed_allocations <= 64 or payload["nativeAllocations"] < 4 or payload["nativeFrees"] != payload["nativeAllocations"]:
                        raise ValueError("actual native allocation path not observed")
                    num_allocations = observed_allocations
                elif payload["unchanged"] is not True or payload["allocationAttempts"] != ordinal or payload["status"] != 3:
                    raise ValueError("fault did not reach the exact selected allocation or wrote output")
            except (subprocess.TimeoutExpired, ValueError, KeyError, TypeError) as error:
                if isinstance(error, subprocess.TimeoutExpired):
                    record.update(exit="Timeout", stdout=(error.stdout or b"").decode("utf-8", errors="replace"), stderr=(error.stderr or b"").decode("utf-8", errors="replace"))
                record["failure"] = str(error)
                failures.append({"sampling": sampling, "ordinal": ordinal, "error": str(error)})
            runs.append(record)
            (evidence / f"{sampling}-{ordinal:02}.json").write_text(json.dumps(record, ensure_ascii=False, indent=2), encoding="utf-8")
            if num_allocations is None:
                break
            ordinal += 1
    summary = {"numRuns": len(runs), "failures": failures, "evidence": str(evidence), "scope": "selected synchronous nearest/masked-bilinear native allocation paths only"}
    (evidence / "summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(summary, ensure_ascii=False))
    return 0 if not failures else 1


if __name__ == "__main__":
    raise SystemExit(main())
