"""从固定 Natural Earth 陆地 ZIP 派生无属性预览坐标；仅离线维护时运行。"""
import hashlib
import json
import math
import pathlib
import struct
import sys
import zipfile

EXPECTED_SHA256 = "1926c621afd6ac67c3f36639bb1236134a48d82226dc675d3e3df53d02d2a3de"


def main():
    archive_bytes = pathlib.Path(sys.argv[1]).read_bytes()
    if hashlib.sha256(archive_bytes).hexdigest() != EXPECTED_SHA256:
        raise ValueError("Source ZIP does not match the fixed Natural Earth asset")
    with zipfile.ZipFile(sys.argv[1]) as archive:
        if archive.read("ne_110m_land.VERSION.txt").decode().strip() != "4.1.0":
            raise ValueError("Unexpected source layer version")
        data = archive.read("ne_110m_land.shp")
    # 此固定数据为 Polygon(5)，不实现通用Shapefile读取器，不读取DBF属性。
    if struct.unpack_from(">i", data, 0)[0] != 9994 or struct.unpack_from("<i", data, 32)[0] != 5:
        raise ValueError("Unexpected source geometry")
    rings = []
    offset = 100
    while offset < len(data):
        num_bytes = struct.unpack_from(">i", data, offset + 4)[0] * 2
        record = data[offset + 8:offset + 8 + num_bytes]
        if struct.unpack_from("<i", record)[0] != 5:
            raise ValueError("Unexpected polygon record")
        num_parts, num_points = struct.unpack_from("<ii", record, 36)
        parts = list(struct.unpack_from("<" + "i" * num_parts, record, 44)) + [num_points]
        points = [struct.unpack_from("<dd", record, 44 + 4 * num_parts + 16 * index) for index in range(num_points)]
        if not all(math.isfinite(x) and math.isfinite(y) and abs(x) <= 180.001 and abs(y) <= 90.001 for x, y in points):
            raise ValueError("Invalid source coordinates")
        for start, end in zip(parts, parts[1:]):
            rings.append([[round(x, 3), round(y, 3)] for x, y in points[start:end]])
        offset += 8 + num_bytes
    output = (json.dumps({"schemaVersion": 1, "rings": rings}, separators=(",", ":")) + "\n").encode()
    pathlib.Path(sys.argv[2]).write_bytes(output)
    print("derived_sha256=" + hashlib.sha256(output).hexdigest())
    print("rings=" + str(len(rings)) + " points=" + str(sum(map(len, rings))))


if __name__ == "__main__":
    main()
