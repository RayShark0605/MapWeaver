"""仅准备两个自有测试编译单元的私有副本，不是PROJ准备器或通用导入白名单。"""

import argparse
import hashlib
import json
from pathlib import Path, PureWindowsPath
import re
import sys


SOURCE_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(SOURCE_ROOT / 'dependencies/operation'))
from ArchiveInventory import InspectArchive
from NamespaceArchives import RewriteArchive


SOURCE_INPUTS = (
    'src/warp/OperationBridge.h', 'src/warp/native/OperationAllocators.cpp',
    'src/warp/native/OperationBoundary.h',
    'tests/operation_backend/support/NativeFixture.h', 'tests/operation_backend/support/NativeFixture.cpp',
    'dependencies/operation/ArchiveInventory.py', 'dependencies/operation/NamespaceArchives.py',
    'tests/operation_backend/support/prepare_native_fixture.py',
)
CONFIGURATION = {'language': 'C++17', 'crt': 'MD', 'configuration': 'Release', 'compiler': 'MSVC'}
OBSERVATION_INPUTS = tuple(name for name in SOURCE_INPUTS if name not in (
    'src/warp/native/OperationBoundary.h', 'tests/operation_backend/support/NativeFixture.h', 'tests/operation_backend/support/NativeFixture.cpp')) + (
    'tests/operation_backend/observation/CrossingObservation.h', 'tests/operation_backend/observation/CrossingObservation.cpp')
CLOSED_ENTRIES = {'OperationFixtureCreate', 'OperationFixtureChecksum', 'OperationFixtureDestroy',
                  'OperationFixtureAllocationProtocol', 'OperationFixtureCAllocation', 'OperationFixtureMemoryForms',
                  'OperationFixtureErrorCopies', 'OperationFixtureLengthError', 'OperationFixtureRunBoundary'}
OBSERVATION_ENTRIES = {'OperationFixtureCatchHostErrorByValue', 'OperationFixtureThrowOwnedErrorToHost', 'OperationFixtureCatchHostErrorByReference'}


class FixtureError(ValueError):
    pass


def Require(condition, message):
    if not condition:
        raise FixtureError(message)


def Digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def VerifyFixtureBindings(receipt, sourceRoot, originalArchive, privateArchive, mode='closed'):
    Require(receipt.get('schemaVersion') == 1 and receipt.get('kind') == 'operation-native-fixture' and receipt.get('qualification') == 'NotQualified', 'invalid fixture kind/qualification')
    Require(mode in ('closed', 'crossing-observation') and receipt.get('mode') == mode, 'fixture mode mismatch')
    Require(receipt.get('configuration') == CONFIGURATION, 'fixture configuration mismatch')
    inputs = receipt.get('sourceInputs')
    expectedInputs = SOURCE_INPUTS if mode == 'closed' else OBSERVATION_INPUTS
    Require(isinstance(inputs, dict) and set(inputs) == set(expectedInputs), 'incomplete or foreign source manifest')
    for name, expected in inputs.items():
        Require(Digest(Path(sourceRoot) / name) == expected, 'fixture source identity mismatch: ' + name)
    Require(Digest(originalArchive) == receipt.get('sourceSha256'), 'original archive identity mismatch')
    Require(Digest(privateArchive) == receipt.get('outputSha256'), 'private archive identity mismatch')


