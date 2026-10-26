"""绑定并隔离固定SQLite组件观察归档；不签发完整PROJ/资源后端准入。"""

import argparse
import hashlib
import json
from pathlib import Path, PureWindowsPath
import re
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'dependencies/operation'))
from ArchiveInventory import InspectArchive
from NamespaceArchives import RewriteArchive, RewriteObject

SOURCE_INPUTS = (
    'dependencies/sources.lock.json', 'dependencies/operation/source-adaptation.json',
    'dependencies/operation/ArchiveInventory.py', 'dependencies/operation/NamespaceArchives.py',
    'src/warp/OperationBridge.h', 'src/warp/OperationMemory.h', 'src/warp/OperationMemory.cpp',
    'src/warp/native/OperationBoundary.h', 'src/warp/native/OperationLifetime.h', 'src/warp/native/OperationLifetime.cpp',
    'src/warp/native/OperationSqlite.h', 'src/warp/native/OperationSqliteInternal.h', 'src/warp/native/OperationSqlite.c',
    'src/warp/native/OperationSqliteMutex.cpp', 'src/warp/native/OperationDatabaseVfs.cpp',
    'tests/operation_backend/CMakeLists.txt', 'tests/operation_backend/SqliteTests.cmake', 'tests/operation_backend/DatabaseTests.cpp',
    'tests/operation_backend/support/SqliteProbe.h', 'tests/operation_backend/support/SqliteProbe.cpp',
    'tests/operation_backend/support/prepare_sqlite_component.py',
)
CONFIGURATION = {'nativeC':99, 'nativeCxx':17, 'crt':'MD', 'configuration':'Release', 'compiler':'MSVC'}
DEFINITIONS = ('SQLITE_THREADSAFE=1','SQLITE_OS_OTHER=1','SQLITE_OMIT_SHARED_CACHE=1','SQLITE_OMIT_LOAD_EXTENSION=1',
    'SQLITE_DEFAULT_CACHE_SIZE=-2048','SQLITE_MAX_MMAP_SIZE=0','SQLITE_USE_URI=0','SQLITE_TEMP_STORE=3','SQLITE_ZERO_MALLOC=1','SQLITE_OMIT_DESERIALIZE=1')
PREFIX = 'MapWeaverOperationSqlitePrivate_'
IDENTITY_SYMBOL = 'MapWeaverOperationSqliteBuildIdentity'
BUILD_IDENTITIES = {'OperationSqlite.c.obj':IDENTITY_SYMBOL, 'OperationSqliteMutex.cpp.obj':'MapWeaverOperationSqliteMutexBuildIdentity',
    'OperationDatabaseVfs.cpp.obj':'MapWeaverOperationDatabaseVfsBuildIdentity', 'SqliteProbe.cpp.obj':'OperationSqliteProbeBuildIdentity'}
ENTRIES = {'MapWeaverOperationCreateSqliteDatabase', 'MapWeaverOperationDestroySqliteDatabase', 'MapWeaverOperationBorrowSqliteHandle',
           'OperationSqliteProbeQuery', 'OperationSqliteProbeMutexCreate', 'OperationSqliteProbeMutexEnter',
           'OperationSqliteProbeMutexTry', 'OperationSqliteProbeMutexLeave', 'OperationSqliteProbeMutexFree', 'OperationSqliteProbeVfsDenials'}


class SqliteComponentError(ValueError):
    pass


def Require(condition, message):
    if not condition:
        raise SqliteComponentError(message)


def Digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def SourceIdentity(sourceRoot):
    inputs = {name:Digest(sourceRoot / name) for name in sorted(SOURCE_INPUTS)}
    canonical = ''.join(name + '=' + value + '\n' for name,value in inputs.items()).encode('utf-8')
    return {'signature':hashlib.sha256(canonical).hexdigest(), 'inputs':inputs}


def VerifyBuildIdentity(record, data, signature, symbolName=IDENTITY_SYMBOL, memberName=None):
    matches = [(obj,symbol) for obj in record['objects'] for symbol in obj['symbols'] if symbol['name'] == symbolName and symbol['storageClass'] == 2 and symbol['sectionNumber'] > 0]
    Require(len(matches) == 1, 'missing or ambiguous compiled SQLite source identity')
    obj,symbol = matches[0]
    Require(memberName is None or PureWindowsPath(obj['memberName']).name == memberName, 'compiled SQLite identity member mismatch')
    section = obj['sections'][symbol['sectionNumber'] - 1]
    expected = signature.encode('ascii') + b'\0'
    Require(0 <= symbol['value'] <= section['numRawBytes'] - len(expected), 'compiled SQLite identity outside object data')
    start = obj['dataOffset'] + section['rawOffset'] + symbol['value']
    Require(data[start:start + len(expected)] == expected, 'compiled SQLite source identity mismatch')


