"""只读关联固定PROJ启动/具名局部guard与原包定义；不是C++语义解析器或资源准入器。

保留真实归档/对象/原符号身份，只用解名定位源码。支持本固定源中的声明
形式及WKT宏调用；歧义、缺失或损坏默认拒绝。默认模式仅覆盖启动定义锚点；
局部模式仅关联实际MSVC $TSS守卫所在函数的具名static定义，不推定guard
序号到对象的逐一配对。不把所有static/TLS、拥有关系或不可达性说成已闭合。
"""

import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import subprocess
import tarfile


MAX_SOURCE_BYTES = 16 * 1024 * 1024


class DirectoryError(ValueError):
    """源身份或可识别声明不成立；不写观察成功文件。"""


def Require(condition, message):
    if not condition:
        raise DirectoryError(message)


def MaskNonCode(text):
    masked = list(text)
    index = 0
    while index < len(text):
        end = None
        if text.startswith('//', index):
            end = text.find('\n', index)
            end = len(text) if end < 0 else end
        elif text.startswith('/*', index):
            last = text.find('*/', index + 2)
            Require(last >= 0, 'unterminated source comment')
            end = last + 2
        else:
            raw = re.match(r'(?:u8|u|U|L)?R"([^\s()\\]{0,16})\(', text[index:index + 22]) if text[index] in 'uULR' else None
            if raw:
                last = text.find(')' + raw[1] + '"', index + raw.end())
                Require(last >= 0, 'unterminated source raw string')
                end = last + len(raw[1]) + 2
            elif text[index] in ('"', "'"):
                if text[index] == "'" and index + 1 < len(text) and text[index + 1].isalnum() and re.search(r'\b(?:0[xX][0-9a-fA-F]+|[0-9][0-9a-fA-F]*)$', text[:index]) is not None:
                    index += 1
                    continue
                quote = text[index]
                end = index + 1
                while end < len(text) and text[end] != quote:
                    Require(text[end] not in '\r\n', 'unterminated source literal')
                    end += 2 if text[end] == '\\' else 1
                Require(end < len(text), 'unterminated source literal')
                end += 1
        if end is None:
            index += 1
            continue
        for position in range(index, end):
            if text[position] not in '\r\n':
                masked[position] = ' '
        index = end
    return ''.join(masked)


def FindStatementEnd(masked, start):
    brackets = []
    for index in range(start, len(masked)):
        character = masked[index]
        if character in '([{':
            brackets.append(character)
        elif character in ')]}':
            Require(bool(brackets) and brackets.pop() == {')': '(', ']': '[', '}': '{'}[character], 'unterminated initializer brackets')
        elif character == ';' and not brackets:
            return index + 1
    raise DirectoryError('unterminated initializer statement')


def FindDefinition(sourceBytes, name, wktMacro=False):
    Require(isinstance(name, str) and re.fullmatch(r'[A-Za-z_]\w*(?:::[A-Za-z_]\w*)*', name) is not None, 'unsupported source name')
    Require(len(sourceBytes) <= MAX_SOURCE_BYTES, 'source exceeds bounded input size')
    text = sourceBytes.decode('utf-8')
    masked = MaskNonCode(text)
    terminal = name.split('::')[-1]
    candidates = []
    if wktMacro:
        Require('WKTConstants::' in name and terminal != 'constants_', 'unsupported WKT macro target')
        for match in re.finditer(r'(?m)^DEFINE_WKT_CONSTANT\(' + re.escape(terminal) + r'\);', masked):
            candidates.append((match.start(), match.end(), 'const std::string', 'WKTConstants::' + terminal, 'macro-invocation'))
    pattern = re.compile(r'(?m)^[ \t]*(?P<type>(?:static\s+)?(?:const\s+)?(?:std::[A-Za-z_][\w:]*[^;{}=]*?|[A-Za-z_][\w:]*\s*))\b(?P<name>(?:[A-Za-z_]\w*::)*' + re.escape(terminal) + r')\s*(?P<init>[({=;])')
    for match in pattern.finditer(masked):
        typeText = match['type'].strip()
        if '\n\n' in typeText or typeText.startswith(('return', 'auto ')):
            continue
        sourceName = match['name']
        if '::' in name and '::' in sourceName and not name.endswith('::' + sourceName) and name != sourceName:
            continue
        candidates.append((match.start(), FindStatementEnd(masked, match.end() - 1), typeText.removeprefix('static '), sourceName, 'definition'))
    Require(bool(candidates), 'missing source definition: ' + name)
    Require(len(candidates) == 1, 'ambiguous source definition: ' + name)
    start, end, typeText, sourceName, kind = candidates[0]
    actual = text[start:end].encode('utf-8')
    return {'sourceName': sourceName, 'type': typeText, 'kind': kind, 'line': text.count('\n', 0, start) + 1,
            'byteOffset': len(text[:start].encode('utf-8')), 'numBytes': len(actual),
            'definitionSha256': hashlib.sha256(actual).hexdigest(), 'definition': actual.decode('utf-8')}


