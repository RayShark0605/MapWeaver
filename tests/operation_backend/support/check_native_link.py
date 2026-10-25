"""核对实际编译归档、weak/COMDAT及链接map；运行行为仍由独立C++用例证明。"""

import argparse
import hashlib
import json
from pathlib import Path
import re

from prepare_native_fixture import VerifyFixtureBindings
from ArchiveInventory import InspectArchive


def Check(arguments):
    receipt = json.loads(arguments.receipt.read_text(encoding='utf-8'))
    VerifyFixtureBindings(receipt, arguments.source_root, arguments.original, arguments.archive)
    policy = json.loads(arguments.mapping.read_text(encoding='utf-8'))
    policyDigest = hashlib.sha256(json.dumps(policy, sort_keys=True, separators=(',', ':')).encode('utf-8')).hexdigest()
    if policyDigest != receipt['policySha256']:
        raise ValueError('actual mapping identity mismatch')
    original = InspectArchive(arguments.original, receipt['sourceSha256'])
    private = InspectArchive(arguments.archive, receipt['outputSha256'])
    if len(original['objects']) != len(private['objects']):
        raise ValueError('actual member count changed')
    numWeak = 0
    numComdat = 0
    for before, after in zip(original['objects'], private['objects']):
        if before['memberName'] != after['memberName'] or before['numSymbolRecords'] != after['numSymbolRecords']:
            raise ValueError('actual member/symbol identity changed')
        if [value['auxiliary'] for value in before['symbols']] != [value['auxiliary'] for value in after['symbols']]:
            raise ValueError('actual auxiliary records changed')
        expectedWeak = []
        for item in before['weakReferences']:
            expected = dict(item)
            expected['name'] = policy['rename'].get(item['name'], item['name'])
            expected['targetName'] = policy['rename'].get(item['targetName'], item['targetName'])
            expectedWeak.append(expected)
        if expectedWeak != after['weakReferences']:
            raise ValueError('actual weak target or index changed')
        numWeak += len(expectedWeak)
        if len(before['sections']) != len(after['sections']):
            raise ValueError('actual section count changed')
        for first, second in zip(before['sections'], after['sections']):
            for key in ('index', 'name', 'characteristics', 'comdat', 'numRelocations'):
                if first[key] != second[key]:
                    raise ValueError('actual section/COMDAT identity changed')
            numComdat += int(first['comdat'] is not None)
            for left, right in zip(first['relocations'], second['relocations']):
                expected = dict(left)
                expected['symbolName'] = policy['rename'].get(left['symbolName'], left['symbolName'])
                if expected != right:
                    raise ValueError('actual relocation changed beyond mapped name')
    if numWeak == 0 or numComdat == 0:
        raise ValueError('actual compiled fixture did not exercise weak and COMDAT records')
    identity = json.loads(arguments.link_identity.read_text(encoding='utf-8'))
    if Path(identity['library']).resolve() != arguments.archive.resolve():
        raise ValueError('CMake imported a different archive')
    linkMap = arguments.link_map.read_text(encoding='utf-8', errors='strict')
    linked = {match.group(1) for match in re.finditer(r'^\s+[0-9A-Fa-f]{4}:[0-9A-Fa-f]+\s+(\S+)\s+[0-9A-Fa-f]+', linkMap, re.MULTILINE)}
    paired = [name for name, mapped in policy['rename'].items() if name in linked and mapped in linked and 'std@@' in name]
    privateTemplates = [name for name in linked if name.startswith('MapWeaverOperationPrivate_') and 'std@@' in name]
    if not privateTemplates or not paired or 'OperationFixtureCreate' not in linked:
        raise ValueError('link map does not contain both host and private template instances')
    print(json.dumps({'actualWeakReferences': numWeak, 'actualComdatSections': numComdat,
                      'linkedPrivateTemplateSymbols': len(privateTemplates), 'linkedHostPrivatePairs': len(paired),
                      'qualification': 'NotQualified', 'runtimeTestsRequired': True}))


def Main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source-root', 'original', 'archive', 'receipt', 'mapping', 'link-identity', 'link-map'):
        parser.add_argument('--' + name, type=Path, required=True)
    arguments = parser.parse_args()
    try:
        Check(arguments)
        return 0
    except (OSError, ValueError, KeyError) as error:
        parser.exit(2, 'NativeFixtureLink: ' + str(error) + '\n')


if __name__ == '__main__':
    raise SystemExit(Main())
