"""产生协议验收所需的 ClassicTIFF，不使用 GDAL 作编码或预言；共享独立候选的 tag/压缩/IFD 构造。"""
from functools import lru_cache
import importlib.util
from pathlib import Path
import struct

_probe_source = Path(__file__).resolve().parents[2] / "dependencies/gtiff/MakeProbeInputs.py"
_module = importlib.util.spec_from_file_location("mapweaver_gtiff_fixture_helpers", _probe_source)
_probe = importlib.util.module_from_spec(_module)
_module.loader.exec_module(_probe)
tag, compress, make_tiff = _probe.tag, _probe.compress, _probe.make_tiff

WIDTH, HEIGHT = 32, 24
AREA = (42, 113, 168)
POINT = (106, 63, 187)
FIRST = (186, 72, 101)
SECOND = (26, 184, 65)
PALETTE = ((36, 94, 159), (192, 93, 41), (68, 165, 93), (155, 66, 145))


def geotags(x, y, *, raster_type=1, epsg=3857, scale_x=1.0, scale_y=1.0):
    # TIFF 写入点样本中心或面积左上外边界。地图和 C++ 真值始终使用外边界，不能二次偏移。
    centre = 0.5 if raster_type == 2 else 0.0
    return [tag(34735, 3, 1, 1, 0, 3, 1024, 0, 1, 1, 1025, 0, 1, raster_type, 3072, 0, 1, epsg),
            tag(33550, 12, scale_x, scale_y, 0), tag(33922, 12, 0, 0, 0, x + centre * scale_x, y - centre * scale_y, 0)]


def colors(x, y):
    # 三个通道的步幅不同，用全幅比较检验 ArcGIS 导出的真实合成位置，不只比两边颜色。
    return bytes((35 + (7 * x + 2 * y) % 134, 50 + (5 * x + 11 * y) % 150, 74 + (9 * x + y) % 110))


