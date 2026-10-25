"""从锁定原包新建两套查询观察；始终NotQualified，不是私有资源后端准备器。"""

import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import subprocess
import sys
import tarfile


SOURCE_INPUTS = (
    'dependencies/sources.lock.json', 'dependencies/operation/PatchProj.cmake',
    'dependencies/operation/source-adaptation.json', 'tests/operation_backend/NoexceptLookupTests.cpp',
    'tests/operation_backend/observation/lookup/CMakeLists.txt',
    'tests/operation_backend/support/prepare_lookup_observation.py',
)
RELATIVE = 'src/iso19111/coordinatesystem.cpp'


class LookupObservationError(ValueError):
    pass


def Require(condition, message):
    if not condition:
        raise LookupObservationError(message)


def Digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def RelativeName(name):
    Require(isinstance(name, str) and name and '\\' not in name and ':' not in name, 'invalid relative observation path')
    path = PurePosixPath(name)
    Require(not path.is_absolute() and '..' not in path.parts and path.as_posix() == name, 'unsafe relative observation path')
    return name


def BoundPath(root, name):
    RelativeName(name)
    path = (root / name).resolve()
    Require(path.is_relative_to(root.resolve()), 'observation path escapes its root')
    return path


def TreeNames(root):
    return sorted(path.relative_to(root).as_posix() for path in root.rglob('*') if path.is_file())


def VerifyObservationBindings(receipt, sourceRoot, outputRoot):
    Require(receipt.get('schemaVersion') == 1 and receipt.get('kind') == 'operation-lookup-observation' and receipt.get('qualification') == 'NotQualified' and receipt.get('completeDirectory') is False, 'invalid lookup observation qualification')
    inputs = receipt.get('sourceInputs')
    Require(isinstance(inputs, dict) and set(inputs) == set(SOURCE_INPUTS), 'incomplete or foreign source manifest')
    for name, expected in inputs.items():
        Require(Digest(BoundPath(sourceRoot, name)) == expected, 'lookup observation source identity mismatch: ' + name)
    files = receipt.get('files')
    required = {'baseline/prefix/lib/proj.lib', 'adapted/prefix/lib/proj.lib', 'baseline/build/compile_commands.json', 'adapted/build/compile_commands.json'}
    Require(isinstance(files, dict) and required.issubset(files), 'incomplete observation library/compile identity')
    for name, expected in files.items():
        Require(Digest(BoundPath(outputRoot, name)) == expected, 'lookup observation file identity mismatch: ' + name)
    for key, directory in [('originalFiles', 'original/proj-9.9.0'), ('derivedFiles', 'derived/proj-9.9.0')]:
        names = receipt.get(key)
        Require(isinstance(names, list) and names and names == sorted(set(names)), 'incomplete observation source tree')
        for name in names:
            RelativeName(name)
            Require(directory + '/' + name in files, 'incomplete observation source file identity')
        Require(TreeNames(outputRoot / directory) == names, 'lookup observation source tree changed')


def Run(command, logPath, timeout=600):
    with logPath.open('xb') as log:
        try:
            result = subprocess.run(list(map(str, command)), stdout=log, stderr=subprocess.STDOUT, timeout=timeout)
        except subprocess.TimeoutExpired as error:
            raise LookupObservationError('observation command timed out: ' + logPath.name) from error
    Require(result.returncode == 0, 'observation command failed (' + str(result.returncode) + '): ' + logPath.name)


def VerifyArchive(sourceRoot, archive):
    lock = json.loads((sourceRoot / 'dependencies/sources.lock.json').read_text(encoding='utf-8'))
    item = next(value for value in lock['artifacts'] if value['name'] == 'proj-9.9.0.tar.gz')
    Require(archive.name == item['name'] and archive.stat().st_size == item['bytes'] and Digest(archive) == item['sha256'], 'fixed PROJ archive identity mismatch')
    return item