def BuildPolicy(record, data, mode='closed'):
    Require(mode in ('closed', 'crossing-observation'), 'unknown fixture mode')
    nativeFile = 'NativeFixture.cpp.obj' if mode == 'closed' else 'CrossingObservation.cpp.obj'
    Require(len(record['objects']) == 2 and {PureWindowsPath(obj['memberName']).name for obj in record['objects']} == {nativeFile, 'OperationAllocators.cpp.obj'}, 'this mode only accepts its two named fixture objects')
    Require(record['summary']['numStartupReferences'] == 0, 'unexpected startup registration in fixture')
    allocatorNames = {
        '??2@YAPEAX_K@Z': '?MapWeaverOperationCppNew@@YAPEAX_K@Z',
        '??2@YAPEAX_KAEBUnothrow_t@std@@@Z': '?MapWeaverOperationCppNewNothrow@@YAPEAX_KAEBUnothrow_t@std@@@Z',
        '??2@YAPEAX_KW4align_val_t@std@@@Z': '?MapWeaverOperationCppNewAligned@@YAPEAX_KW4align_val_t@std@@@Z',
        '??2@YAPEAX_KW4align_val_t@std@@AEBUnothrow_t@1@@Z': '?MapWeaverOperationCppNewAlignedNothrow@@YAPEAX_KW4align_val_t@std@@AEBUnothrow_t@2@@Z',
        '??_U@YAPEAX_K@Z': '?MapWeaverOperationCppNewArray@@YAPEAX_K@Z',
        '??_U@YAPEAX_KAEBUnothrow_t@std@@@Z': '?MapWeaverOperationCppNewArrayNothrow@@YAPEAX_KAEBUnothrow_t@std@@@Z',
        '??_U@YAPEAX_KW4align_val_t@std@@@Z': '?MapWeaverOperationCppNewArrayAligned@@YAPEAX_KW4align_val_t@std@@@Z',
        '??_U@YAPEAX_KW4align_val_t@std@@AEBUnothrow_t@1@@Z': '?MapWeaverOperationCppNewArrayAlignedNothrow@@YAPEAX_KW4align_val_t@std@@AEBUnothrow_t@2@@Z',
        '??3@YAXPEAX@Z': '?MapWeaverOperationCppDelete@@YAXPEAX@Z',
        '??3@YAXPEAXAEBUnothrow_t@std@@@Z': '?MapWeaverOperationCppDeleteNothrow@@YAXPEAXAEBUnothrow_t@std@@@Z',
        '??3@YAXPEAXW4align_val_t@std@@@Z': '?MapWeaverOperationCppDeleteAligned@@YAXPEAXW4align_val_t@std@@@Z',
        '??3@YAXPEAXW4align_val_t@std@@AEBUnothrow_t@1@@Z': '?MapWeaverOperationCppDeleteAlignedNothrow@@YAXPEAXW4align_val_t@std@@AEBUnothrow_t@2@@Z',
        '??3@YAXPEAX_K@Z': '?MapWeaverOperationCppDeleteSized@@YAXPEAX_K@Z',
        '??3@YAXPEAX_KW4align_val_t@std@@@Z': '?MapWeaverOperationCppDeleteSizedAligned@@YAXPEAX_KW4align_val_t@std@@@Z',
        '??_V@YAXPEAX@Z': '?MapWeaverOperationCppDeleteArray@@YAXPEAX@Z',
        '??_V@YAXPEAXAEBUnothrow_t@std@@@Z': '?MapWeaverOperationCppDeleteArrayNothrow@@YAXPEAXAEBUnothrow_t@std@@@Z',
        '??_V@YAXPEAXW4align_val_t@std@@@Z': '?MapWeaverOperationCppDeleteArrayAligned@@YAXPEAXW4align_val_t@std@@@Z',
        '??_V@YAXPEAXW4align_val_t@std@@AEBUnothrow_t@1@@Z': '?MapWeaverOperationCppDeleteArrayAlignedNothrow@@YAXPEAXW4align_val_t@std@@AEBUnothrow_t@2@@Z',
        '??_V@YAXPEAX_K@Z': '?MapWeaverOperationCppDeleteArraySized@@YAXPEAX_K@Z',
        '??_V@YAXPEAX_KW4align_val_t@std@@@Z': '?MapWeaverOperationCppDeleteArraySizedAligned@@YAXPEAX_KW4align_val_t@std@@@Z',
        '__imp_calloc': 'MapWeaverOperationCallocImport',
        '__imp_realloc': 'MapWeaverOperationReallocImport',
        '__imp_free': 'MapWeaverOperationFreeImport',
        '?_Xlength_error@std@@YAXPEBD@Z': '?MapWeaverOperationLengthError@@YAXPEBD@Z',
        '__std_exception_copy': 'MapWeaverOperationExceptionCopy',
        '__std_exception_destroy': 'MapWeaverOperationExceptionDestroy',
    }
    preserve = {
        '??_7type_info@@6B@': 'exception-abi', '_CxxThrowException': 'exception-abi', '__CxxFrameHandler4': 'exception-abi',
        '__GSHandlerCheck_EH4': 'exception-abi',
        '__security_check_cookie': 'platform-primitive', '__security_cookie': 'platform-primitive',
        '__ImageBase': 'image-constant',
        '__imp__invoke_watson': 'platform-primitive', 'memset': 'platform-primitive', 'memcpy': 'platform-primitive', 'strcmp': 'platform-primitive',
        '?nothrow@std@@3Unothrow_t@1@B': 'image-constant',
        # UCRT头中的零初始化selectany整数，仅供平台宽字符指令分派；不是不可变对象或拥有堆。
        '_Avx2WmemEnabledWeakValue': 'platform-primitive',
    }
    for name in ('bad_alloc', 'bad_array_new_length', 'exception', 'runtime_error', 'length_error', 'logic_error'):
        preserve['??_R0?AV' + name + '@std@@@8'] = 'exception-abi'
    entries = CLOSED_ENTRIES if mode == 'closed' else OBSERVATION_ENTRIES
    bridgeNames = entries | {
        'OperationFixtureReadUsed',
        'MapWeaverOperationExceptionCopy', 'MapWeaverOperationExceptionDestroy', 'MapWeaverOperationCheckStop',
        'MapWeaverOperationFail', 'MapWeaverOperationWriteError',
        '?MapWeaverOperationLengthError@@YAXPEBD@Z',
        'MapWeaverOperationMalloc', 'MapWeaverOperationCalloc', 'MapWeaverOperationRealloc',
        'MapWeaverOperationAlignedMalloc', 'MapWeaverOperationFree',
        'MapWeaverOperationMallocImport', 'MapWeaverOperationCallocImport', 'MapWeaverOperationReallocImport', 'MapWeaverOperationFreeImport',
    }
    wrapperNames = {
        'New', 'NewArray', 'NewNothrow', 'NewArrayNothrow', 'Delete', 'DeleteArray', 'DeleteSized', 'DeleteArraySized',
        'DeleteNothrow', 'DeleteArrayNothrow', 'NewAligned', 'NewArrayAligned', 'NewAlignedNothrow', 'NewArrayAlignedNothrow',
        'DeleteAligned', 'DeleteArrayAligned', 'DeleteSizedAligned', 'DeleteArraySizedAligned', 'DeleteAlignedNothrow', 'DeleteArrayAlignedNothrow',
    }
    definitions = {name for obj in record['objects'] for name in obj['externalDefinitions']}
    Require({name for name in definitions if name.startswith('OperationFixture')} == entries, 'fixture entry surface mismatch; crossing entries cannot enter closed mode')
    weakNames = {value['name'] for obj in record['objects'] for value in obj['weakReferences']}
    symbols = {value['name'] for obj in record['objects'] for value in obj['symbols'] if value['storageClass'] in (2, 105)}
    rename = {}
    for name in sorted(symbols):
        if name in allocatorNames:
            Require(allocatorNames[name] in definitions, 'allocation target missing from native fixture')
            rename[name] = allocatorNames[name]
        elif name in preserve:
            continue
        elif name in bridgeNames or any(name.startswith('?MapWeaverOperationCpp' + wrapper + '@@') for wrapper in wrapperNames):
            preserve[name] = 'bridge-entry'
        elif name in definitions or name in weakNames:
            rename[name] = 'MapWeaverOperationPrivate_' + name
        else:
            raise FixtureError('unclassified fixture import: ' + name)
    preserve = {name: category for name, category in preserve.items() if name in symbols}
    knownDirectives = {
        '   /FAILIFMISMATCH:"_MSC_VER=1900" /FAILIFMISMATCH:"_ITERATOR_DEBUG_LEVEL=0" /FAILIFMISMATCH:"RuntimeLibrary=MD_DynamicRelease" /DEFAULTLIB:"msvcprt" /FAILIFMISMATCH:"_CRT_STDIO_ISO_WIDE_SPECIFIERS=0" /alternatename:_Avx2WmemEnabled=_Avx2WmemEnabledWeakValue /FAILIFMISMATCH:"annotate_string=0" /FAILIFMISMATCH:"annotate_vector=0" /DEFAULTLIB:"MSVCRT" /DEFAULTLIB:"OLDNAMES" ',
        '   /FAILIFMISMATCH:"_MSC_VER=1900" /FAILIFMISMATCH:"_ITERATOR_DEBUG_LEVEL=0" /FAILIFMISMATCH:"RuntimeLibrary=MD_DynamicRelease" /DEFAULTLIB:"msvcprt" /FAILIFMISMATCH:"annotate_string=0" /FAILIFMISMATCH:"annotate_vector=0" /FAILIFMISMATCH:"_CRT_STDIO_ISO_WIDE_SPECIFIERS=0" /alternatename:_Avx2WmemEnabled=_Avx2WmemEnabledWeakValue /DEFAULTLIB:"MSVCRT" /DEFAULTLIB:"OLDNAMES" ',
        '   /FAILIFMISMATCH:"_MSC_VER=1900" /FAILIFMISMATCH:"_ITERATOR_DEBUG_LEVEL=0" /FAILIFMISMATCH:"RuntimeLibrary=MD_DynamicRelease" /DEFAULTLIB:"msvcprt" /DEFAULTLIB:"MSVCRT" /DEFAULTLIB:"OLDNAMES" ',
        '   /FAILIFMISMATCH:"_CRT_STDIO_ISO_WIDE_SPECIFIERS=0" /alternatename:_Avx2WmemEnabled=_Avx2WmemEnabledWeakValue /FAILIFMISMATCH:"_MSC_VER=1900" /FAILIFMISMATCH:"_ITERATOR_DEBUG_LEVEL=0" /FAILIFMISMATCH:"RuntimeLibrary=MD_DynamicRelease" /DEFAULTLIB:"msvcprt" /FAILIFMISMATCH:"annotate_string=0" /FAILIFMISMATCH:"annotate_vector=0" /DEFAULTLIB:"MSVCRT" /DEFAULTLIB:"OLDNAMES" ',
    }
    directives = []
    for obj in record['objects']:
        for section in obj['sections']:
            if section['name'] == '.drectve':
                start = obj['dataOffset'] + section['rawOffset']
                value = data[start:start + section['numRawBytes']].decode('utf-8')
                Require(value in knownDirectives, 'unclassified native fixture directives')
                directives.append(value)
    return {'schemaVersion': 1, 'sourceSha256': record['sourceSha256'], 'rename': rename, 'preserve': preserve, 'preserveDirectives': directives}