def VerifyBuildIdentities(record, data, signature, prefix=''):
    Require(len(record['objects']) == len(BUILD_IDENTITIES), 'compiled SQLite identity object count mismatch')
    for member,symbol in BUILD_IDENTITIES.items():
        VerifyBuildIdentity(record,data,signature,prefix + symbol,member)


def BuildPolicy(record, data):
    names = {PureWindowsPath(obj['memberName']).name for obj in record['objects']}
    Require(len(record['objects']) == 4 and names == {'OperationSqlite.c.obj','OperationSqliteMutex.cpp.obj','OperationDatabaseVfs.cpp.obj','SqliteProbe.cpp.obj'}, 'unexpected SQLite component objects')
    Require(record['summary']['numStartupReferences'] == 0 and not any(obj['lifetimeSections'] for obj in record['objects']), 'unexpected SQLite component startup/lifetime registration')
    definitions = {name for obj in record['objects'] for name in obj['externalDefinitions']}
    symbols = {value['name'] for obj in record['objects'] for value in obj['symbols'] if value['storageClass'] in (2,105)}
    preserve = {name:'bridge-entry' for name in ENTRIES | {'MapWeaverOperationMalloc','MapWeaverOperationAlignedMalloc','MapWeaverOperationRealloc','MapWeaverOperationFree',
        'MapWeaverOperationAllocationSize','MapWeaverOperationCheckStop','MapWeaverOperationFail','MapWeaverOperationWriteError',
        '?AcquireOperationEpoch@detail@mapweaver@@YA?AW4OperationStatus@12@AEBUOperationEpochDirectory@12@PEAPEAX@Z',
        '?ReleaseOperationEpoch@detail@mapweaver@@YAXPEAX@Z'}}
    platform = {'memcpy','memmove','memset','memcmp','memchr','strcmp','strchr','strrchr','strlen','_fltused',
        '__imp_strncmp','__imp_strspn','__imp_strcspn','__security_cookie','__security_check_cookie','__GSHandlerCheck',
        '__isa_available','__isa_available_default','_Avx2WmemEnabledWeakValue',
        '__imp_InitializeCriticalSectionEx','__imp_DeleteCriticalSection','__imp_EnterCriticalSection','__imp_TryEnterCriticalSection',
        '__imp_LeaveCriticalSection','__imp_GetCurrentThreadId','__imp_GetSystemTimeAsFileTime','__imp_RaiseException'}
    preserve.update({name:'platform-primitive' for name in platform})
    preserve['__ImageBase'] = 'image-constant'
    preserve.update({name:'exception-abi' for name in ('??_7type_info@@6B@','__CxxFrameHandler4','__C_specific_handler','__std_terminate')})
    for name in ('exception','bad_alloc','bad_array_new_length'):
        preserve['??_R0?AV' + name + '@std@@@8'] = 'exception-abi'
    # SQL localtime路径仍可导入动态CRT；未证拥有/停止，不用零malloc导入签发全部CRT通过。
    preserve['__imp__localtime64_s'] = 'runtime-owned-deferred'
    rename = {}
    for name in sorted(symbols):
        if name in preserve:
            continue
        Require(name in definitions, 'unclassified SQLite component import: ' + name)
        rename[name] = PREFIX + name
    preserve = {name:category for name,category in preserve.items() if name in symbols}
    allowedDirectives = {
        '   /FAILIFMISMATCH:"_MSC_VER=1900" /FAILIFMISMATCH:"_ITERATOR_DEBUG_LEVEL=0" /FAILIFMISMATCH:"RuntimeLibrary=MD_DynamicRelease" /DEFAULTLIB:"msvcprt" /DEFAULTLIB:"MSVCRT" /DEFAULTLIB:"OLDNAMES" ',
        '   /FAILIFMISMATCH:"_MSC_VER=1900" /FAILIFMISMATCH:"_ITERATOR_DEBUG_LEVEL=0" /FAILIFMISMATCH:"RuntimeLibrary=MD_DynamicRelease" /DEFAULTLIB:"msvcprt" /FAILIFMISMATCH:"_CRT_STDIO_ISO_WIDE_SPECIFIERS=0" /alternatename:_Avx2WmemEnabled=_Avx2WmemEnabledWeakValue /DEFAULTLIB:"MSVCRT" /DEFAULTLIB:"OLDNAMES" ',
        '   /DEFAULTLIB:"uuid.lib" /DEFAULTLIB:"uuid.lib" /DEFAULTLIB:"MSVCRT" /DEFAULTLIB:"OLDNAMES" /alternatename:__isa_available=__isa_available_default ',
    }
    directives = []
    for obj in record['objects']:
        for section in obj['sections']:
            if section['name'] == '.drectve':
                start = obj['dataOffset'] + section['rawOffset']
                value = data[start:start + section['numRawBytes']].decode('utf-8')
                Require(value in allowedDirectives, 'unclassified SQLite component directive')
                directives.append(value)
    return {'schemaVersion':1, 'sourceSha256':record['sourceSha256'], 'rename':rename, 'preserve':preserve, 'preserveDirectives':directives}


