"""只为测试生成微型 ar/COFF 字节；不读取或复制本机编译产物。"""

import struct


def SectionAux(numBytes, numRelocations=0, selection=0, association=0):
    return struct.pack('<IHHIHBBH', numBytes, numRelocations, 0, 0, association, selection, 0, 0)


def WeakAux(targetIndex, search=3):
    return struct.pack('<II10x', targetIndex, search)


def Symbol(name, section=0, value=0, storage=2, symbolType=0, auxiliary=()):
    return dict(name=name, section=section, value=value, storage=storage, symbolType=symbolType, auxiliary=auxiliary)


def Section(name, data=b'\0' * 8, relocations=(), characteristics=0x40300040, virtualSize=0):
    return dict(name=name, data=data, relocations=relocations, characteristics=characteristics, virtualSize=virtualSize)


def MakeObject(sections, symbols, *, machine=0x8664):
    strings = bytearray(b'\0' * 4)

    def EncodeName(name, section=False):
        encoded = name.encode('utf-8')
        if len(encoded) <= 8:
            return encoded.ljust(8, b'\0')
        offset = len(strings)
        strings.extend(encoded + b'\0')
        return (('/' + str(offset)).encode('ascii').ljust(8, b'\0') if section else struct.pack('<II', 0, offset))

    payload = bytearray()
    sectionHeaders = bytearray()
    payloadOffset = 20 + 40 * len(sections)
    for section in sections:
        dataOffset = payloadOffset + len(payload) if section['data'] else 0
        payload.extend(section['data'])
        relocations = section['relocations']
        relocationOffset = payloadOffset + len(payload) if relocations else 0
        for relocation in relocations:
            payload.extend(struct.pack('<IIH', *relocation))
        sectionHeaders.extend(struct.pack('<8sIIIIIIHHI', EncodeName(section['name'], True), section['virtualSize'], 0,
                                          len(section['data']), dataOffset, relocationOffset, 0,
                                          len(relocations), 0, section['characteristics']))
    symbolTable = bytearray()
    numSymbols = 0
    for symbol in symbols:
        symbolTable.extend(struct.pack('<8sIhHBB', EncodeName(symbol['name']), symbol['value'], symbol['section'],
                                       symbol['symbolType'], symbol['storage'], len(symbol['auxiliary'])))
        for auxiliary in symbol['auxiliary']:
            assert len(auxiliary) == 18
            symbolTable.extend(auxiliary)
        numSymbols += 1 + len(symbol['auxiliary'])
    struct.pack_into('<I', strings, 0, len(strings))
    return struct.pack('<HHIIIHH', machine, len(sections), 0, payloadOffset + len(payload), numSymbols, 0, 0) + sectionHeaders + payload + symbolTable + strings


def Member(name, data):
    encoded = name.encode('ascii')
    assert len(encoded) <= 16
    header = encoded.ljust(16, b' ') + b'0'.ljust(12, b' ') + b'0'.ljust(6, b' ') * 2 + b'100644  ' + str(len(data)).encode('ascii').ljust(10, b' ') + b'`\n'
    assert len(header) == 60
    return header + data + (b'\n' if len(data) % 2 else b'')


def MakeArchive(objects, indexedSymbols=()):
    """indexedSymbols 是 (symbolName, objectIndex)；可重复符号由调用者明确提供。"""
    longnames = bytearray()
    objectMembers = []
    for name, data in objects:
        if len(name) > 15 or '/' in name or '\\' in name:
            memberName = '/' + str(len(longnames))
            longnames.extend(name.encode('ascii') + b'\0')
        else:
            memberName = name + '/'
        objectMembers.append(Member(memberName, data))
    longMember = Member('//', longnames) if longnames else b''
    firstSize = 4 + 4 * len(indexedSymbols) + sum(len(name.encode('utf-8')) + 1 for name, _ in indexedSymbols)
    secondSize = 8 + 4 * len(objects) + 2 * len(indexedSymbols) + sum(len(name.encode('utf-8')) + 1 for name, _ in indexedSymbols)
    offset = 8 + len(Member('/', b'\0' * firstSize)) + len(Member('/', b'\0' * secondSize)) + len(longMember)
    objectOffsets = []
    for member in objectMembers:
        objectOffsets.append(offset)
        offset += len(member)
    firstSymbols = sorted(indexedSymbols, key=lambda item: item[1])
    first = struct.pack('>I', len(firstSymbols)) + b''.join(struct.pack('>I', objectOffsets[index]) for _, index in firstSymbols)
    first += b''.join(name.encode('utf-8') + b'\0' for name, _ in firstSymbols)
    secondSymbols = sorted(indexedSymbols)
    second = struct.pack('<I', len(objects)) + b''.join(struct.pack('<I', value) for value in objectOffsets)
    second += struct.pack('<I', len(secondSymbols)) + b''.join(struct.pack('<H', index + 1) for _, index in secondSymbols)
    second += b''.join(name.encode('utf-8') + b'\0' for name, _ in secondSymbols)
    return b'!<arch>\n' + Member('/', first) + Member('/', second) + longMember + b''.join(objectMembers)


def StartupObject():
    return MakeObject(
        [Section('.text$private', b'\x90' * 8, characteristics=0x60500020), Section('.CRT$XCU', relocations=[(0, 2, 1)])],
        [Symbol('.text$private', section=1, storage=3, auxiliary=[SectionAux(8)]),
         Symbol('InitializeOwnedObject', section=1, symbolType=0x20),
         Symbol('ExternalAllocation'),
         Symbol('WeakAllocation', storage=105, auxiliary=[WeakAux(6)]),
         Symbol('FallbackAllocation'),
         Symbol('.CRT$XCU', section=2, storage=3, auxiliary=[SectionAux(8, 1)]),
         Symbol('.file', section=-2, storage=103, auxiliary=[b'fixture.cpp'.ljust(18, b'\0')])])