def PrepareFixture(sourceRoot, originalArchive, compileCommands, outputDirectory, mode='closed'):
    Require(not outputDirectory.exists(), 'fixture output directory already exists')
    names = SOURCE_INPUTS if mode == 'closed' else OBSERVATION_INPUTS
    inputs = {name: Digest(sourceRoot / name) for name in names}
    commands = json.loads(compileCommands.read_text(encoding='utf-8'))
    selected = []
    nativeSource = 'tests/operation_backend/support/NativeFixture.cpp' if mode == 'closed' else 'tests/operation_backend/observation/CrossingObservation.cpp'
    for name in ('src/warp/native/OperationAllocators.cpp', nativeSource):
        matches = [value for value in commands if Path(value['file']).resolve() == (sourceRoot / name).resolve()]
        Require(len(matches) == 1, 'missing or ambiguous native compile command')
        command = matches[0]['command']
        Require(re.search(r'[/\\]cl\.exe(?:"|\s)', command, re.IGNORECASE) is not None and re.search(r'(?:/|-)std:c\+\+17(?:\s|$)', command) is not None and re.search(r'(?:/|-)MD(?:\s|$)', command) is not None, 'native compile configuration is not the qualified fixture combination')
        selected.append(matches[0])
    digest = Digest(originalArchive)
    inventory = InspectArchive(originalArchive, digest)
    policy = BuildPolicy(inventory, originalArchive.read_bytes(), mode)
    outputDirectory.mkdir(parents=True, exist_ok=False)
    (outputDirectory / 'mapping.json').write_text(json.dumps(policy, indent=2) + '\n', encoding='utf-8')
    receipt = RewriteArchive(originalArchive, digest, policy, outputDirectory / 'private.lib')
    receipt.update(kind='operation-native-fixture', mode=mode, sourceInputs=inputs, configuration=CONFIGURATION, actualCompileCommands=selected)
    VerifyFixtureBindings(receipt, sourceRoot, originalArchive, outputDirectory / 'private.lib', mode)
    (outputDirectory / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({key: receipt[key] for key in ('mode', 'qualification', 'numRenamedSymbols', 'numPreservedSymbols', 'deferredRuntimeOwnedSymbols')}))


