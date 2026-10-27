"""准备固定原库/context错误接缝派生观察；不生成私有SQLite或资源准入。"""

import argparse
import json
from pathlib import Path, PurePosixPath
import re
import sys
import tarfile

from prepare_lookup_observation import BoundPath, Digest, LookupObservationError, RelativeName, Require, Run, TreeNames, VerifyArchive


RELATIVES = ['src/ctx.cpp', 'src/internal.cpp']
SOURCE_INPUTS = (
    'dependencies/sources.lock.json', 'dependencies/operation/PatchProj.cmake', 'dependencies/operation/source-adaptation.json',
    'tests/operation_backend/observation/ContextErrorObservation.cpp', 'tests/operation_backend/observation/context/CMakeLists.txt',
    'tests/operation_backend/support/prepare_context_observation.py', 'tests/operation_backend/support/prepare_lookup_observation.py',
    'src/warp/OperationBridge.h', 'src/warp/OperationMemory.h', 'src/warp/OperationMemory.cpp',
    'tests/warp_kernel/support/NewObserver.h', 'tests/warp_kernel/support/NewObserver.cpp',
)
SQLITE_INPUTS = ('include/sqlite3.h', 'lib/sqlite3.lib', 'bin/sqlite3.exe')


def VerifyBindings(receipt, sourceRoot, outputRoot):
    Require(receipt.get('schemaVersion') == 1 and receipt.get('kind') == 'operation-context-error-observation'
            and receipt.get('qualification') == 'NotQualified' and receipt.get('completeDirectory') is False
            and receipt.get('realBackendPrepared') is False, 'invalid context observation qualification')
    Require(receipt.get('sourceChanges') == RELATIVES, 'unexpected context observation adaptation scope')
    inputs = receipt.get('sourceInputs')
    Require(isinstance(inputs, dict) and set(inputs) == set(SOURCE_INPUTS), 'incomplete or foreign source manifest')
    for name, expected in inputs.items():
        Require(Digest(BoundPath(sourceRoot, name)) == expected, 'context observation source identity mismatch: ' + name)
    files = receipt.get('files')
    required = {'baseline/prefix/lib/proj.lib', 'adapted/prefix/lib/proj.lib', 'baseline/build/compile_commands.json', 'adapted/build/compile_commands.json'}
    Require(isinstance(files, dict) and required.issubset(files), 'incomplete context library/compile identity')
    for name, expected in files.items():
        Require(Digest(BoundPath(outputRoot, name)) == expected, 'context observation file identity mismatch: ' + name)
    for key, directory in [('originalFiles', 'original/proj-9.9.0'), ('derivedFiles', 'derived/proj-9.9.0')]:
        names = receipt.get(key)
        Require(isinstance(names, list) and names and names == sorted(set(names)), 'incomplete context observation source tree')
        for name in names:
            RelativeName(name)
            Require(directory + '/' + name in files, 'incomplete context observation file identity')
        Require(TreeNames(outputRoot / directory) == names, 'context observation source tree changed')
    Require(receipt['originalFiles'] == receipt['derivedFiles'], 'context source tree names differ')
    changes = [name for name in receipt['originalFiles'] if files['original/proj-9.9.0/' + name] != files['derived/proj-9.9.0/' + name]]
    Require(changes == RELATIVES, 'context source differences exceed the approved file')
    for variant in ('baseline', 'adapted'):
        prefix = variant + '/prefix/'
        installed = sorted(name[len(prefix):] for name in files if name.startswith(prefix))
        Require(installed and TreeNames(outputRoot / variant / 'prefix') == installed, 'context observation installed prefix tree changed')


