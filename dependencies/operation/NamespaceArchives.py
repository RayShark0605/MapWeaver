"""显式、逐符号分类的普通COFF归档改名；不签发运行或资源准入。

复用ArchiveInventory的结构与原索引，只改外部名称/尾部字符串表，再重建
两个归档索引；指令、重定位索引、aux和COMDAT关联保持。未知符号不回落宿主。
"""

import argparse
import hashlib
import json
from pathlib import Path
import re
import struct

from ArchiveInventory import InspectArchive, InventoryError, MAX_ARCHIVE_BYTES, ParseObject


class NamespaceError(ValueError):
    """身份、分类或保真条件不成立；不写可用候选。"""


def Require(condition, message):
    if not condition:
        raise NamespaceError(message)


def CheckPolicy(record, policy):
    Require(isinstance(policy, dict) and set(policy) == {'schemaVersion', 'sourceSha256', 'rename', 'preserve', 'preserveDirectives'}, 'unsupported policy fields')
    Require(policy['schemaVersion'] == 1 and policy['sourceSha256'] == record['sourceSha256'], 'mapping identity does not match original archive')
    rename = policy['rename']
    preserve = policy['preserve']
    Require(isinstance(rename, dict) and isinstance(preserve, dict), 'invalid symbol policy')
    Require(isinstance(policy['preserveDirectives'], list) and all(isinstance(value, str) for value in policy['preserveDirectives']), 'invalid directive policy')
    Require(not set(rename) & set(preserve), 'symbol cannot be both renamed and preserved')
    categories = {'platform-primitive', 'exception-abi', 'bridge-entry', 'image-constant', 'runtime-owned-deferred'}
    for name, target in rename.items():
        Require(isinstance(name, str) and isinstance(target, str) and name and target and '\0' not in name and '\0' not in target and name != target, 'invalid symbol rename')
    Require(all(isinstance(name, str) and category in categories for name, category in preserve.items()), 'unknown preservation category')
    symbols = {symbol['name'] for obj in record['objects'] for symbol in obj['symbols'] if symbol['storageClass'] in (2, 105)}
    Require(not symbols - set(rename) - set(preserve), 'unclassified external symbols remain')
    Require(not (set(rename) | set(preserve)) - symbols, 'unused symbol policy entries')
    definitions = {name for obj in record['objects'] for name in obj['externalDefinitions']}
    destinations = {}
    for name in definitions:
        destination = rename.get(name, name)
        Require(destination not in destinations or destinations[destination] == name, 'private definition collision')
        destinations[destination] = name


def RewriteObject(data, obj, policy):
    rename = policy['rename']
    for section in obj['sections']:
        if section['name'] != '.drectve':
            continue
        directives = data[section['rawOffset']:section['rawOffset'] + section['numRawBytes']].decode('utf-8')
        Require(directives in policy['preserveDirectives'], 'unclassified linker directive section')
        for match in re.finditer(r'/(?:include|alternatename|export):("[^"]*"|[^\s\0]+)', directives, re.IGNORECASE):
            names = re.split('[=,]', match.group(1).strip('"'))
            Require(not any(name in rename for name in names), 'owned symbol requires explicit linker directive adaptation')
    if obj['symbolTableOffset'] == 0:
        return data
    stringOffset = obj['symbolTableOffset'] + obj['numSymbolRecords'] * 18
    result = bytearray(data[:stringOffset])
    strings = bytearray(data[stringOffset:])
    offsets = {}
    for symbol in obj['symbols']:
        if symbol['storageClass'] not in (2, 105) or symbol['name'] not in rename:
            continue
        replacement = rename[symbol['name']]
        if replacement not in offsets:
            offsets[replacement] = len(strings)
            strings.extend(replacement.encode('utf-8') + b'\0')
        Require(len(strings) <= 0xffffffff, 'COFF string table overflow')
        struct.pack_into('<II', result, symbol['recordOffset'], 0, offsets[replacement])
    struct.pack_into('<I', strings, 0, len(strings))
    result.extend(strings)
    parsed = ParseObject(result)
    Require(parsed['numSymbolRecords'] == obj['numSymbolRecords'], 'symbol index space changed')
    Require([value['auxiliary'] for value in parsed['symbols']] == [value['auxiliary'] for value in obj['symbols']], 'symbol auxiliary records changed')
    Require(result[:obj['symbolTableOffset']] == data[:obj['symbolTableOffset']], 'object code or relocation bytes changed')
    return bytes(result)


def WrapMember(header, body):
    Require(len(body) < 10 ** 10, 'archive member size overflow')
    return header[:48] + str(len(body)).encode('ascii').ljust(10, b' ') + header[58:60] + body + (b'\n' if len(body) & 1 else b'')


def LinkerBody(linker, rename, offsetMap, objectOffsets):
    values = [(rename.get(symbol['name'], symbol['name']), offsetMap[symbol['memberOffset']]) for symbol in linker['symbols']]
    if linker['ordinal'] == 1:
        return struct.pack('>I', len(values)) + b''.join(struct.pack('>I', offset) for _, offset in values) + b''.join(name.encode('utf-8') + b'\0' for name, _ in values)
    Require(len(objectOffsets) <= 0xffff, 'second linker member index overflow')
    values.sort(key=lambda item: item[0])
    byOffset = {offset: index + 1 for index, offset in enumerate(objectOffsets)}
    return (struct.pack('<I', len(objectOffsets)) + b''.join(struct.pack('<I', offset) for offset in objectOffsets)
            + struct.pack('<I', len(values)) + b''.join(struct.pack('<H', byOffset[offset]) for _, offset in values)
            + b''.join(name.encode('utf-8') + b'\0' for name, _ in values))


