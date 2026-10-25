"""只读关联固定PROJ启动引用与原包定义；不是C++语义解析器或资源准入器。

保留真实归档/对象/原符号身份，只用解名定位源码。支持本固定源中的声明
形式及WKT宏调用；歧义、缺失或损坏默认拒绝。输出只覆盖启动定义锚点，
不把局部static、原始指针、所有引用点、拥有关系或不可达性说成已闭合。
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


def Main():
    from ArchiveInventory import InspectArchive
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source-root', type=Path, required=True)
    parser.add_argument('--source-package', type=Path, required=True)
    parser.add_argument('--archive', type=Path, required=True)
    parser.add_argument('--sha256', required=True)
    parser.add_argument('--undname', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    arguments = parser.parse_args()
    try:
        Require(all(path.is_absolute() for path in (arguments.source_root, arguments.source_package, arguments.archive, arguments.undname, arguments.output)), 'explicit absolute paths required')
        Require(not arguments.output.exists(), 'output already exists; refusing overwrite')
        lock = json.loads(Path(__file__).resolve().parents[1].joinpath('sources.lock.json').read_text(encoding='utf-8'))
        packageLock = next(item for item in lock['artifacts'] if item['name'] == 'proj-9.9.0.tar.gz')
        archive = InspectArchive(arguments.archive, arguments.sha256)
        record = ObserveSources(arguments.source_root, arguments.source_package, archive, arguments.undname, packageLock)
        encoded = (json.dumps(record, ensure_ascii=False, indent=2) + '\n').encode('utf-8')
        with arguments.output.open('xb') as output:
            output.write(encoded)
        print(json.dumps({'qualification': record['qualification'], 'completeDirectory': False, 'numStartupDefinitions': len(record['entries']), 'numOriginalSourceFiles': len(record['sources'])}))
        return 0
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError, tarfile.TarError) as error:
        parser.exit(2, 'SourceDirectory: ' + str(error) + '\n')


if __name__ == '__main__':
    raise SystemExit(Main())
