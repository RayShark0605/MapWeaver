"""只核对固定根context对象的导入差分；剩余导入不因此获CRT/资源准入。"""

import hashlib
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'dependencies/operation'))
from ArchiveInventory import InspectArchive


MEMBERS = (r'src\CMakeFiles\proj.dir\ctx.cpp.obj', r'src\CMakeFiles\proj.dir\internal.cpp.obj')
PRIVATE_IMPORTS = {'MapWeaverOperationCheckStop', 'MapWeaverOperationWriteErrno'}


def Check(baseline, adapted):
    digests = [hashlib.sha256(path.read_bytes()).hexdigest() for path in (baseline, adapted)]
    records = [InspectArchive(path, digest) for path, digest in zip((baseline, adapted), digests)]
    objects = {}
    for member in MEMBERS:
        selected = [[obj for obj in record['objects'] if obj['memberName'] == member] for record in records]
        if any(len(values) != 1 for values in selected):
            raise ValueError('missing or ambiguous complete context member: ' + member)
        original, derived = (values[0] for values in selected)
        originalImports = set(original['undefinedExternals'])
        derivedImports = set(derived['undefinedExternals'])
        if '__imp__errno' not in originalImports or '__imp__errno' in derivedImports:
            raise ValueError('context CRT error-state import was not removed: ' + member)
        added = derivedImports - originalImports
        removed = originalImports - derivedImports
        if added != PRIVATE_IMPORTS or removed != {'__imp__errno'}:
            raise ValueError('unexpected context import difference: ' + member)
        if original['startupReferences'] != derived['startupReferences'] or original['lifetimeSections'] != derived['lifetimeSections']:
            raise ValueError('context startup/lifetime state changed: ' + member)
        objects[member] = {'added': sorted(added), 'removed': sorted(removed), 'remainingImports': sorted(derivedImports - PRIVATE_IMPORTS)}
    return {'kind': 'operation-context-import-observation', 'qualification': 'NotQualified', 'completeDirectory': False,
            'baselineSha256': digests[0], 'adaptedSha256': digests[1], 'objects': objects, 'remainingImportsQualified': False}


if __name__ == '__main__':
    try:
        if len(sys.argv) != 3:
            raise ValueError('two explicit context observation archives are required')
        print(json.dumps(Check(Path(sys.argv[1]), Path(sys.argv[2])), sort_keys=True))
    except (OSError, ValueError) as error:
        print(str(error), file=sys.stderr)
        raise SystemExit(3)