def CheckSource(sourceRoot, archive, sqliteSource):
    lock = json.loads((sourceRoot / 'dependencies/sources.lock.json').read_text(encoding='utf-8'))
    item = next(value for value in lock['artifacts'] if value['name'] == 'sqlite-amalgamation-3540100.zip')
    data = archive.read_bytes()
    Require(len(data) == item['bytes'] and hashlib.sha3_256(data).hexdigest() == item['sha3_256'], 'fixed SQLite source package identity mismatch')
    profile = json.loads((sourceRoot / 'dependencies/operation/source-adaptation.json').read_text(encoding='utf-8'))['sqliteComponent']
    Require(profile['schemaVersion'] == 1 and profile['kind'] == 'operation-sqlite-component-observation' and profile['qualification'] == 'NotQualified'
            and profile['completeDirectory'] is False and profile['sourceChanges'] == [] and profile['sourcePackage'] == item['name']
            and profile['definitions'] == list(DEFINITIONS), 'invalid SQLite source profile')
    names = ('sqlite3.c','sqlite3.h','sqlite3ext.h')
    with zipfile.ZipFile(archive) as package:
        hashes = {name:hashlib.sha256(package.read('sqlite-amalgamation-3540100/' + name)).hexdigest() for name in names}
    Require(profile['files'] == hashes and hashes == {name:Digest(sqliteSource / name) for name in names}, 'SQLite component source differs from locked package')
    return {'name':item['name'], 'bytes':item['bytes'], 'sha3_256':item['sha3_256'], 'files':hashes}


def VerifyCompileCommands(commands, sourceRoot):
    expectedFiles = {sourceRoot / name for name in ('src/warp/native/OperationSqlite.c','src/warp/native/OperationSqliteMutex.cpp','src/warp/native/OperationDatabaseVfs.cpp','tests/operation_backend/support/SqliteProbe.cpp')}
    Require(len(commands) == 4 and {Path(value['file']).resolve() for value in commands} == {value.resolve() for value in expectedFiles}, 'SQLite component compile source set mismatch')
    for command in commands:
        text = command['command']
        defines = [quoted or plain for quoted,plain in re.findall(r'(?:^|\s)[/\-]D(?:"([^"]+)"|(\S+))',text)]
        sqliteDefines = [value for value in defines if value not in ('WIN32','_WINDOWS','NDEBUG')]
        Require(sorted(sqliteDefines) == sorted(DEFINITIONS), 'SQLite component compile definition mismatch')
        Require(re.findall(r'(?:^|\s)[/\-](M[DT]d?)(?=\s|$)',text) == ['MD'], 'SQLite component requires exactly the MD runtime')
        Require(re.findall(r'(?:^|\s)[/\-]std:(\S+)',text) == (['c++17'] if Path(command['file']).suffix == '.cpp' else []), 'SQLite component native language mismatch')
        Require(re.findall(r'(?:^|\s)[/\-](O(?:d|[012sx]))(?=\s|$)',text) == ['O2'] and 'NDEBUG' in defines, 'SQLite component Release optimization mismatch')


