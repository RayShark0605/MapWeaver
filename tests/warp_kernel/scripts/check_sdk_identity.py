"""核对独立回归的两个拒绝分支，不创建候选 GDAL，也不接触已安装文件。"""

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile


def rejected(command, reason):
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            encoding="utf-8", errors="replace", timeout=30)
    if result.returncode == 0 or reason not in result.stdout:
        raise RuntimeError(f"Expected refusal: {reason}\n{result.stdout}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("cmake", "source", "core-prefix", "kernel-root", "archive", "build"):
        parser.add_argument(f"--{name}", required=True, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="kernel-identity-", dir=args.build) as work:
        root = Path(work)
        recipe = root / "recipe"
        recipe.mkdir()
        original = args.source / "dependencies/gtiff"
        for path in (original / "InstallProduct.cmake", original / "PatchPrivateTiff.cmake",
                     *original.glob("Native*.h"), *original.glob("Native*.inc")):
            shutil.copy2(path, recipe)
        # 即使只读保护回退，也只能触发此哨兵，不能在运行负例时获取或编译真正的三方源码。
        sentinel = root / "producer-entered"
        (recipe / "PrepareCandidate.cmake").write_text(
            f'file(WRITE "{sentinel.as_posix()}" "unexpected")\nmessage(FATAL_ERROR "producer entered")\n',
            encoding="utf-8")
        empty = root / "empty"
        (empty / "lib").mkdir(parents=True)
        check = root / "verify.cmake"
        check.write_text(f'cmake_minimum_required(VERSION 3.28)\ninclude("{(recipe / "InstallProduct.cmake").as_posix()}")\n', encoding="utf-8")
        rejected([args.cmake, f"-DprojectRoot={args.source.as_posix()}",
                  f"-DinstallDirectory={empty.as_posix()}", "-DMAPWEAVER_CONFIGURATION=Release",
                  "-DMAPWEAVER_GTIFF_VERIFY_ONLY=ON", "-P", check],
                 "PreparedProductGtiffRequired")
        if sentinel.exists() or sorted(empty.rglob("*")) != [empty / "lib"]:
            raise RuntimeError("Read-only product verification wrote output or invoked preparation")

        fake = root / "wrong-sdk-archive"
        fake.write_bytes(b"not the prepared GDAL archive")
        (root / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.28)\nproject(IndependentKernelIdentity NONE)\n'
            'add_library(MapWeaver::Gdal STATIC IMPORTED)\n'
            f'set_property(TARGET MapWeaver::Gdal PROPERTY IMPORTED_LOCATION "{fake.as_posix()}")\n'
            f'include("{(args.source / "tests/warp_kernel/CheckKernelIdentity.cmake").as_posix()}")\n'
            'CheckKernelIdentity(receipt)\n', encoding="utf-8")
        rejected([args.cmake, "-S", root, "-B", root / "configured", "-G", "Ninja",
                  f"-DMAPWEAVER_CORE_SOURCE_DIRECTORY={args.source.as_posix()}",
                  f"-DMAPWEAVER_CORE_DEPENDENCY_PREFIX={args.core_prefix.as_posix()}",
                  f"-DMAPWEAVER_KERNEL_ROOT={args.kernel_root.as_posix()}",
                  f"-DMAPWEAVER_KERNEL_ARCHIVE={args.archive.as_posix()}"],
                 "InstalledSdkKernelDoesNotMatchPreparedArchive")
    print("PASS: missing product is not prepared; different SDK archive is rejected")


if __name__ == "__main__":
    main()
