"""检查具名C++17错误状态夹具仅使用POD接缝；不签发整个CRT/PROJ准入。"""

import hashlib
import json
from pathlib import Path, PureWindowsPath
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'dependencies/operation'))
from ArchiveInventory import InspectArchive


ALLOWED = {'MapWeaverOperationReadErrno', 'MapWeaverOperationWriteErrno', 'MapWeaverOperationCheckStop',
           'MapWeaverOperationFail', 'OperationErrorStateFixturePause'}


def Check(archive):
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    record = InspectArchive(archive, digest)
    objects = record['objects']
    if len(objects) != 1 or PureWindowsPath(objects[0]['memberName']).name != 'ErrorStateFixture.cpp.obj':
        raise ValueError('unexpected error-state object set')
    obj = objects[0]
    if obj['startupReferences'] or obj['lifetimeSections']:
        raise ValueError('unexpected error-state startup/lifetime state')
    if set(obj['externalDefinitions']) != {'OperationErrorStateFixtureRun'}:
        raise ValueError('unexpected error-state exported surface')
    imports = set(obj['undefinedExternals'])
    if imports - ALLOWED:
        raise ValueError('unclassified error-state import: ' + ', '.join(sorted(imports - ALLOWED)))
    return {'kind': 'operation-error-state-import-observation', 'qualification': 'NotQualified', 'completeDirectory': False,
            'sourceSha256': digest, 'imports': sorted(imports), 'numObjects': 1}


if __name__ == '__main__':
    try:
        if len(sys.argv) != 2:
            raise ValueError('one explicit error-state archive is required')
        print(json.dumps(Check(Path(sys.argv[1])), sort_keys=True))
    except (OSError, ValueError) as error:
        print(str(error), file=sys.stderr)
        raise SystemExit(3)