def VerifyRewrite(raw, rawData, private, privateData, policy):
    Require(len(raw['objects']) == len(private['objects']), 'SQLite private rewrite object count mismatch')
    offsetMap = {}
    for original,derived in zip(raw['objects'],private['objects']):
        Require(original['memberName'] == derived['memberName'], 'SQLite private rewrite member mismatch')
        expected = RewriteObject(rawData[original['dataOffset']:original['dataOffset'] + original['numBytes']],original,policy)
        actual = privateData[derived['dataOffset']:derived['dataOffset'] + derived['numBytes']]
        Require(expected == actual, 'SQLite private rewrite payload mismatch')
        offsetMap[original['memberOffset']] = derived['memberOffset']
    Require(len(raw['linkerMembers']) == len(private['linkerMembers']) == 2, 'SQLite private rewrite linker count mismatch')
    for original,derived in zip(raw['linkerMembers'],private['linkerMembers']):
        expected = sorted((policy['rename'].get(value['name'],value['name']),offsetMap[value['memberOffset']]) for value in original['symbols'])
        actual = sorted((value['name'],value['memberOffset']) for value in derived['symbols'])
        Require(expected == actual, 'SQLite private rewrite linker symbols mismatch')


def VerifyLinkMap(text):
    rows = re.findall(r'^\s+[0-9a-f]+:[0-9a-f]+\s+(\S+)\s+[0-9a-f]{16}\s+f\s+(\S+)\s*$',text,re.MULTILINE | re.IGNORECASE)
    expected = {PREFIX + name:'private:OperationSqlite.c.obj' for name in ('sqlite3_config','sqlite3_initialize','sqlite3_shutdown','sqlite3_open_v2','sqlite3_close','sqlite3_step','sqlite3_mutex_enter')}
    expected.update({name:'sqlite3:sqlite3.c.obj' for name in ('sqlite3_open_v2','sqlite3_step','sqlite3_finalize','sqlite3_close')})
    expected.update({name:'OperationMemory.cpp.obj' for name in ('MapWeaverOperationMalloc','MapWeaverOperationAlignedMalloc','MapWeaverOperationRealloc','MapWeaverOperationFree')})
    expected['MapWeaverOperationCreateSqliteDatabase'] = 'private:OperationDatabaseVfs.cpp.obj'
    for name,origin in expected.items():
        Require([value for symbol,value in rows if symbol == name] == [origin], 'SQLite link map origin mismatch: ' + name)


def VerifyPolicyReceipt(receipt, policy):
    Require(receipt.get('numRenamedSymbols') == len(policy['rename']) and receipt.get('numPreservedSymbols') == len(policy['preserve'])
        and receipt.get('runtimeOwnedDeferred') == sorted(name for name,value in policy['preserve'].items() if value == 'runtime-owned-deferred'), 'SQLite receipt policy classification mismatch')


def VerifyBindings(receipt, sourceRoot, rawLibrary, privateLibrary, compileCommands, rawBinding):
    Require(receipt.get('schemaVersion') == 1 and receipt.get('kind') == 'operation-sqlite-component-observation'
            and receipt.get('qualification') == 'NotQualified' and receipt.get('completeDirectory') is False and receipt.get('realProjBackendPrepared') is False, 'invalid SQLite component qualification')
    Require(receipt.get('configuration') == CONFIGURATION, 'SQLite component configuration mismatch')
    identity = SourceIdentity(sourceRoot)
    Require(receipt.get('sourceIdentity') == identity and json.loads(rawBinding.read_text(encoding='utf-8')) == identity, 'SQLite component source/tool identity mismatch')
    Require(Digest(rawLibrary) == receipt.get('sourceSha256') and Digest(privateLibrary) == receipt.get('outputSha256')
            and Digest(compileCommands) == receipt.get('compileCommandsSha256'), 'SQLite component archive/compile identity mismatch')
    raw = InspectArchive(rawLibrary, receipt['sourceSha256'])
    private = InspectArchive(privateLibrary, receipt['outputSha256'])
    VerifyBuildIdentities(raw, rawLibrary.read_bytes(), identity['signature'])
    VerifyBuildIdentities(private, privateLibrary.read_bytes(), identity['signature'], PREFIX)
    VerifyCompileCommands(json.loads(compileCommands.read_text(encoding='utf-8')), sourceRoot)
    policy = BuildPolicy(raw,rawLibrary.read_bytes())
    VerifyPolicyReceipt(receipt,policy)
    VerifyRewrite(raw, rawLibrary.read_bytes(), private, privateLibrary.read_bytes(), policy)