def FindLocalStaticDefinition(sourceBytes, name, functionName):
    Require(all(isinstance(value, str) and re.fullmatch(r'[A-Za-z_]\w*', value) for value in (name, functionName)), 'unsupported local source name')
    Require(len(sourceBytes) <= MAX_SOURCE_BYTES, 'source exceeds bounded input size')
    text = sourceBytes.decode('utf-8')
    masked = MaskNonCode(text)
    pattern = re.compile(r'(?m)^[ \t]*static[ \t]+(?P<type>[A-Za-z_][\w:<> ,*&\t\r\n]*?)[ \t\r\n]+' + re.escape(name) + r'\s*(?P<init>[({=;])')
    candidates = []
    for match in pattern.finditer(masked):
        end = FindStatementEnd(masked, match.end() - 1)
        braces = []
        for index, character in enumerate(masked[:match.start()]):
            if character == '{':
                braces.append(index)
            elif character == '}':
                Require(bool(braces), 'unbalanced source scope before local static')
                braces.pop()
        if not braces:
            continue
        brace = braces[-1]
        boundary = max(masked.rfind(character, 0, brace) for character in ';{}') + 1
        header = masked[boundary:brace]
        if re.search(r'\b' + re.escape(functionName) + r'\s*\([^{};]*\)[^{};]*$', header) is None:
            continue
        headerStart = boundary + len(header) - len(header.lstrip())
        actual = text[match.start():end].encode('utf-8')
        candidates.append({'sourceName': name, 'functionToken': functionName, 'type': match['type'].strip(),
                           'kind': 'function-local-static-definition', 'line': text.count('\n', 0, match.start()) + 1,
                           'byteOffset': len(text[:match.start()].encode('utf-8')), 'numBytes': len(actual),
                           'definitionSha256': hashlib.sha256(actual).hexdigest(), 'definition': actual.decode('utf-8'),
                           'scopeHeader': text[headerStart:brace].strip(), 'scopeMatching': 'LexicalFunctionTokenOnly'})
    Require(bool(candidates), 'missing local static in the requested function scope: ' + name)
    Require(len(candidates) == 1, 'ambiguous local static definition: ' + name)
    return candidates[0]


