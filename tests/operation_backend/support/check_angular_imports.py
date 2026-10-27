"""只观察固定DMS对象的直接CRT导入变化；不是完整前缀/CRT资源准入。"""

import hashlib
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'dependencies/operation'))
from ArchiveInventory import InspectArchive


MEMBER = r'src\CMakeFiles\proj.dir\dmstor.cpp.obj'


def Check(baseline, adapted):
    digests = [hashlib.sha256(path.read_bytes()).hexdigest() for path in (baseline, adapted)]
    records = [InspectArchive(path, digest) for path, digest in zip((baseline, adapted), digests)]
    selected = [[value for value in record['objects'] if value['memberName'] == MEMBER] for record in records]
    if any(len(values) != 1 for values in selected):
        raise ValueError('missing or ambiguous complete angular member')
    original, derived = (values[0] for values in selected)
    originalImports = set(original['undefinedExternals'])
    derivedImports = set(derived['undefinedExternals'])
    added = derivedImports - originalImports
    removed = originalImports - derivedImports
    if added or removed != {'__imp_strtod'}:
        raise ValueError('unexpected angular import difference')
    if original['startupReferences'] != derived['startupReferences'] or original['lifetimeSections'] != derived['lifetimeSections']:
        raise ValueError('angular startup/lifetime state changed')
    return {'kind': 'operation-angular-import-observation', 'qualification': 'NotQualified', 'completeDirectory': False,
            'baselineSha256': digests[0], 'adaptedSha256': digests[1],
            'objects': {MEMBER: {'added': sorted(added), 'removed': sorted(removed), 'remainingImports': sorted(derivedImports)}},
            'remainingImportsQualified': False}


if __name__ == '__main__':
    try:
        if len(sys.argv) != 3:
            raise ValueError('two explicit angular observation archives are required')
        print(json.dumps(Check(Path(sys.argv[1]), Path(sys.argv[2])), sort_keys=True))
    except (OSError, ValueError) as error:
        print(str(error), file=sys.stderr)
        raise SystemExit(3)
