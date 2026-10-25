"""只读清点固定静态库；结构有效不等于资源后端已准入。

仅支持普通 x64 COFF 和 Microsoft ar 成员/索引。未知 bigobj、LTO、
导入对象或 ELF 明确拒绝；不下载、解包、链接、执行或重写输入。
符号索引保留辅助记录所占位置，供后续私有映射消费同一结构。
存储符号、完整CRT/TLS节及守卫导入另列；没有启动引用不代表没有拥有者。
节尺寸/对齐不是对象sizeof/alignof，清点器不从名称或平凡存储推导拥有类别。
"""

import argparse
import hashlib
import json
from pathlib import Path
import re
import struct


MAX_ARCHIVE_BYTES = 512 * 1024 * 1024
ARCHIVE_MAGIC = b'!<arch>\n'


class InventoryError(ValueError):
    """输入身份、结构或当前支持范围不满足；不得生成成功回执。"""


def Require(condition, message):
    if not condition:
        raise InventoryError(message)


def CheckRange(data, offset, numBytes, label, lower=0, upper=None):
    limit = len(data) if upper is None else upper
    Require(lower <= offset <= limit and 0 <= numBytes <= limit - offset, label + ' range is truncated or out of bounds')


def DecodeName(data, label):
    try:
        value = bytes(data).decode('utf-8')
    except UnicodeDecodeError as error:
        raise InventoryError(label + ' has unsupported encoding') from error
    Require(bool(value) and '\0' not in value, label + ' is empty or contains NUL')
    return value


def ReadTerminated(data, offset, label):
    Require(0 <= offset < len(data), label + ' offset is out of bounds')
    end = data.find(b'\0', offset)
    Require(end >= offset, 'unterminated ' + label)
    return DecodeName(data[offset:end], label), end + 1


def ReadStrings(data, offset, count, label):
    Require(count <= len(data) - offset, label + ' string count escapes member')
    values = []
    for _ in range(count):
        value, offset = ReadTerminated(data, offset, label)
        values.append(value)
    Require(offset == len(data), label + ' has unsupported trailing bytes')
    return values