def RewriteArchive(archivePath: Path, expectedSha256: str, policy: dict, outputPath: Path) -> dict:
    """从已核原输入创建新归档；所有外部符号须有明确类别或映射。

    runtime-owned-deferred只记录已发现但尚未适配的运行库拥有入口，不批准漏计量。
    返回NotQualified回执；后续仍须实际链接、异常/分配和完整后端测试。
    """
    try:
        archivePath = Path(archivePath)
        outputPath = Path(outputPath)
        Require(archivePath.is_absolute() and outputPath.is_absolute(), 'explicit absolute paths are required')
        Require(not outputPath.exists(), 'output exists; refusing overwrite')
        record = InspectArchive(archivePath, expectedSha256)
        CheckPolicy(record, policy)
        data = archivePath.read_bytes()
        Require(hashlib.sha256(data).hexdigest() == record['sourceSha256'], 'original archive changed after inventory')
        Require(len(record['linkerMembers']) == 2, 'unsupported archive without both Microsoft linker members')
        byOffset = {obj['memberOffset']: obj for obj in record['objects']}
        bodies = {}
        for member in record['archiveMembers']:
            offset = member['headerOffset']
            body = data[member['dataOffset']:member['dataOffset'] + member['numBytes']]
            bodies[offset] = RewriteObject(body, byOffset[offset], policy) if offset in byOffset else body
        originalOffsets = [obj['memberOffset'] for obj in record['objects']]
        provisional = {offset: offset for offset in originalOffsets}
        # 索引中偏移的数值不改变长度，先求长度再一次计算最终成员位置。
        for member, linker in zip(record['archiveMembers'][:2], record['linkerMembers']):
            bodies[member['headerOffset']] = LinkerBody(linker, policy['rename'], provisional, originalOffsets)
        offsetMap = {}
        nextOffset = 8
        for member in record['archiveMembers']:
            offsetMap[member['headerOffset']] = nextOffset
            size = len(bodies[member['headerOffset']])
            nextOffset += 60 + size + (size & 1)
        Require(nextOffset <= MAX_ARCHIVE_BYTES, 'rewritten archive exceeds bounded input size')
        objectOffsets = [offsetMap[offset] for offset in originalOffsets]
        for member, linker in zip(record['archiveMembers'][:2], record['linkerMembers']):
            bodies[member['headerOffset']] = LinkerBody(linker, policy['rename'], offsetMap, objectOffsets)
        output = bytearray(b'!<arch>\n')
        for member in record['archiveMembers']:
            originalOffset = member['headerOffset']
            Require(len(output) == offsetMap[originalOffset], 'archive member offset mismatch')
            output.extend(WrapMember(data[originalOffset:originalOffset + 60], bodies[originalOffset]))
        outputSha256 = hashlib.sha256(output).hexdigest()
        with outputPath.open('xb') as stream:
            stream.write(output)
        verified = InspectArchive(outputPath, outputSha256)
        return {'schemaVersion': 1, 'kind': 'private-archive-rewrite', 'qualification': 'NotQualified',
                'sourceSha256': record['sourceSha256'], 'outputSha256': outputSha256,
                'policySha256': hashlib.sha256(json.dumps(policy, sort_keys=True, separators=(',', ':')).encode('utf-8')).hexdigest(),
                'inventoryToolSha256': hashlib.sha256(Path(__file__).with_name('ArchiveInventory.py').read_bytes()).hexdigest(),
                'mapperToolSha256': hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                'numRenamedSymbols': len(policy['rename']), 'numPreservedSymbols': len(policy['preserve']),
                'deferredRuntimeOwnedSymbols': sorted(name for name, category in policy['preserve'].items() if category == 'runtime-owned-deferred'),
                'summary': verified['summary']}
    except (InventoryError, OSError, UnicodeError) as error:
        raise NamespaceError(str(error)) from error


def Main():
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest='action', required=True)
    rewrite = subparsers.add_parser('rewrite')
    rewrite.add_argument('--archive', required=True, type=Path)
    rewrite.add_argument('--sha256', required=True)
    rewrite.add_argument('--mapping', required=True, type=Path)
    rewrite.add_argument('--output', required=True, type=Path)
    rewrite.add_argument('--receipt', required=True, type=Path)
    arguments = parser.parse_args()
    try:
        Require(arguments.mapping.is_absolute() and arguments.receipt.is_absolute(), 'explicit absolute mapping/receipt paths are required')
        Require(not arguments.receipt.exists() and arguments.receipt != arguments.output, 'receipt exists or collides with output')
        policy = json.loads(arguments.mapping.read_text(encoding='utf-8'))
        receipt = RewriteArchive(arguments.archive, arguments.sha256, policy, arguments.output)
        with arguments.receipt.open('x', encoding='utf-8') as stream:
            json.dump(receipt, stream, indent=2)
            stream.write('\n')
        print(json.dumps({'qualification': receipt['qualification'], 'numRenamedSymbols': receipt['numRenamedSymbols'], 'numPreservedSymbols': receipt['numPreservedSymbols']}))
        return 0
    except (NamespaceError, OSError, ValueError) as error:
        parser.exit(2, 'NamespaceArchives: ' + str(error) + '\n')


if __name__ == '__main__':
    raise SystemExit(Main())
