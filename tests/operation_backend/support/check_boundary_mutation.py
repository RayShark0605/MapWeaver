"""在新隔离源副本中移除catch，验证noexcept本身不是异常封闭；诊断成功不是后端准入。"""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys


def Run(command, destination, expected=0):
    with destination.open('xb') as stream:
        result = subprocess.run(list(map(str, command)), stdout=stream, stderr=subprocess.STDOUT, timeout=120)
    if result.returncode != expected:
        raise ValueError('command failed; original output retained: ' + destination.name + ', exit=' + str(result.returncode))


def Check(arguments):
    if sys.platform != 'win32' or arguments.output_root.exists():
        raise ValueError('this diagnostic requires the qualified Windows toolchain and a new output root')
    for value in (arguments.source_root, arguments.core_sdk, arguments.test_prefix, arguments.output_root, arguments.cmake, arguments.python):
        if not value.is_absolute():
            raise ValueError('all paths must be explicit absolute paths')
    arguments.output_root.mkdir(parents=True, exist_ok=False)
    snapshot = arguments.output_root / 'source'
    paths = {
        'src/warp/OperationBridge.h', 'src/warp/OperationMemory.h', 'src/warp/OperationMemory.cpp',
        'src/warp/native/OperationAllocators.cpp', 'src/warp/native/OperationBoundary.h', 'src/budget/BudgetLedger.h',
        'tests/warp_kernel/support/NewObserver.h', 'tests/warp_kernel/support/NewObserver.cpp',
        'dependencies/operation/ArchiveInventory.py', 'dependencies/operation/NamespaceArchives.py',
    }
    for path in (arguments.source_root / 'tests/operation_backend').rglob('*'):
        if path.is_file() and path.suffix in ('.py', '.cpp', '.h', '.txt', '.md') and '__pycache__' not in path.parts:
            paths.add(path.relative_to(arguments.source_root).as_posix())
    identities = {}
    for name in sorted(paths):
        source = arguments.source_root / name
        target = snapshot / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
        identities[name] = hashlib.sha256(source.read_bytes()).hexdigest()
    header = snapshot / 'src/warp/native/OperationBoundary.h'
    text = header.read_text(encoding='utf-8')
    start = text.index('        try\n')
    end = text.index('        // catch对象', start)
    removed = text[start:end]
    if removed.count('catch') != 2 or removed.count('callable()') != 1:
        raise ValueError('unexpected boundary body; do not guess a mutation')
    text = text[:start] + '''        const auto observed = callable();
        if (observed != OperationStatus::Ok)
        {
            MapWeaverOperationFail(observed);
        }
''' + text[end:]
    header.write_text(text, encoding='utf-8', newline='\n')
    # 缺catch会新发射terminate导入；正常接受表正确拒绝它。仅在这个负向源副本
    # 显式保留该入口，让独立子进程到达真实终止；不修改或放宽仓库接受表。
    preparation = snapshot / 'tests/operation_backend/support/prepare_native_fixture.py'
    policy = preparation.read_text(encoding='utf-8')
    needle = "'__CxxFrameHandler4': 'exception-abi',"
    if policy.count(needle) != 1:
        raise ValueError('unexpected diagnostic mapping anchor')
    preparation.write_text(policy.replace(needle, needle + " '__std_terminate': 'exception-abi',"), encoding='utf-8', newline='\n')
    original = arguments.output_root / 'raw'
    private = arguments.output_root / 'private'
    build = arguments.output_root / 'build'
    common = [arguments.cmake, '-S', snapshot / 'tests/operation_backend', '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
              '-DMAPWEAVER_OPERATION_PRIMITIVES=ON', '-DPython3_EXECUTABLE:FILEPATH=' + str(arguments.python),
              '-DMAPWEAVER_CORE_SDK_PREFIX:PATH=' + str(arguments.core_sdk),
              '-DMAPWEAVER_TEST_DEPENDENCY_PREFIX:PATH=' + str(arguments.test_prefix)]
    Run(common + ['-B', original, '-DMAPWEAVER_OPERATION_UNADAPTED_FIXTURE=ON'], arguments.output_root / 'raw-configure.log')
    Run([arguments.cmake, '--build', original, '--target', 'operation_native_original', '--parallel', '2'], arguments.output_root / 'raw-build.log')
    library = original / 'operation_native_original.lib'
    Run([arguments.python, '-X', 'utf8', '-B', snapshot / 'tests/operation_backend/support/prepare_native_fixture.py',
         'prepare', '--mode', 'closed', '--source-root', snapshot, '--original', library,
         '--compile-commands', original / 'compile_commands.json', '--output-directory', private], arguments.output_root / 'prepare.log')
    Run(common + ['-B', build, '-DMAPWEAVER_OPERATION_UNADAPTED_FIXTURE=OFF',
                  '-DMAPWEAVER_OPERATION_ORIGINAL_ARCHIVE:FILEPATH=' + str(library),
                  '-DMAPWEAVER_OPERATION_PRIVATE_ARCHIVE:FILEPATH=' + str(private / 'private.lib'),
                  '-DMAPWEAVER_OPERATION_PRIVATE_RECEIPT:FILEPATH=' + str(private / 'receipt.json')], arguments.output_root / 'configure.log')
    Run([arguments.cmake, '--build', build, '--target', 'operation_isolation_tests', '--parallel', '2'], arguments.output_root / 'build.log')
    executable = build / 'operation_isolation_tests.exe'
    # 同一真实程序的正常工作先通过，排除坏库/坏入口；随后真实runtime_error越过缺catch的noexcept门。
    Run([executable, 'PrivateValueCatchAndHostExceptionsRemainSeparate'], arguments.output_root / 'native-control.log')
    with (arguments.output_root / 'native-missing-catch.log').open('xb') as stream:
        observed = subprocess.run([str(executable), 'BoundaryReturnsOnlyStatusAndBoundedDiagnostic'], stdout=stream,
                                  stderr=subprocess.STDOUT, timeout=20).returncode
    record = {'kind': 'boundary-negative-control', 'qualification': 'NotQualified', 'normalControlExit': 0,
              'nativeExit': observed, 'expectedNativeExit': 3221226505, 'sourceInputs': identities,
              'mutatedHeaderSha256': hashlib.sha256(header.read_bytes()).hexdigest(),
              'diagnosticOnlyPreservedImport': '__std_terminate',
              'mutatedPreparationSha256': hashlib.sha256(preparation.read_bytes()).hexdigest(),
              'originalHeaderUnchanged': hashlib.sha256((arguments.source_root / 'src/warp/native/OperationBoundary.h').read_bytes()).hexdigest() == identities['src/warp/native/OperationBoundary.h']}
    (arguments.output_root / 'receipt.json').write_text(json.dumps(record, indent=2), encoding='utf-8')
    if observed != 3221226505 or not record['originalHeaderUnchanged']:
        raise ValueError('missing-catch diagnostic did not reproduce the exact native termination')
    print(json.dumps({key: record[key] for key in ('kind', 'qualification', 'normalControlExit', 'nativeExit', 'originalHeaderUnchanged')}))


def Main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source-root', 'core-sdk', 'test-prefix', 'output-root', 'cmake', 'python'):
        parser.add_argument('--' + name, type=Path, required=True)
    arguments = parser.parse_args()
    try:
        Check(arguments)
        return 0
    except (ValueError, OSError, subprocess.TimeoutExpired) as error:
        parser.exit(2, 'BoundaryMutation: ' + str(error) + '\n')


if __name__ == '__main__':
    raise SystemExit(Main())
