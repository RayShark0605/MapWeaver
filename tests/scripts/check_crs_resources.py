"""Run the real resource reader against isolated, disposable resource bundles."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--resources", type=Path, required=True)
    parser.add_argument("--work-root", type=Path, required=True)
    parser.add_argument("--program", required=True)
    parser.add_argument("--case", choices=("valid", "corrupt", "manifest", "missing", "replace"), required=True)
    arguments = parser.parse_args()
    work_root = arguments.work_root.resolve()
    work_root.mkdir(parents=True, exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix="CRS 空间-", dir=work_root)).resolve()
    if not directory.is_relative_to(work_root):
        raise RuntimeError("Resource fixture escaped its workspace")
    shutil.copyfile(arguments.resources / "proj.db", directory / "proj.db")
    shutil.copyfile(arguments.resources / "crs-resources.txt", directory / "crs-resources.txt")
    if arguments.case == "corrupt":
        with (directory / "proj.db").open("r+b") as output:
            output.seek(128)
            output.write(b"corruption-sentinel")
    elif arguments.case == "manifest":
        with (directory / "crs-resources.txt").open("ab") as output:
            output.write(b"UNEXPECTED=1\n")
    elif arguments.case == "missing":
        (directory / "proj.db").unlink()
    environment = os.environ.copy()
    environment["MAPWEAVER_RESOURCE_CASE_DIRECTORY"] = str(directory)
    environment["MAPWEAVER_RESOURCE_CASE"] = arguments.case
    result = subprocess.run([arguments.program, "ControlledResourceIntegrityAndUnicode"], env=environment, timeout=20)
    if result.returncode == 0:
        if not directory.resolve().is_relative_to(work_root):
            raise RuntimeError("Resource fixture cleanup escaped its workspace")
        shutil.rmtree(directory)
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