def GroupGuardedLocals(archiveRecord, demangledNames):
    Require(archiveRecord.get('schemaVersion') == 1 and archiveRecord.get('kind') == 'archive-observation'
            and archiveRecord.get('qualification') == 'NotQualified', 'expected original archive-observation schema')
    result = []
    for obj in archiveRecord['objects']:
        storage = obj['storageDefinitions']
        guards = [row for row in storage if row['name'].startswith('?$TSS')]
        if not guards:
            continue
        Require(all(re.match(r'^\?\$TSS[0-9]+@\?1\?\?', row['name']) for row in guards), 'unsupported local guard spelling')
        groups = {}
        for row in storage:
            name = row['name']
            if '?1??' not in name:
                continue
            Require(name in demangledNames, 'missing exact local demangling: ' + name)
            declaration = demangledNames[name]
            match = re.search(r"`(?P<scope>.+)'::`(?P<block>[0-9]+)'::(?P<local>[A-Za-z_$][\w$]*)$", declaration)
            Require(match is not None and name.startswith('?' + match['local'] + '@'), 'unsupported or mismatched local demangling: ' + name)
            key = (match['scope'], match['block'])
            group = groups.setdefault(key, {'memberName': obj['memberName'], 'objectSha256': obj['sourceSha256'],
                                           'scopeName': key[0], 'blockNumber': key[1], 'guardAssociation': 'FunctionScopeOnly',
                                           'guards': [], 'locals': []})
            entry = {key: value for key, value in row.items() if key != 'name'}
            entry.update(originalSymbol=name, demangled=declaration, localName=match['local'])
            group['guards' if name.startswith('?$TSS') else 'locals'].append(entry)
        for group in groups.values():
            if not group['guards']:
                continue
            Require(bool(group['locals']), 'guard has no matching same-scope local object')
            result.append(group)
    Require(bool(result), 'archive has no supported local guard groups')
    return result


def ReadOriginalSource(sourceRoot, relative, originalBytes):
    path = PurePosixPath(relative)
    Require(bool(relative) and not path.is_absolute() and all(part not in ('.', '..') for part in relative.split('/')) and ':' not in relative and '\\' not in relative, 'explicit safe relative source path required')
    root = Path(sourceRoot).resolve()
    source = (root / relative).resolve()
    Require(root in source.parents, 'relative source path escapes source root')
    with source.open('rb') as stream:
        actual = stream.read(MAX_SOURCE_BYTES + 1)
    Require(len(actual) <= MAX_SOURCE_BYTES and actual == originalBytes, 'source differs from fixed original package: ' + relative)
    return actual


def GetInitializerName(demangled):
    match = re.fullmatch(r"void __cdecl .*?`dynamic initializer for '(.+)''\(void\)", demangled)
    Require(match is not None, 'unsupported dynamic initializer declaration')
    name = match[1].rsplit(' ', 1)[-1]
    Require(re.fullmatch(r'[A-Za-z_]\w*(?:::[A-Za-z_]\w*)*', name) is not None, 'unsupported dynamic initializer name')
    return name


