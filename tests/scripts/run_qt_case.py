"""运行真正的QtTest用例并显式保存文本日志，不依赖Windows默认控制台输出。"""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--program", required=True, type=Path)
    parser.add_argument("--case", required=True)
    parser.add_argument("--work-root", required=True, type=Path)
    parser.add_argument("--platform-attempt", help="Deliberately request a desktop platform to verify the test entry overrides it")
    arguments = parser.parse_args()
    arguments.work_root.mkdir(parents=True, exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix=arguments.case + "-", dir=arguments.work_root))
    log = directory / "qt-test.txt"
    command = [str(arguments.program.resolve()), arguments.case, "-o", str(log.resolve()) + ",txt"]
    if arguments.platform_attempt:
        command += ["-platform", arguments.platform_attempt]
    result = subprocess.run(command, timeout=50, capture_output=True, creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
    if result.stdout:
        print(result.stdout.decode("utf-8", errors="replace"))
    if result.stderr:
        print(result.stderr.decode("utf-8", errors="replace"))
    if not log.is_file():
        raise RuntimeError("QtTest did not produce its required result log")
    print(log.read_text(encoding="utf-8", errors="replace"))
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