def Prepare(sourceRoot, archive, sqlitePrefix, outputRoot, cmake):
    Require(sys.platform == 'win32', 'this observation build is currently Windows MSVC Release only')
    Require(not outputRoot.exists(), 'observation output already exists; refusing to overwrite')
    Require(outputRoot.resolve().is_relative_to((sourceRoot / '.local/p3-m01-b').resolve()), 'observation output must remain in the explicit project-local evidence tree')
    item = VerifyArchive(sourceRoot, archive)
    sqliteFiles = {name: Digest(sqlitePrefix / name) for name in ['include/sqlite3.h', 'lib/sqlite3.lib', 'bin/sqlite3.exe']}
    header = (sqlitePrefix / 'include/sqlite3.h').read_text(encoding='utf-8')
    Require(re.search(r'#define\s+SQLITE_VERSION\s+"3\.54\.1"', header) is not None, 'reference SQLite header is not the fixed version')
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
    script = outputRoot / 'apply-lookup.cmake'
    script.write_text('include([==[' + (sourceRoot / 'dependencies/operation/PatchProj.cmake').as_posix() + ']==])\nMapWeaverPatchOperationLookups([==[' + original.as_posix() + ']==] [==[' + derived.as_posix() + ']==])\n', encoding='utf-8')
    Run([cmake, '-P', script], outputRoot / 'patch.log')
    derivedFiles = TreeNames(derived)
    Require(derivedFiles == originalFiles, 'unexpected added/removed source file')
    changes = [name for name in originalFiles if Digest(derived / name) != originalHashes[name]]
    Require(changes == [RELATIVE], 'source changes exceed the two-query file scope')
    files = {('original/proj-9.9.0/' + name): value for name, value in originalHashes.items()}
    files.update({('derived/proj-9.9.0/' + name): Digest(derived / name) for name in derivedFiles})
    for variant, source in [('baseline', original), ('adapted', derived)]:
        variantRoot = outputRoot / variant
        build = variantRoot / 'build'
        prefix = variantRoot / 'prefix'
        configuration = [cmake, '-S', source, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_INSTALL_PREFIX:PATH=' + prefix.as_posix(),
                         '-DCMAKE_CXX_STANDARD=17', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON', '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL', '-DCMAKE_CXX_FLAGS=/utf-8 /Zc:__cplusplus',
                         '-DEXE_SQLITE3:FILEPATH=' + (sqlitePrefix / 'bin/sqlite3.exe').as_posix(), '-DSQLite3_INCLUDE_DIR:PATH=' + (sqlitePrefix / 'include').as_posix(),
                         '-DSQLite3_LIBRARY:FILEPATH=' + (sqlitePrefix / 'lib/sqlite3.lib').as_posix(), '-DBUILD_SHARED_LIBS=OFF', '-DBUILD_TESTING=OFF', '-DBUILD_APPS=OFF', '-DBUILD_EXAMPLES=OFF',
                         '-DENABLE_TIFF=OFF', '-DENABLE_CURL=OFF', '-DNLOHMANN_JSON_ORIGIN=internal', '-DEMBED_PROJ_DATA_PATH=OFF', '-DEMBED_RESOURCE_FILES=OFF']
        Run(configuration, outputRoot / (variant + '-configure.log'))
        Run([cmake, '--build', build, '--parallel', '2'], outputRoot / (variant + '-build.log'))
        Run([cmake, '--install', build], outputRoot / (variant + '-install.log'))
        commands = json.loads((build / 'compile_commands.json').read_text(encoding='utf-8'))
        selected = [value for value in commands if Path(value['file']).resolve() == (source / RELATIVE).resolve()]
        Require(len(selected) == 1 and re.search(r'[/\-]std:c\+\+17(?:\s|$)', selected[0]['command']) and re.search(r'[/\-]MD(?:\s|$)', selected[0]['command']), 'actual lookup compilation is not C++17/MD')
        files[variant + '/build/compile_commands.json'] = Digest(build / 'compile_commands.json')
        for name in TreeNames(prefix):
            files[variant + '/prefix/' + name] = Digest(prefix / name)
    Require({name: Digest(original / name) for name in originalFiles} == originalHashes, 'original source changed while building')
    Require(sqliteFiles == {name: Digest(sqlitePrefix / name) for name in sqliteFiles}, 'reference SQLite input changed')
    Require(inputs == {name: Digest(sourceRoot / name) for name in SOURCE_INPUTS}, 'observation source changed while preparing')
    receipt = {'schemaVersion': 1, 'kind': 'operation-lookup-observation', 'qualification': 'NotQualified', 'completeDirectory': False,
               'sourceInputs': inputs, 'files': files, 'originalFiles': originalFiles, 'derivedFiles': derivedFiles,
               'sourceArchive': {'name': item['name'], 'bytes': item['bytes'], 'sha256': item['sha256']}, 'referenceSqlite': sqliteFiles,
               'sourceChanges': changes, 'realBackendPrepared': False, 'note': 'Separate processes and unisolated query observation only; not a PROJ/SQLite resource backend'}
    VerifyObservationBindings(receipt, sourceRoot, outputRoot)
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
        for path in [args.source_root, args.archive, args.sqlite_prefix, args.output_root, args.cmake]:
            Require(path.is_absolute(), 'all observation inputs must be explicit absolute paths')
        if args.action == 'prepare':
            Prepare(args.source_root, args.archive, args.sqlite_prefix, args.output_root, args.cmake)
        else:
            item = VerifyArchive(args.source_root, args.archive)
            receipt = json.loads((args.output_root / 'receipt.json').read_text(encoding='utf-8'))
            Require(receipt.get('sourceArchive') == {'name': item['name'], 'bytes': item['bytes'], 'sha256': item['sha256']}, 'observation archive binding mismatch')
            Require(receipt.get('referenceSqlite') == {name: Digest(args.sqlite_prefix / name) for name in ['include/sqlite3.h', 'lib/sqlite3.lib', 'bin/sqlite3.exe']}, 'observation reference SQLite identity mismatch')
            VerifyObservationBindings(receipt, args.source_root, args.output_root)
            print('NotQualified lookup observation bindings verified')
    except (LookupObservationError, OSError, ValueError, KeyError, StopIteration, tarfile.TarError) as error:
        print(str(error), file=sys.stderr)
        return 3
    return 0


if __name__ == '__main__':
    raise SystemExit(Main())
