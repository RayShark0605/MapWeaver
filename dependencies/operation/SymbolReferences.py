"""只读观察原归档中的逐符号定义、未定义声明、弱别名和重定位。

复用ArchiveInventory的唯一COFF解析器，不解包、链接、加载或执行对象。
原始名字相同只表示字面对应，不解析最终链接选择、指令或C++调用语义；
无入边也不证明不可达，任何输出均不是完整拥有目录或资源准入回执。
"""

import argparse
import hashlib
import json
from pathlib import Path
import sys

import ArchiveInventory
from ArchiveInventory import InspectArchive, InventoryError


class ReferenceError(ValueError):
    """输入或目标不成立，不写观察成功文件。"""


def Require(condition, message):
    if not condition:
        raise ReferenceError(message)


def ObserveSymbolReferences(archiveRecord, selectedSymbols):
    Require(isinstance(archiveRecord, dict) and archiveRecord.get('schemaVersion') == 1 and archiveRecord.get('kind') == 'archive-observation'
            and archiveRecord.get('qualification') == 'NotQualified', 'expected original archive-observation schema')
    Require(isinstance(selectedSymbols, (list, tuple)) and 0 < len(selectedSymbols) <= 512, 'explicit bounded target list required')
    Require(all(isinstance(name, str) and 0 < len(name) <= 4096 and not any(character in name for character in '\0\r\n') for name in selectedSymbols), 'invalid symbol name')
    Require(len(set(selectedSymbols)) == len(selectedSymbols), 'duplicate target symbol')
    targets = {name: {'name': name, 'definitions': [], 'undefinedDeclarations': [], 'relocations': [], 'weakAliases': [],
                      'executionReachability': 'Unproven', 'ownershipClassification': 'Unclassified'} for name in selectedSymbols}
    for obj in archiveRecord['objects']:
        identity = {'memberName': obj['memberName'], 'objectSha256': obj['sourceSha256']}
        for symbol in obj['symbols']:
            target = targets.get(symbol['name'])
            if target is None or symbol['storageClass'] not in (2, 3):
                continue
            sectionNumber = symbol['sectionNumber']
            if sectionNumber > 0 or sectionNumber == -1 or (sectionNumber == 0 and symbol['value'] > 0):
                section = obj['sections'][sectionNumber - 1] if sectionNumber > 0 else None
                target['definitions'].append({**identity, 'symbolIndex': symbol['index'], 'storageClass': symbol['storageClass'],
                                              'sectionIndex': sectionNumber, 'sectionName': section['name'] if section else None, 'value': symbol['value']})
            elif sectionNumber == 0 and symbol['storageClass'] == 2:
                target['undefinedDeclarations'].append({**identity, 'symbolIndex': symbol['index'], 'storageClass': symbol['storageClass']})
        for sectionIndex, section in enumerate(obj['sections'], 1):
            for relocation in section['relocations']:
                target = targets.get(relocation['symbolName'])
                if target is not None:
                    target['relocations'].append({**identity, 'sectionIndex': sectionIndex, 'sectionName': section['name'],
                                                  'sectionHasExecutableFlag': bool(section['characteristics'] & 0x20000000), **relocation})
        for weak in obj['weakReferences']:
            for name in {weak['name'], weak['targetName']}:
                if name in targets:
                    targets[name]['weakAliases'].append({**identity, **weak})
    for target in targets.values():
        Require(any(target[key] for key in ('definitions', 'undefinedDeclarations', 'relocations', 'weakAliases')), 'symbol not found: ' + target['name'])
    records = list(targets.values())
    return {'schemaVersion': 1, 'kind': 'symbol-reference-observation', 'qualification': 'NotQualified', 'completeDirectory': False,
            'archiveSha256': archiveRecord['sourceSha256'],
            'tools': {'ArchiveInventory.py': hashlib.sha256(Path(ArchiveInventory.__file__).read_bytes()).hexdigest(),
                      'SymbolReferences.py': hashlib.sha256(Path(__file__).read_bytes()).hexdigest()},
            'targets': records,
            'summary': {'numTargets': len(records), 'numDefinitions': sum(len(row['definitions']) for row in records),
                        'numUndefinedDeclarations': sum(len(row['undefinedDeclarations']) for row in records),
                        'numRelocations': sum(len(row['relocations']) for row in records),
                        'numExecutableSectionRelocations': sum(reference['sectionHasExecutableFlag'] for row in records for reference in row['relocations'])},
            'limitations': ['literal original symbol-name correspondence only', 'not final linker selection or a call graph',
                            'data/debug/startup references are not executed calls', 'no incoming reference does not prove unreachable',
                            'no object size, ownership, resource or stop qualification']}


def Main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', type=Path, required=True)
    parser.add_argument('--sha256', required=True)
    parser.add_argument('--symbol', action='append', required=True)
    parser.add_argument('--output', type=Path, required=True)
    arguments = parser.parse_args()
    try:
        Require(arguments.archive.is_absolute() and arguments.output.is_absolute(), 'explicit absolute input/output paths required')
        Require(not arguments.output.exists(), 'output already exists; refusing overwrite')
        record = ObserveSymbolReferences(InspectArchive(arguments.archive, arguments.sha256), arguments.symbol)
        with arguments.output.open('xb') as stream:
            stream.write((json.dumps(record, ensure_ascii=False, indent=2) + '\n').encode('utf-8'))
        print(json.dumps({'qualification': 'NotQualified', 'completeDirectory': False, **record['summary']}))
        return 0
    except (ReferenceError, InventoryError, OSError, ValueError) as error:
        print('SymbolReferences: ' + str(error), file=sys.stderr)
        return 2


if __name__ == '__main__':
    raise SystemExit(Main())