def ParseObject(data):
    CheckRange(data, 0, 20, 'COFF header')
    Require(data[:4] != b'\0\0\xff\xff', 'unsupported bigobj/import/LTO member')
    machine, numSections, _, symbolOffset, numSymbols, optionalSize, characteristics = struct.unpack_from('<HHIIIHH', data)
    Require(machine == 0x8664, 'unsupported COFF machine or member format')
    Require(optionalSize == 0 and not characteristics & 0x2002, 'unsupported optional header or image member')
    Require(0 < numSections < 0xffff, 'unsupported COFF section count')
    headerEnd = 20 + 40 * numSections
    CheckRange(data, 20, 40 * numSections, 'section table')
    strings = b''
    if symbolOffset:
        CheckRange(data, symbolOffset, 18 * numSymbols + 4, 'symbol table', headerEnd)
        stringOffset = symbolOffset + 18 * numSymbols
        stringSize = struct.unpack_from('<I', data, stringOffset)[0]
        Require(stringSize >= 4 and stringOffset + stringSize == len(data), 'unsupported or truncated COFF string table')
        strings = data[stringOffset:]
        payloadEnd = symbolOffset
    else:
        Require(numSymbols == 0, 'symbol count without symbol table')
        payloadEnd = len(data)

    def NameFromTable(offset, label):
        Require(4 <= offset < len(strings), label + ' string offset is out of bounds')
        return ReadTerminated(strings, offset, label)[0]

    def SectionName(raw):
        value = raw.split(b'\0', 1)[0]
        if value.startswith(b'/'):
            Require(value[1:].isdigit(), 'unsupported long section name encoding')
            return NameFromTable(int(value[1:]), 'section name')
        return DecodeName(value, 'section name')

    # 所有有效载荷范围先验证，再解析索引；禁止段/重定位覆盖头或符号表。
    intervals = []

    def PayloadRange(offset, size, label):
        if size:
            CheckRange(data, offset, size, label, headerEnd, payloadEnd)
            intervals.append((offset, offset + size, label))

    sections = []
    for index in range(numSections):
        position = 20 + index * 40
        rawName, physicalSize, virtualAddress, rawSize, rawOffset, relocationOffset, lineOffset, numRelocations, numLines, flags = struct.unpack_from('<8sIIIIIIHHI', data, position)
        Require(not lineOffset and not numLines, 'unsupported COFF line-number table')
        Require(not virtualAddress and not physicalSize, 'unsupported COFF virtual-address layout')
        if rawOffset:
            PayloadRange(rawOffset, rawSize, 'section data')
        else:
            Require(not rawSize or flags & 0x80, 'section data pointer is missing')
        storedRelocations = numRelocations
        skipRelocation = 0
        if flags & 0x01000000:
            Require(numRelocations == 0xffff, 'relocation overflow flag/count mismatch')
            CheckRange(data, relocationOffset, 10, 'relocation overflow', headerEnd, payloadEnd)
            storedRelocations, markerSymbol, markerType = struct.unpack_from('<IIH', data, relocationOffset)
            Require(storedRelocations > 0xffff and markerSymbol == 0 and markerType == 0, 'invalid relocation overflow marker')
            skipRelocation = 1
        PayloadRange(relocationOffset, storedRelocations * 10, 'relocation table')
        Require(bool(relocationOffset) == bool(storedRelocations), 'relocation pointer/count mismatch')
        sections.append({'index': index + 1, 'headerOffset': position, 'name': SectionName(rawName),
                         'numRawBytes': rawSize, 'rawOffset': rawOffset, 'characteristics': flags,
                         'relocationOffset': relocationOffset, 'numRelocations': storedRelocations - skipRelocation,
                         'relocationHeaderEntries': skipRelocation, 'relocations': [], 'comdat': None})
    previousEnd = headerEnd
    for start, end, label in sorted(intervals):
        Require(start >= previousEnd, label + ' overlaps another section or relocation table')
        previousEnd = end

    symbols = []
    byIndex = {}
    sectionAuxiliary = set()
    index = 0
    while index < numSymbols:
        position = symbolOffset + index * 18
        rawName, value, section, symbolType, storage, numAuxiliary = struct.unpack_from('<8sIhHBB', data, position)
        Require(index + numAuxiliary < numSymbols, 'auxiliary records escape symbol table')
        Require(-2 <= section <= numSections, 'symbol section index out of bounds')
        if rawName[:4] == b'\0' * 4:
            name = NameFromTable(struct.unpack_from('<I', rawName, 4)[0], 'symbol name')
        else:
            name = DecodeName(rawName.split(b'\0', 1)[0], 'symbol name')
        auxiliary = [data[position + (item + 1) * 18:position + (item + 2) * 18] for item in range(numAuxiliary)]
        symbol = {'index': index, 'recordOffset': position, 'name': name, 'value': value, 'sectionNumber': section,
                  'type': symbolType, 'storageClass': storage, 'numAuxiliary': numAuxiliary,
                  'auxiliary': [item.hex() for item in auxiliary], 'auxiliaryKind': None}
        if storage == 105:
            Require(section == 0 and value == 0 and numAuxiliary == 1, 'invalid weak external layout')
            target, search = struct.unpack_from('<II', auxiliary[0])
            Require(search in (1, 2, 3) and auxiliary[0][8:] == b'\0' * 10, 'unsupported weak external search or auxiliary layout')
            symbol.update(auxiliaryKind='weak', weakTargetIndex=target, weakSearch=search)
        elif numAuxiliary:
            if storage == 103:
                Require(name == '.file' and section == -2, 'unsupported file auxiliary layout')
                symbol['auxiliaryKind'] = 'file'
            elif storage == 3 and section > 0 and name == sections[section - 1]['name']:
                Require(numAuxiliary == 1, 'unsupported section auxiliary count')
                Require(section not in sectionAuxiliary, 'duplicate COFF section auxiliary')
                sectionAuxiliary.add(section)
                length, relocations, lines, checksum, association, selection, reserved, highAssociation = struct.unpack('<IHHIHBBH', auxiliary[0])
                current = sections[section - 1]
                Require(value == 0 and length == current['numRawBytes'] and lines == 0, 'section auxiliary does not match section header')
                Require(relocations == min(current['numRelocations'], 0xffff), 'section auxiliary relocation count mismatch')
                Require(not reserved and not highAssociation, 'unsupported section auxiliary reserved fields')
                if current['characteristics'] & 0x1000:
                    Require(selection in range(1, 8), 'invalid COMDAT selection')
                    if selection == 5:
                        Require(1 <= association <= numSections and association != section, 'invalid COMDAT association')
                    current['comdat'] = {'selection': selection, 'associatedSection': association if selection == 5 else None}
                else:
                    Require(selection == 0, 'COMDAT selection on non-COMDAT section')
                symbol.update(auxiliaryKind='section', sectionChecksum=checksum)
            elif storage == 2 and section > 0 and symbolType == 0x20:
                Require(numAuxiliary == 1, 'unsupported function auxiliary count')
                tagIndex, totalSize, linePointer, nextFunction = struct.unpack_from('<IIII', auxiliary[0])
                Require(linePointer == 0, 'unsupported function line-number table')
                symbol.update(auxiliaryKind='function', functionTagIndex=tagIndex, functionNextIndex=nextFunction, functionSize=totalSize)
            elif storage == 101 and name in ('.bf', '.ef'):
                Require(numAuxiliary == 1, 'unsupported function boundary auxiliary count')
                symbol.update(auxiliaryKind='function-boundary', functionNextIndex=struct.unpack_from('<I', auxiliary[0], 12)[0] if name == '.bf' else 0)
            else:
                raise InventoryError('unsupported symbol auxiliary format')
        symbols.append(symbol)
        byIndex[index] = symbol
        index += 1 + numAuxiliary

    weakReferences = []
    for symbol in symbols:
        if symbol['auxiliaryKind'] == 'weak':
            target = byIndex.get(symbol['weakTargetIndex'])
            Require(target is not None and target['storageClass'] in (2, 105), 'weak target is not an external primary symbol')
            weakReferences.append({'symbolIndex': symbol['index'], 'name': symbol['name'], 'targetIndex': target['index'], 'targetName': target['name'], 'search': symbol['weakSearch']})
        for key in ('functionTagIndex', 'functionNextIndex'):
            if key in symbol:
                targetIndex = symbol[key]
                Require(targetIndex == 0 or targetIndex in byIndex, 'function auxiliary target is not a primary symbol')
    completed = set()
    for reference in weakReferences:
        current = reference['symbolIndex']
        chain = set()
        while current not in completed and byIndex[current]['auxiliaryKind'] == 'weak':
            Require(current not in chain, 'weak alias cycle')
            chain.add(current)
            current = byIndex[current]['weakTargetIndex']
        completed.update(chain)

    completedSections = set()
    for section in sections:
        current = section['index']
        chain = set()
        while current not in completedSections:
            Require(current not in chain, 'COMDAT association cycle')
            chain.add(current)
            comdat = sections[current - 1]['comdat']
            if comdat is None or comdat['selection'] != 5:
                break
            current = comdat['associatedSection']
            Require(sections[current - 1]['comdat'] is not None, 'COMDAT association target is not COMDAT')
        completedSections.update(chain)

    startupReferences = []
    # AMD64 relocation 写入宽度；PAIR 的 VirtualAddress 另有含义，当前未资格化。
    relocationWidths = {0: 0, 1: 8, 2: 4, 3: 4, 4: 4, 5: 4, 6: 4, 7: 4, 8: 4, 9: 4, 10: 2, 11: 4, 12: 1}
    for section in sections:
        Require(not section['characteristics'] & 0x1000 or section['comdat'] is not None, 'COMDAT section has no recognized section auxiliary')
        for relocationIndex in range(section['numRelocations']):
            position = section['relocationOffset'] + (relocationIndex + section['relocationHeaderEntries']) * 10
            address, targetIndex, relocationType = struct.unpack_from('<IIH', data, position)
            Require(relocationType in relocationWidths, 'unsupported AMD64 relocation type')
            target = byIndex.get(targetIndex)
            Require(target is not None, 'relocation symbol is not a primary symbol')
            width = relocationWidths[relocationType]
            Require(width <= section['numRawBytes'] and address <= section['numRawBytes'] - width, 'relocation value escapes section data')
            relocation = {'offset': address, 'symbolIndex': targetIndex, 'symbolName': target['name'], 'type': relocationType}
            section['relocations'].append(relocation)
            if section['name'].startswith('.CRT$'):
                startupReferences.append({'sectionIndex': section['index'], 'sectionName': section['name'], **relocation})
    storageDefinitions = []
    for symbol in symbols:
        if symbol['storageClass'] not in (2, 3) or symbol['auxiliaryKind'] is not None or symbol['sectionNumber'] <= 0 or symbol['type'] & 0x30 == 0x20:
            continue
        section = sections[symbol['sectionNumber'] - 1]
        sectionName = section['name']
        # 展开表及CRT指针表不是C++对象存储；CRT/TLS完整节仍单独保留。
        # 不按符号名排除原始指针、编译器局部static、模板或未知用户数据。
        if not section['characteristics'] & 0xc0 or sectionName.split('$', 1)[0] in ('.pdata', '.xdata', '.CRT'):
            continue
        Require(symbol['value'] <= section['numRawBytes'], 'storage symbol range escapes section')
        alignmentCode = (section['characteristics'] >> 20) & 15
        Require(alignmentCode <= 14, 'reserved COFF storage alignment')
        storageDefinitions.append({'symbolIndex': symbol['index'], 'name': symbol['name'], 'storageClass': symbol['storageClass'],
                                   'sectionIndex': section['index'], 'sectionName': sectionName, 'offset': symbol['value'],
                                   'sectionNumBytes': section['numRawBytes'], 'sectionAlignment': (1 << (alignmentCode - 1)) if alignmentCode else None,
                                   'writable': bool(section['characteristics'] & 0x80000000), 'threadLocal': sectionName.split('$', 1)[0] == '.tls'})
    lifetimeSections = []
    for section in sections:
        if section['name'].split('$', 1)[0] not in ('.CRT', '.tls'):
            continue
        # 无文件有效载荷的零填充节仅记录声明extent，不物化该大小，也不伪造文件摘要。
        sectionDigest = None
        if section['rawOffset'] or not section['numRawBytes']:
            sectionDigest = hashlib.sha256(data[section['rawOffset']:section['rawOffset'] + section['numRawBytes']]).hexdigest()
        lifetimeSections.append({'sectionIndex': section['index'], 'sectionName': section['name'], 'numBytes': section['numRawBytes'],
                                 'dataSha256': sectionDigest, 'numRelocations': section['numRelocations']})
    definitions = [symbol['name'] for symbol in symbols if symbol['storageClass'] == 2 and (symbol['sectionNumber'] > 0 or symbol['sectionNumber'] == -1 or symbol['value'] > 0)]
    undefined = [symbol['name'] for symbol in symbols if symbol['storageClass'] == 2 and symbol['sectionNumber'] == 0 and symbol['value'] == 0]
    lifetimeImports = [name for name in undefined if name.removeprefix('__imp_').startswith('_Init_thread') or
                       name.removeprefix('__imp_') in ('_tls_index', 'atexit', '_atexit', '_crt_atexit', '_onexit', '_dllonexit', '__dllonexit',
                                                      '__tlregdtor', '_register_thread_local_exe_atexit_callback', '__cxa_atexit', '__cxa_thread_atexit')]
    return {'format': 'coff-x64', 'machine': machine, 'numSymbolRecords': numSymbols, 'symbolTableOffset': symbolOffset,
            'sections': sections, 'symbols': symbols, 'externalDefinitions': definitions,
            'undefinedExternals': undefined, 'weakReferences': weakReferences, 'startupReferences': startupReferences,
            'storageDefinitions': storageDefinitions, 'lifetimeSections': lifetimeSections, 'lifetimeImports': lifetimeImports}


