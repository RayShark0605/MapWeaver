"""仅检查私有数字对象的当前COFF导入；不签发完整CRT/后端准入。"""

import hashlib
import json
from pathlib import Path, PureWindowsPath
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'dependencies/operation'))
from ArchiveInventory import InspectArchive


NUMERIC_OBJECTS = {'OperationText.cpp.obj', 'OperationNumeric.cpp.obj'}
ALLOWED = {
    'MapWeaverOperationMalloc', 'MapWeaverOperationFree', 'MapWeaverOperationCheckStop', 'MapWeaverOperationFail',
    'memcpy', 'memmove', 'memset', 'strstr', '__std_find_trivial_1', '__imp_fegetround',
    '__GSHandlerCheck', '__security_check_cookie', '__security_cookie', '__ImageBase', '_fltused',
    '?__POW10_SPLIT@std@@3QAY02$$CB_KA', '?__POW10_SPLIT_2@std@@3QAY02$$CB_KA',
    '?_Special_X_table@?$_General_precision_tables_2@N@std@@2QB_KB',
    '?_Ordinary_X_table@?$_General_precision_tables_2@N@std@@2QB_KB', '?_Large_power_data@std@@3QBIB',
}


def Check(archive):
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    record = InspectArchive(archive, digest)
    objects = [obj for obj in record['objects'] if PureWindowsPath(obj['memberName']).name in NUMERIC_OBJECTS]
    definitions = {name for obj in objects for name in obj['externalDefinitions']}
    imports = set()
    for obj in objects:
        if obj['startupReferences'] or obj['lifetimeSections']:
            raise ValueError('unexpected numeric startup/lifetime state')
        imports.update(obj['undefinedExternals'])
    unknown = imports - definitions - ALLOWED
    if unknown:
        raise ValueError('unclassified numeric import: ' + ', '.join(sorted(unknown)))
    if len(objects) != 2 or {PureWindowsPath(obj['memberName']).name for obj in objects} != NUMERIC_OBJECTS:
        raise ValueError('unexpected numeric object set')
    return {'kind': 'operation-numeric-import-observation', 'qualification': 'NotQualified', 'sourceSha256': digest,
            'numNumericObjects': len(objects), 'imports': sorted(imports - definitions)}


if __name__ == '__main__':
    try:
        if len(sys.argv) != 2:
            raise ValueError('one explicit numeric archive is required')
        print(json.dumps(Check(Path(sys.argv[1])), sort_keys=True))
    except (OSError, ValueError) as error:
        print(str(error), file=sys.stderr)
        raise SystemExit(3)