def ObserveSources(sourceRoot, sourcePackage, archiveRecord, undname, packageLock):
    Require(sourcePackage.stat().st_size == packageLock['bytes'] and hashlib.sha256(sourcePackage.read_bytes()).hexdigest() == packageLock['sha256'], 'fixed source package identity mismatch')
    references = []
    for obj in archiveRecord['objects']:
        if not obj['startupReferences']:
            continue
        components = obj['memberName'].replace('\\', '/').split('/proj.dir/')
        Require(len(components) == 2 and components[1].endswith('.cpp.obj'), 'unsupported source-to-object path')
        relative = 'src/' + components[1].removesuffix('.obj')
        for reference in obj['startupReferences']:
            references.append({'translationUnit': relative, 'objectSha256': obj['sourceSha256'], 'originalSymbol': reference['symbolName'],
                               'sectionIndex': reference['sectionIndex'], 'sectionName': reference['sectionName'], 'offset': reference['offset']})
    Require(bool(references), 'archive has no startup targets to associate with the fixed source')
    for first in range(0, len(references), 25):
        group = references[first:first + 25]
        process = subprocess.run([str(undname), *[entry['originalSymbol'] for entry in group]], capture_output=True, text=True, encoding='utf-8', errors='strict', timeout=30)
        Require(process.returncode == 0, 'explicit undname tool failed')
        names = re.findall(r'is :- "([^"]*)"', process.stdout)
        Require(len(names) == len(group), 'undname output does not cover exact input symbols')
        for entry, demangled in zip(group, names):
            entry['demangled'] = demangled
    originals = {}
    with tarfile.open(sourcePackage, 'r:gz') as package:
        def Read(relative):
            if relative not in originals:
                member = package.getmember('proj-9.9.0/' + relative)
                Require(member.isfile() and member.size <= MAX_SOURCE_BYTES, 'unsupported source package member')
                stream = package.extractfile(member)
                Require(stream is not None, 'missing source package member')
                with stream:
                    originals[relative] = ReadOriginalSource(sourceRoot, relative, stream.read(MAX_SOURCE_BYTES + 1))
            return originals[relative]
        for entry in references:
            relative = entry['translationUnit']
            Read(relative)
            definitionFile = 'src/transformations/defmodel_impl.hpp' if relative == 'src/transformations/defmodel.cpp' else relative
            source = Read(definitionFile)
            target = GetInitializerName(entry['demangled'])
            entry.update(source=definitionFile, target=target)
            entry.update(FindDefinition(source, target, wktMacro=relative == 'src/iso19111/static.cpp' and 'WKTConstants::' in target and not target.endswith('::constants_')))
    return {'schemaVersion': 1, 'kind': 'operation-startup-source-observation', 'qualification': 'NotQualified', 'completeDirectory': False,
            'sourcePackageSha256': packageLock['sha256'], 'archiveSha256': archiveRecord['sourceSha256'],
            'undnameSha256': hashlib.sha256(undname.read_bytes()).hexdigest(),
            'sources': {name: hashlib.sha256(data).hexdigest() for name, data in originals.items()}, 'entries': references,
            'limitations': ['startup definition anchors only', 'not all references or owning resources', 'not a compiler sizeof/alignof result', 'not an adaptation or accepted backend receipt']}


def ObserveGuardedSources(sourceRoot, sourcePackage, archiveRecord, undname, packageLock):
    from SymbolReferences import ObserveSymbolReferences
    Require(sourcePackage.stat().st_size == packageLock['bytes'] and hashlib.sha256(sourcePackage.read_bytes()).hexdigest() == packageLock['sha256'], 'fixed source package identity mismatch')
    selectedObjects = [obj for obj in archiveRecord['objects'] if any(row['name'].startswith('?$TSS') for row in obj['storageDefinitions'])]
    Require(bool(selectedObjects), 'archive has no supported local guard groups')
    selectedNames = list(dict.fromkeys(row['name'] for obj in selectedObjects for row in obj['storageDefinitions'] if '?1??' in row['name']))
    Require(0 < len(selectedNames) <= 512, 'bounded local demangling target list required')
    declarations = {}
    for first in range(0, len(selectedNames), 25):
        group = selectedNames[first:first + 25]
        process = subprocess.run([str(undname), *group], capture_output=True, text=True, encoding='utf-8', errors='strict', timeout=30)
        Require(process.returncode == 0, 'explicit undname tool failed')
        names = re.findall(r'is :- "([^"]*)"', process.stdout)
        Require(len(names) == len(group), 'undname output does not cover exact input symbols')
        declarations.update(zip(group, names))
    groups = GroupGuardedLocals(archiveRecord, declarations)
    originals = {}
    with tarfile.open(sourcePackage, 'r:gz') as package:
        for group in groups:
            components = group['memberName'].replace('\\', '/').split('/proj.dir/')
            Require(len(components) == 2 and components[1].endswith('.cpp.obj'), 'unsupported local source-to-object path')
            relative = 'src/' + components[1].removesuffix('.obj')
            if relative not in originals:
                member = package.getmember('proj-9.9.0/' + relative)
                Require(member.isfile() and member.size <= MAX_SOURCE_BYTES, 'unsupported source package member')
                stream = package.extractfile(member)
                Require(stream is not None, 'missing source package member')
                with stream:
                    originals[relative] = ReadOriginalSource(sourceRoot, relative, stream.read(MAX_SOURCE_BYTES + 1))
            group['translationUnit'] = relative
            function = re.search(r'([A-Za-z_]\w*)\(', group['scopeName'])
            Require(function is not None, 'unsupported local scope function declaration')
            for entry in group['locals']:
                entry['source'] = relative
                entry['sourceDefinition'] = FindLocalStaticDefinition(originals[relative], entry['localName'], function[1])
    selectedSymbols = list(dict.fromkeys(entry['originalSymbol'] for group in groups for role in ('guards', 'locals') for entry in group[role]))
    references = ObserveSymbolReferences(archiveRecord, selectedSymbols)
    return {'schemaVersion': 1, 'kind': 'operation-guarded-local-source-observation', 'qualification': 'NotQualified', 'completeDirectory': False,
            'sourcePackageSha256': packageLock['sha256'], 'archiveSha256': archiveRecord['sourceSha256'],
            'undnameSha256': hashlib.sha256(undname.read_bytes()).hexdigest(),
            'tools': {**references['tools'], 'SourceDirectory.py': hashlib.sha256(Path(__file__).read_bytes()).hexdigest()},
            'sources': {name: hashlib.sha256(data).hexdigest() for name, data in originals.items()}, 'groups': groups, 'symbolReferences': references,
            'summary': {'numFunctionScopes': len(groups), 'numGuardDefinitions': sum(len(group['guards']) for group in groups),
                        'numLocalDefinitions': sum(len(group['locals']) for group in groups), 'numOriginalSourceFiles': len(originals)},
            'limitations': ['MSVC $TSS-named guarded local starting points only; not every local static or TLS object',
                            'function-scope grouping is not a guard-ordinal to object pairing',
                            'source association uses a unique local declaration and lexical function token, not compiler semantic namespace resolution',
                            'source type spelling and section extents are not compiler sizeof/alignof or ownership classification',
                            'relocations are not a call graph, runtime reachability, initialization order or destructor proof',
                            'not a source adaptation, Ready registry, complete resource directory or accepted backend receipt']}