def ParseLinker(data, ordinal):
    CheckRange(data, 0, 4, 'linker header')
    if ordinal == 0:
        count = struct.unpack_from('>I', data)[0]
        CheckRange(data, 4, 4 * count, 'linker offsets')
        offsets = list(struct.unpack_from('>' + str(count) + 'I', data, 4))
        Require(offsets == sorted(offsets), 'linker offsets are not ordered')
        names = ReadStrings(data, 4 + 4 * count, count, 'linker names')
    else:
        numMembers = struct.unpack_from('<I', data)[0]
        CheckRange(data, 4, 4 * numMembers + 4, 'linker member offsets')
        memberOffsets = list(struct.unpack_from('<' + str(numMembers) + 'I', data, 4))
        Require(memberOffsets == sorted(set(memberOffsets)), 'linker member offsets are not unique/ordered')
        count = struct.unpack_from('<I', data, 4 + 4 * numMembers)[0]
        indicesOffset = 8 + 4 * numMembers
        CheckRange(data, indicesOffset, 2 * count, 'linker member indices')
        indices = struct.unpack_from('<' + str(count) + 'H', data, indicesOffset)
        Require(all(1 <= value <= numMembers for value in indices), 'linker member index out of bounds')
        offsets = [memberOffsets[value - 1] for value in indices]
        names = ReadStrings(data, indicesOffset + 2 * count, count, 'linker names')
        Require(names == sorted(names), 'linker names are not ordered')
    result = {'ordinal': ordinal + 1, 'symbols': [{'name': name, 'memberOffset': offset} for name, offset in zip(names, offsets)]}
    if ordinal == 1:
        result['objectMemberOffsets'] = memberOffsets
    return result