def Main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('prepare', 'verify'))
    parser.add_argument('--source-root', type=Path, required=True)
    parser.add_argument('--original', type=Path, required=True)
    parser.add_argument('--compile-commands', type=Path)
    parser.add_argument('--output-directory', type=Path)
    parser.add_argument('--archive', type=Path)
    parser.add_argument('--receipt', type=Path)
    parser.add_argument('--mode', choices=('closed', 'crossing-observation'), default='closed')
    arguments = parser.parse_args()
    try:
        for value in (arguments.source_root, arguments.original, arguments.compile_commands, arguments.output_directory, arguments.archive, arguments.receipt):
            Require(value is None or value.is_absolute(), 'all provided fixture paths must be explicit absolute paths')
        if arguments.action == 'prepare':
            Require(arguments.compile_commands is not None and arguments.output_directory is not None, 'prepare requires compile commands and a new output directory')
            PrepareFixture(arguments.source_root, arguments.original, arguments.compile_commands, arguments.output_directory, arguments.mode)
        else:
            Require(arguments.archive is not None and arguments.receipt is not None, 'verify requires archive and receipt')
            receipt = json.loads(arguments.receipt.read_text(encoding='utf-8'))
            VerifyFixtureBindings(receipt, arguments.source_root, arguments.original, arguments.archive, arguments.mode)
            InspectArchive(arguments.archive, receipt['outputSha256'])
            print('Native fixture identity verified; not backend qualification')
        return 0
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(2, 'OperationFixture: ' + str(error) + '\n')


if __name__ == '__main__':
    raise SystemExit(Main())