def Prepare(sourceRoot, archive, sqliteSource, rawLibrary, compileCommands, rawBinding, output):
    Require(not output.exists(), 'SQLite component output already exists; refusing overwrite')
    source = CheckSource(sourceRoot, archive, sqliteSource)
    identity = SourceIdentity(sourceRoot)
    Require(json.loads(rawBinding.read_text(encoding='utf-8')) == identity, 'raw SQLite source binding is stale')
    data = rawLibrary.read_bytes()
    record = InspectArchive(rawLibrary, hashlib.sha256(data).hexdigest())
    VerifyBuildIdentities(record, data, identity['signature'])
    policy = BuildPolicy(record, data)
    Require(ENTRIES.issubset({name for obj in record['objects'] for name in obj['externalDefinitions']}), 'SQLite component exported POD surface is incomplete')
    commands = json.loads(compileCommands.read_text(encoding='utf-8'))
    VerifyCompileCommands(commands, sourceRoot)
    output.mkdir(parents=True, exist_ok=False)
    derived = output / 'private.lib'
    rewritten = RewriteArchive(rawLibrary, record['sourceSha256'], policy, derived)
    Require(rewritten['outputSha256'] == Digest(derived), 'SQLite rewritten archive identity mismatch')
    receipt = {'schemaVersion':1, 'kind':'operation-sqlite-component-observation', 'qualification':'NotQualified', 'completeDirectory':False,
        'realProjBackendPrepared':False, 'configuration':CONFIGURATION, 'sourceIdentity':identity, 'sourceArchive':source,
        'sourceSha256':record['sourceSha256'], 'outputSha256':Digest(derived), 'compileCommandsSha256':Digest(compileCommands),
        'runtimeOwnedDeferred':sorted(name for name,value in policy['preserve'].items() if value == 'runtime-owned-deferred'),
        'numRenamedSymbols':len(policy['rename']), 'numPreservedSymbols':len(policy['preserve'])}
    VerifyBindings(receipt, sourceRoot, rawLibrary, derived, compileCommands, rawBinding)
    (output / 'policy.json').write_text(json.dumps(policy,indent=2) + '\n',encoding='utf-8')
    (output / 'receipt.json').write_text(json.dumps(receipt,indent=2) + '\n',encoding='utf-8')
    print(json.dumps({key:receipt[key] for key in ('qualification','numRenamedSymbols','numPreservedSymbols','runtimeOwnedDeferred')}))


def Main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=['inputs','prepare','verify'])
    parser.add_argument('--source-root',required=True,type=Path)
    parser.add_argument('--link-map',type=Path)
    for name in ('archive','sqlite-source','raw-library','compile-commands','raw-binding','output-directory'):
        parser.add_argument('--' + name,type=Path)
    args = parser.parse_args()
    try:
        Require(args.source_root.is_absolute(), 'explicit absolute source root required')
        if args.action == 'inputs':
            Require(args.archive is not None and args.archive.is_absolute() and args.sqlite_source is not None and args.sqlite_source.is_absolute(), 'explicit locked SQLite inputs required')
            CheckSource(args.source_root,args.archive,args.sqlite_source)
            print(json.dumps(SourceIdentity(args.source_root),sort_keys=True))
            return 0
        for name in ('archive','sqlite_source','raw_library','compile_commands','raw_binding','output_directory'):
            value = getattr(args,name)
            Require(value is not None and value.is_absolute(), 'explicit absolute SQLite input required: ' + name)
        if args.action == 'prepare':
            Prepare(args.source_root,args.archive,args.sqlite_source,args.raw_library,args.compile_commands,args.raw_binding,args.output_directory)
        else:
            receipt = json.loads((args.output_directory / 'receipt.json').read_text(encoding='utf-8'))
            Require(CheckSource(args.source_root,args.archive,args.sqlite_source) == receipt.get('sourceArchive'), 'SQLite package/source binding mismatch')
            VerifyBindings(receipt,args.source_root,args.raw_library,args.output_directory / 'private.lib',args.compile_commands,args.raw_binding)
            if args.link_map is not None:
                Require(args.link_map.is_absolute(), 'explicit absolute SQLite link map required')
                VerifyLinkMap(args.link_map.read_text(encoding='utf-8'))
            print('NotQualified SQLite component bindings verified')
    except (OSError,ValueError,KeyError,StopIteration,zipfile.BadZipFile) as error:
        print(str(error),file=sys.stderr)
        return 3
    return 0


if __name__ == '__main__':
    raise SystemExit(Main())