def Main():
    from ArchiveInventory import InspectArchive
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source-root', type=Path, required=True)
    parser.add_argument('--source-package', type=Path, required=True)
    parser.add_argument('--archive', type=Path, required=True)
    parser.add_argument('--sha256', required=True)
    parser.add_argument('--undname', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--guarded-locals', action='store_true', help='Observe only actual MSVC $TSS local function scopes, not the complete static directory')
    arguments = parser.parse_args()
    try:
        Require(all(path.is_absolute() for path in (arguments.source_root, arguments.source_package, arguments.archive, arguments.undname, arguments.output)), 'explicit absolute paths required')
        Require(not arguments.output.exists(), 'output already exists; refusing overwrite')
        lock = json.loads(Path(__file__).resolve().parents[1].joinpath('sources.lock.json').read_text(encoding='utf-8'))
        packageLock = next(item for item in lock['artifacts'] if item['name'] == 'proj-9.9.0.tar.gz')
        archive = InspectArchive(arguments.archive, arguments.sha256)
        observer = ObserveGuardedSources if arguments.guarded_locals else ObserveSources
        record = observer(arguments.source_root, arguments.source_package, archive, arguments.undname, packageLock)
        encoded = (json.dumps(record, ensure_ascii=False, indent=2) + '\n').encode('utf-8')
        with arguments.output.open('xb') as output:
            output.write(encoded)
        summary = record['summary'] if arguments.guarded_locals else {'numStartupDefinitions': len(record['entries']), 'numOriginalSourceFiles': len(record['sources'])}
        print(json.dumps({'qualification': record['qualification'], 'completeDirectory': False, **summary}))
        return 0
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError, tarfile.TarError) as error:
        parser.exit(2, 'SourceDirectory: ' + str(error) + '\n')


if __name__ == '__main__':
    raise SystemExit(Main())