def Prepare(sourceRoot, archive, sqlitePrefix, outputRoot, cmake):
    Require(sys.platform == 'win32', 'this observation build is currently Windows MSVC Release only')
    Require(not outputRoot.exists(), 'observation output already exists; refusing to overwrite')
    Require(outputRoot.resolve().is_relative_to((sourceRoot / '.local/p3-m01-b').resolve()), 'observation output must remain in the explicit project-local evidence tree')
    item = VerifyArchive(sourceRoot, archive)
    sqliteFiles = {name: Digest(sqlitePrefix / name) for name in SQLITE_INPUTS}
    Require(re.search(r'#define\s+SQLITE_VERSION\s+"3\.54\.1"', (sqlitePrefix / 'include/sqlite3.h').read_text(encoding='utf-8')) is not None, 'reference SQLite version mismatch')
    inputs = {name: Digest(sourceRoot / name) for name in SOURCE_INPUTS}
    with tarfile.open(archive, 'r:gz') as package:
        members = package.getmembers()
        for member in members:
            name = member.name.rstrip('/')
            RelativeName(name)
            Require(PurePosixPath(name).parts[0] == 'proj-9.9.0' and (member.isfile() or member.isdir()), 'unsupported source archive member')
        outputRoot.mkdir(parents=True, exist_ok=False)
        package.extractall(outputRoot / 'original', members=members, filter='data')
    original = outputRoot / 'original/proj-9.9.0'
    derived = outputRoot / 'derived/proj-9.9.0'
    originalFiles = TreeNames(original)
    originalHashes = {name: Digest(original / name) for name in originalFiles}
    script = outputRoot / 'apply-context.cmake'
    script.write_text('include([==[' + (sourceRoot / 'dependencies/operation/PatchProj.cmake').as_posix() + ']==])\nMapWeaverPatchOperationContextErrors([==[' + original.as_posix() + ']==] [==[' + derived.as_posix() + ']==])\n', encoding='utf-8')
    Run([cmake, '-P', script], outputRoot / 'patch.log')
    Require(TreeNames(derived) == originalFiles, 'unexpected added/removed context source file')
    changes = [name for name in originalFiles if Digest(derived / name) != originalHashes[name]]
    Require(changes == RELATIVES, 'source changes exceed context error scope')
    files = {'original/proj-9.9.0/' + name: value for name, value in originalHashes.items()}
    files.update({'derived/proj-9.9.0/' + name: Digest(derived / name) for name in originalFiles})
    for variant, source in [('baseline', original), ('adapted', derived)]:
        build = outputRoot / variant / 'build'
        prefix = outputRoot / variant / 'prefix'
        configuration = [cmake, '-S', source, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_INSTALL_PREFIX:PATH=' + prefix.as_posix(),
            '-DCMAKE_CXX_STANDARD=17', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON', '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL', '-DCMAKE_CXX_FLAGS=/utf-8 /Zc:__cplusplus /I"' + (sourceRoot / 'src').as_posix() + '"',
            '-DEXE_SQLITE3:FILEPATH=' + (sqlitePrefix / 'bin/sqlite3.exe').as_posix(), '-DSQLite3_INCLUDE_DIR:PATH=' + (sqlitePrefix / 'include').as_posix(),
            '-DSQLite3_LIBRARY:FILEPATH=' + (sqlitePrefix / 'lib/sqlite3.lib').as_posix(), '-DBUILD_SHARED_LIBS=OFF', '-DBUILD_TESTING=OFF', '-DBUILD_APPS=OFF', '-DBUILD_EXAMPLES=OFF',
            '-DENABLE_TIFF=OFF', '-DENABLE_CURL=OFF', '-DNLOHMANN_JSON_ORIGIN=internal', '-DEMBED_PROJ_DATA_PATH=OFF', '-DEMBED_RESOURCE_FILES=OFF']
        Run(configuration, outputRoot / (variant + '-configure.log'))
        Run([cmake, '--build', build, '--parallel', '2'], outputRoot / (variant + '-build.log'))
        Run([cmake, '--install', build], outputRoot / (variant + '-install.log'))
        commands = json.loads((build / 'compile_commands.json').read_text(encoding='utf-8'))
        selected = [value for value in commands if Path(value['file']).resolve() in {(source / name).resolve() for name in RELATIVES}]
        Require(len(selected) == len(RELATIVES) and all(re.search(r'[/\-]std:c\+\+17(?:\s|$)', value['command']) and re.search(r'[/\-]MD(?:\s|$)', value['command']) for value in selected), 'context observation compilation is not C++17/MD')
        files[variant + '/build/compile_commands.json'] = Digest(build / 'compile_commands.json')
        for name in TreeNames(prefix):
            files[variant + '/prefix/' + name] = Digest(prefix / name)
    Require({name: Digest(original / name) for name in originalFiles} == originalHashes, 'original source changed while building')
    Require(sqliteFiles == {name: Digest(sqlitePrefix / name) for name in SQLITE_INPUTS}, 'reference SQLite input changed')
    Require(inputs == {name: Digest(sourceRoot / name) for name in SOURCE_INPUTS}, 'context observation source changed while preparing')
    receipt = {'schemaVersion': 1, 'kind': 'operation-context-error-observation', 'qualification': 'NotQualified', 'completeDirectory': False,
        'sourceInputs': inputs, 'files': files, 'originalFiles': originalFiles, 'derivedFiles': originalFiles, 'sourceChanges': changes,
        'sourceArchive': {'name': item['name'], 'bytes': item['bytes'], 'sha256': item['sha256']}, 'referenceSqlite': sqliteFiles, 'realBackendPrepared': False}
    VerifyBindings(receipt, sourceRoot, outputRoot)
    (outputRoot / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({'qualification': 'NotQualified', 'numOriginalFiles': len(originalFiles), 'sourceChanges': changes, 'realBackendPrepared': False}))


def Main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['prepare', 'verify'])
    parser.add_argument('--source-root', required=True, type=Path)
    parser.add_argument('--archive', required=True, type=Path)
    parser.add_argument('--sqlite-prefix', required=True, type=Path)
    parser.add_argument('--output-root', required=True, type=Path)
    parser.add_argument('--cmake', required=True, type=Path)
    args = parser.parse_args()
    try:
        for path in (args.source_root, args.archive, args.sqlite_prefix, args.output_root, args.cmake):
            Require(path.is_absolute(), 'all observation inputs must be explicit absolute paths')
        if args.action == 'prepare':
            Prepare(args.source_root, args.archive, args.sqlite_prefix, args.output_root, args.cmake)
        else:
            item = VerifyArchive(args.source_root, args.archive)
            receipt = json.loads((args.output_root / 'receipt.json').read_text(encoding='utf-8'))
            Require(receipt.get('sourceArchive') == {'name': item['name'], 'bytes': item['bytes'], 'sha256': item['sha256']}, 'context observation archive binding mismatch')
            Require(receipt.get('referenceSqlite') == {name: Digest(args.sqlite_prefix / name) for name in SQLITE_INPUTS}, 'context observation SQLite binding mismatch')
            VerifyBindings(receipt, args.source_root, args.output_root)
            print('NotQualified context observation bindings verified')
    except (LookupObservationError, OSError, ValueError, KeyError, StopIteration, tarfile.TarError) as error:
        print(str(error), file=sys.stderr)
        return 3
    return 0


if __name__ == '__main__':
    raise SystemExit(Main())