def tiled_or_stripped(width, height, pixel, *, bits=8, bands=3, photo=2, extra=(), method=1, tiled=False):
    tags = [tag(256, 4, width), tag(257, 4, height), tag(258, 3, *([bits] * bands)), tag(259, 3, method), tag(262, 3, photo),
            tag(277, 3, bands), tag(284, 3, 1), *extra]
    block_w = 16 if tiled else width
    block_h = 16 if tiled else height
    tags += [tag(322, 4, block_w), tag(323, 4, block_h)] if tiled else [tag(278, 4, block_h)]
    blocks = []
    for first_y in range(0, height, block_h):
        for first_x in range(0, width, block_w):
            sequence = b"".join(pixel(first_x + column, first_y + row) if (first_x + column < width and first_y + row < height) else bytes(bands * (bits // 8))
                                for row in range(block_h) for column in range(block_w))
            blocks.append(compress(sequence, method))
    return make_tiff(tags, blocks, tiled)


def two_pages():
    # 两个正常主 IFD，共享同一套常量标签，唯独第二页的像素引用指向自己的绿色条带。
    base = bytearray(tiled_or_stripped(WIDTH, HEIGHT, lambda x, y: bytes(FIRST), extra=[tag(254, 4, 0), *geotags(0, 24, raster_type=2)]))
    ifd = struct.unpack_from("<I", base, 4)[0]
    count = struct.unpack_from("<H", base, ifd)[0]
    entries = bytearray(base[ifd + 2:ifd + 2 + count*12])
    pointer = ifd + 2 + count*12
    base.extend(bytes(-len(base) % 8))
    next_ifd = len(base)
    pixels = (next_ifd + 2 + len(entries) + 4 + 7) & ~7
    for offset in range(0, len(entries), 12):
        key = struct.unpack_from("<H", entries, offset)[0]
        if key == 273:
            struct.pack_into("<I", entries, offset + 8, pixels)
        elif key == 254:
            struct.pack_into("<I", entries, offset + 8, 2)
    struct.pack_into("<I", base, pointer, next_ifd)
    base.extend(struct.pack("<H", count) + entries + bytes(4))
    base.extend(bytes(pixels - len(base)))
    base.extend(bytes(SECOND) * (WIDTH * HEIGHT))
    return bytes(base)


def independent_mask():
    # 和原生 GTiff 候选相同的 mask IFD 结构：独立 1-bit strip，不以主带的 NoData 伪造 mask。
    def gray(x, y):
        return bytes((0 if x < 8 else 199 if x < 16 else 101 if x < 24 else 211,))
    base = bytearray(tiled_or_stripped(WIDTH, HEIGHT, gray, bands=1, photo=1, extra=[(42113, 2, 4, b"101\0")]))
    base.extend(bytes(-len(base) % 8))
    pixels = len(base)
    mask = b"\xff\x00\xff\x00" * HEIGHT
    base.extend(mask)
    base.extend(bytes(-len(base) % 8))
    ifd = len(base)
    mask_tags = [tag(254, 4, 4), tag(256, 4, WIDTH), tag(257, 4, HEIGHT), tag(258, 3, 1), tag(259, 3, 1),
                 tag(262, 3, 4), tag(273, 4, pixels), tag(277, 3, 1), tag(278, 4, HEIGHT), tag(279, 4, len(mask)), tag(284, 3, 1)]
    primary = struct.unpack_from("<I", base, 4)[0]
    struct.pack_into("<I", base, primary + 2 + 12*struct.unpack_from("<H", base, primary)[0], ifd)
    base.extend(struct.pack("<H", len(mask_tags)))
    for key, kind, count, val in sorted(mask_tags):
        base.extend(struct.pack("<HHI", key, kind, count) + val.ljust(4, b"\0"))
    base.extend(bytes(4))
    return bytes(base)


@lru_cache(maxsize=24)
def sample(name):
    if name == "multi":
        return two_pages()
    if name == "mask":
        return independent_mask()
    if name == "associated":
        encoded = (bytes((0, 0, 0, 255)), bytes((128, 0, 128, 128)), bytes((0, 64, 0, 64)), bytes((0, 0, 0, 0)))
        return tiled_or_stripped(WIDTH, HEIGHT, lambda x, y: encoded[x // 8], bands=4, extra=[tag(338, 3, 1)])
    if name in ("plain", "area", "point", "near", "over", "east-half", "west-half", "wrong-crs"):
        dx = {"near": .0005, "over": .0011, "east-half": .5, "west-half": -.5}.get(name, 0)
        point = name in ("point", "near", "east-half", "west-half")
        tags = [] if name == "plain" else geotags(dx, HEIGHT, raster_type=2 if point else 1, epsg=32650 if name == "wrong-crs" else 3857)
        return tiled_or_stripped(WIDTH, HEIGHT, lambda x, y: bytes(POINT if name == "point" else AREA), extra=tags,
                                 method=8 if name == "area" else 1)
    if name == "palette":
        table = tuple(PALETTE[i % 4][channel] * 257 for channel in range(3) for i in range(256))
        tags = [tag(320, 3, *table), *geotags(0, HEIGHT, raster_type=2)]
        return tiled_or_stripped(WIDTH, HEIGHT, lambda x, y: bytes(((x // 8 + y // 8) % 4,)), bits=8, bands=1, photo=3, method=32773, tiled=True, extra=tags)
    if name == "gray16":
        return tiled_or_stripped(WIDTH, HEIGHT, lambda x, y: struct.pack("<H", 251 + (1477*x + 1973*y) % 65000),
                                 bits=16, bands=1, photo=1, method=5)
    if name in ("export-match", "export-wrong", "export-none", "export-lz77"):
        # 请求32x24、范围[0,0,32,24]；服务真实返回34x24、范围[-1,0,33,24]。地理声明只能与后一幅对照。
        return tiled_or_stripped(34, HEIGHT, lambda x, y: bytes((251, 0, 217)) if x in (0, 33) else colors(x-1, y),
                                 extra=geotags(0 if name == "export-wrong" else -1, HEIGHT, raster_type=2), method=1 if name == "export-none" else 8)
    if name in ("export-jpeg0", "export-jpeg100"):
        # 同一幅已知 JPEG 原图，按服务质量档使用真实 8-bit JPEG 编码，不把数值 0/100 当像元颜色。
        suffix = "0" if name == "export-jpeg0" else "100"
        blocks = [(Path(__file__).with_name("jpeg") / f"arcgis-quality-{suffix}.jpg").read_bytes()]
        tags = [tag(256, 4, 64), tag(257, 4, 32), tag(258, 3, 8, 8, 8), tag(259, 3, 7), tag(262, 3, 6),
                tag(277, 3, 3), tag(278, 4, 32), tag(284, 3, 1), tag(530, 3, 1, 1), *geotags(0, HEIGHT, scale_x=.5, scale_y=.75)]
        return make_tiff(tags, blocks, False)
    raise ValueError("Unknown fixture name")


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, required=True)
    output = parser.parse_args().output
    output.mkdir(exist_ok=True, parents=True)
    for entry in ("plain", "area", "point", "near", "over", "east-half", "west-half", "wrong-crs", "multi", "associated", "mask", "palette", "gray16", "export-match", "export-wrong", "export-none", "export-lz77", "export-jpeg0", "export-jpeg100"):
        (output / (entry + ".tif")).write_bytes(sample(entry))