def InspectArchive(archivePath: Path, expectedSha256: str) -> dict:
    """校验原摘要并只读解析；返回观察字典，始终 NotQualified。

    大小和全部偏移在消费前检查。输入路径不进入可共享摘要；成员/符号中
    仍可能含原构建路径，完整输出只能留调用者指定的本地证据目录。
    """
    Require(isinstance(expectedSha256, str) and re.fullmatch('[0-9a-fA-F]{64}', expectedSha256) is not None, 'invalid expected SHA-256 digest')
    archivePath = Path(archivePath)
    try:
        with archivePath.open('rb') as stream:
            data = stream.read(MAX_ARCHIVE_BYTES + 1)
    except OSError as error:
        raise InventoryError('cannot read archive input') from error
    Require(len(data) <= MAX_ARCHIVE_BYTES, 'archive exceeds bounded input size')
    actualSha256 = hashlib.sha256(data).hexdigest()
    Require(actualSha256 == expectedSha256.lower(), 'archive digest mismatch')
    Require(data.startswith(ARCHIVE_MAGIC), 'unsupported archive signature')
    offset = len(ARCHIVE_MAGIC)
    members = []
    objects = []
    linkerMembers = []
    longnames = None
    names = set()
    while offset < len(data):
        CheckRange(data, offset, 60, 'archive member header')
        header = data[offset:offset + 60]
        Require(header[58:60] == b'`\n', 'invalid archive member header terminator')
        sizeText = header[48:58].strip(b' ')
        Require(sizeText.isdigit(), 'invalid archive member size')
        size = int(sizeText)
        bodyOffset = offset + 60
        CheckRange(data, bodyOffset, size, 'archive member data')
        body = data[bodyOffset:bodyOffset + size]
        rawName = DecodeName(header[:16].rstrip(b' '), 'archive member name')
        member = {'headerOffset': offset, 'dataOffset': bodyOffset, 'numBytes': size, 'rawName': rawName}
        if rawName == '/':
            Require(not objects and longnames is None and len(linkerMembers) < 2, 'unsupported linker member order/count')
            linker = ParseLinker(body, len(linkerMembers))
            linkerMembers.append(linker)
            member['kind'] = 'linker'
        elif rawName == '//':
            Require(longnames is None and not objects and body.endswith(b'\0'), 'unsupported longnames member')
            longnames = body
            member['kind'] = 'longnames'
        else:
            if rawName.startswith('/'):
                Require(rawName[1:].isdigit(), 'unsupported archive member kind')
                nameOffset = int(rawName[1:])
                Require(longnames is not None and nameOffset < len(longnames) and (nameOffset == 0 or longnames[nameOffset - 1] == 0), 'long member name is not a string boundary')
                name = ReadTerminated(longnames, nameOffset, 'long member name')[0]
            else:
                Require(rawName.endswith('/') and not rawName.startswith('#1/'), 'unsupported archive member name encoding')
                name = rawName[:-1]
            Require(bool(name), 'empty archive object member name')
            Require(name not in names, 'duplicate archive object member name')
            names.add(name)
            obj = ParseObject(body)
            obj.update(memberName=name, memberOffset=offset, dataOffset=bodyOffset, numBytes=size, sourceSha256=hashlib.sha256(body).hexdigest())
            objects.append(obj)
            member.update(kind='coff', name=name)
        members.append(member)
        offset = bodyOffset + size
        if size & 1:
            Require(offset < len(data) and data[offset:offset + 1] == b'\n', 'invalid or missing archive member padding')
            offset += 1
    Require(bool(objects), 'archive contains no supported object members')
    objectByOffset = {obj['memberOffset']: obj for obj in objects}
    definitionSets = {offset: set(obj['externalDefinitions']) for offset, obj in objectByOffset.items()}
    for linker in linkerMembers:
        if 'objectMemberOffsets' in linker:
            Require(linker['objectMemberOffsets'] == list(objectByOffset), 'linker object offsets do not match actual members')
        for symbol in linker['symbols']:
            Require(symbol['memberOffset'] in objectByOffset, 'linker offset is not an object member header')
            Require(symbol['name'] in definitionSets[symbol['memberOffset']], 'linker symbol is not an actual object definition')
    return {'schemaVersion': 1, 'kind': 'archive-observation', 'qualification': 'NotQualified',
            'sourceSha256': actualSha256, 'numBytes': len(data), 'archiveMembers': members, 'linkerMembers': linkerMembers,
            'objects': objects, 'summary': {'numObjectMembers': len(objects),
                                          'numExternalDefinitions': sum(len(obj['externalDefinitions']) for obj in objects),
                                          'numUndefinedExternals': sum(len(obj['undefinedExternals']) for obj in objects),
                                          'numWeakReferences': sum(len(obj['weakReferences']) for obj in objects),
                                          'numStartupReferences': sum(len(obj['startupReferences']) for obj in objects),
                                          'numStorageDefinitions': sum(len(obj['storageDefinitions']) for obj in objects),
                                          'numLifetimeSections': sum(len(obj['lifetimeSections']) for obj in objects)}}


def Main():
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest='action', required=True)
    inspect = subparsers.add_parser('inspect')
    inspect.add_argument('--archive', required=True, type=Path)
    inspect.add_argument('--sha256', required=True)
    inspect.add_argument('--output', required=True, type=Path)
    arguments = parser.parse_args()
    try:
        Require(arguments.archive.is_absolute() and arguments.output.is_absolute(), 'explicit absolute input/output paths are required')
        Require(not arguments.output.exists(), 'output already exists; refusing overwrite')
        record = InspectArchive(arguments.archive, arguments.sha256)
        # 解析和序列化都完成后才创建文件；独占创建抵御检查与打开之间的竞争。
        encoded = (json.dumps(record, ensure_ascii=False, separators=(',', ':')) + '\n').encode('utf-8')
        with arguments.output.open('xb') as output:
            output.write(encoded)
        print(json.dumps({'qualification': record['qualification'], **record['summary']}))
        return 0
    except (InventoryError, OSError) as error:
        parser.exit(2, 'ArchiveInventory: ' + str(error) + '\n')


if __name__ == '__main__':
    raise SystemExit(Main())
