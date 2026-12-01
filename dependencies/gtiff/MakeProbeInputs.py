"""为独立 GDAL 候选生成小型 ClassicTIFF。目录、原始像元和地理预言手工定义，不用被测 GDAL 生成预期结果。"""
import argparse
import itertools
import struct
import zlib
from pathlib import Path


def compress(payload, method):
    if method == 1:
        return payload
    if method == 32773:  # PackBits：各个原样段最多 128 字节。
        return b"".join(bytes([len(part) - 1]) + part for start in range(0, len(payload), 127) if (part := payload[start:start+127]))
    if method == 8:
        return zlib.compress(payload, 6)
    if method == 5:  # TIFF 的高位在前 LZW；定期 clear，限定 9 位字典区间以便独立审阅。
        codes = []
        for start in range(0, len(payload), 150):
            codes.append(256)
            codes.extend(payload[start:start+150])
        codes.append(257)
        bits = "".join(f"{c:09b}" for c in codes)
        bits += "0" * (-len(bits) % 8)
        return bytes(int(bits[i:i+8], 2) for i in range(0, len(bits), 8))
    raise ValueError(method)


def tag(code, data_type, *values):
    kinds = {3: "H", 4: "I", 12: "d"}
    return (code, data_type, len(values), struct.pack("<" + kinds[data_type] * len(values), *values))


def make_tiff(tags, blocks, tiled):
    offset_key, size_key = (324, 325) if tiled else (273, 279)
    tags = sorted([*tags, tag(offset_key, 4, *([0]*len(blocks))), tag(size_key, 4, *(len(b) for b in blocks))])
    tail = (8 + 2 + 12 * len(tags) + 4 + 7) & ~7
    for _, _, _, val in tags:
        if len(val) > 4:
            tail = (tail + len(val) + 7) & ~7
    starts = list(itertools.accumulate([tail] + [len(b) for b in blocks]))[:-1]
    entries = bytearray()
    extras = bytearray()
    directory_end = 8 + 2 + 12 * len(tags) + 4
    extras.extend(bytes(-directory_end % 8))
    for code, field_type, count, val in tags:
        if code == offset_key:
            val = tag(code, 4, *starts)[3]
        if len(val) <= 4:
            field = val.ljust(4, b"\0")
        else:
            position = directory_end + len(extras)
            field = struct.pack("<I", position)
            extras.extend(val)
            extras.extend(bytes(-(directory_end + len(extras)) % 8))
        entries.extend(struct.pack("<HHI", code, field_type, count) + field)
    header = struct.pack("<2sHIH", b"II", 42, 8, len(tags)) + entries + bytes(4) + extras
    assert len(header) == starts[0]
    return bytes(header) + b"".join(blocks)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    destination = args.output.resolve()
    destination.mkdir(parents=True, exist_ok=True)
    manifest = []
    cases = [("strip-rgba-area", 5, 3, 4, "rgba", 1, False, "area"),
             ("tile-rgb-deflate", 19, 17, 3, "rgb", 8, True, "none"),
             ("strip-gray-lzw", 9, 5, 1, "gray", 5, False, "none"),
             ("strip-gray16-deflate", 8, 5, 1, "gray16", 8, False, "none"),
             ("tile-palette-point", 19, 17, 1, "palette", 32773, True, "point"),
             ("strip-rgba-associated", 6, 4, 4, "associated", 1, False, "affine"),
             ("strip-ycbcr-jpeg", 64, 32, 3, "jpeg", 7, False, "none")]
    for name, w, h, bands, kind, method, tiled, georef in cases:
        def pixel(x, y):
            if x >= w or y >= h:
                return bytes([207] * bands)
            palette_index = (x + 5 * y) % 16
            if kind == "gray16":
                return struct.pack("<H", (x * 6179 + y * 9739 + 513) % 65536)
            if kind in ("gray", "palette"):
                return bytes([palette_index if kind == "palette" else (x * 11 + y * 23 + 9) % 256])
            rgb = (51 + (x * 7 + y * 3) % 110, 30 + (x * 9 + y * 4) % 140, 86 + (x * 3 + y * 11) % 144)
            alpha = (0, 128, 255)[(x + y) % 3]
            if kind == "associated":
                rgb = tuple((c * alpha + 127) // 255 for c in rgb)
            return bytes(rgb + ((alpha,) if bands == 4 else ()))
        photometric = {"rgb": 2, "rgba": 2, "associated": 2, "gray": 1, "gray16": 1, "palette": 3, "jpeg": 6}[kind]
        tags = [tag(256, 4, w), tag(257, 4, h), tag(258, 3, *([16 if kind == "gray16" else 8]*bands)), tag(259, 3, method),
                tag(262, 3, photometric), tag(274, 3, 1), tag(277, 3, bands), tag(284, 3, 1)]
        block_width, block_height = (16, 16) if tiled else (w, h if kind == "jpeg" else 2)
        if tiled:
            tags += [tag(322, 4, block_width), tag(323, 4, block_height)]
        else:
            tags.append(tag(278, 4, block_height))
        if bands == 4:
            tags.append(tag(338, 3, 1 if kind == "associated" else 2))
        if kind == "palette":
            mapping = [((i * 3 + 10) % 256, (i * 5 + 17) % 256, (i * 7 + 21) % 256) for i in range(256)]
            tags.append(tag(320, 3, *(mapping[i][channel] * 257 for channel in range(3) for i in range(256))))
        if georef != "none":
            tags.append(tag(34735, 3, 1, 1, 0, 3, 1024, 0, 1, 2, 1025, 0, 1, 2 if georef == "point" else 1, 2048, 0, 1, 4326))
            if georef == "affine":
                tags.append(tag(34264, 12, 0.25, 0.0625, 0, 120, 0.03125, -0.5, 0, 40, 0, 0, 1, 0, 0, 0, 0, 1))
            else:
                tags += [tag(33550, 12, 0.25, 0.5, 0), tag(33922, 12, 0, 0, 0, 120, 40, 0)]
        blocks = []
        if kind == "jpeg":
            chart = Path(__file__).resolve().parents[2] / "tests/fixtures/jpeg/arcgis-quality-0.jpg"
            tags.append(tag(530, 3, 1, 1))
            blocks.append(chart.read_bytes())
        else:
            for top in range(0, h, block_height):
                for left in range(0, w, block_width):
                    rows = block_height if tiled else min(block_height, h - top)
                    buf = b"".join(pixel(left + x, top + y) for y in range(rows) for x in range(block_width))
                    if method == 32773:
                        # 即使存储在同一 tile/strip，PackBits 段也不跨扫描行。
                        stride = block_width * bands
                        blocks.append(b"".join(compress(buf[i:i+stride], method) for i in range(0, len(buf), stride)))
                    else:
                        blocks.append(compress(buf, method))
            (destination / (name + ".raw")).write_bytes(b"".join(pixel(x, y) for y in range(h) for x in range(w)))
        (destination / (name + ".tif")).write_bytes(make_tiff(tags, blocks, tiled))
        manifest.append(f"{name} {w} {h} {bands} {kind} {block_width} {block_height} {georef}")
    (destination / "cases.txt").write_text("\n".join(manifest) + "\n", encoding="ascii")
    def pages(first, extras, primary_subfile_type=None):
        base = bytearray(first)
        first_ifd = struct.unpack_from("<I", base, 4)[0]
        entries = struct.unpack_from("<H", base, first_ifd)[0]
        original = [bytes(base[first_ifd+2+i*12:first_ifd+14+i*12]) for i in range(entries)]
        def append_directory(records):
            base.extend(bytes(-len(base) % 8))
            start = len(base)
            records = sorted(records, key=lambda raw: struct.unpack_from("<H", raw)[0])
            base.extend(struct.pack("<H", len(records)) + b"".join(records) + bytes(4))
            return start, len(base) - 4
        pointer = first_ifd + 2 + entries*12
        if primary_subfile_type is not None:
            start, pointer = append_directory(original + [struct.pack("<HHII", 254, 4, 1, primary_subfile_type)])
            struct.pack_into("<I", base, 4, start)
        for subfile_type in extras:
            start, next_pointer = append_directory(original + [struct.pack("<HHII", 254, 4, 1, subfile_type)])
            struct.pack_into("<I", base, pointer, start)
            pointer = next_pointer
        return bytes(base)
    original = (destination / "strip-rgba-area.tif").read_bytes()
    (destination / "ordinary-multipage.tif").write_bytes(pages(original, [2]))
    (destination / "overview-only-after-main.tif").write_bytes(pages(original, [1]))
    (destination / "thumbnail-first.tif").write_bytes(pages(original, [2], 1))
    cyclic = bytearray(original)
    entries = struct.unpack_from("<H", cyclic, 8)[0]
    struct.pack_into("<I", cyclic, 10+12*entries, 8)
    (destination / "cyclic.tif").write_bytes(cyclic)
    def basic(width, height, bands=1, photometric=1, bits=8):
        return [tag(256, 4, width), tag(257, 4, height), tag(258, 3, *([bits]*bands)), tag(259, 3, 1),
                tag(262, 3, photometric), tag(274, 3, 1), tag(277, 3, bands), tag(278, 4, height), tag(284, 3, 1)]
    def short_image(name, tags, data):
        (destination / (name + ".tif")).write_bytes(make_tiff(tags, [data], False))
    table16 = [((i * 9 + j * 2049) & 0xffff) for j in range(3) for i in range(256)]
    short_image("non-byte-palette", basic(4, 1, photometric=3) + [tag(320, 3, *table16)], bytes([0, 1, 2, 255]))
    ref = Path(__file__).resolve().parents[2] / "tests/fixtures/webp/srgb-icc.webp"
    webp = ref.read_bytes()
    position = 12
    profile = None
    while position < len(webp):
        chunk = webp[position:position+4]
        size = struct.unpack_from("<I", webp, position+4)[0]
        if chunk == b"ICCP":
            profile = webp[position+8:position+8+size]
            break
        position += 8 + size + (size & 1)
    assert profile and profile[36:40] == b"acsp" and profile[16:20] == b"RGB "
    (destination / "original.icc").write_bytes(profile)
    short_image("real-icc", basic(2, 1, 3, 2) + [(34675, 7, len(profile), profile)], bytes([10, 20, 30, 50, 60, 70]))
    short_image("gray-with-nodata", basic(3, 1) + [(42113, 2, 2, b"9\0")], bytes([9, 121, 44]))
    short_image("gcp-only", basic(2, 1) + [tag(33922, 12, 0, 0, 0, 120, 40, 0, 1, 0, 0, 121, 40, 0)], bytes([1,2]))
    orient = [tag(274, 3, 6) if item[0] == 274 else item for item in basic(2,1,3,2)]
    short_image("explicit-orientation", orient, bytes([2,3,4,5,6,7]))
    # 独立 1-bit TIFF mask IFD：不改主页面原始 NoData 或任何样本值。首行 1011、次行 0110。
    masked = bytearray(make_tiff(basic(4,2), [bytes([10,11,12,13,14,15,16,17])], False))
    end_data = len(masked)
    masked.extend(bytes([0xb0,0x60]))
    masked.extend(bytes(-len(masked) % 8))
    second_ifd = len(masked)
    mask_tags = [*basic(4,2,1,4,1), tag(254,4,4), tag(273,4,end_data), tag(279,4,2)]
    struct.pack_into("<I", masked, 10+12*struct.unpack_from("<H", masked, 8)[0], second_ifd)
    masked.extend(struct.pack("<H", len(mask_tags)))
    for code, typ, count, value in sorted(mask_tags):
        assert len(value) <= 4
        masked.extend(struct.pack("<HHI",code,typ,count) + value.ljust(4, b"\0"))
    masked.extend(bytes(4))
    (destination/"independent-mask.tif").write_bytes(masked)
    for bits, samples in ((1,[0,1,1,0,1,0,0,1]),(2,[0,1,3,2]),(4,[0,1,7,8,14,15]),(8,[0,64,173,255]),(16,[0,1,32760,65535])):
        raw = (struct.pack("<"+"H"*len(samples),*samples) if bits == 16 else
               bytes(samples) if bits == 8 else int("".join(f"{s:0{bits}b}" for s in samples),2).to_bytes((len(samples)*bits+7)//8,"big"))
        for photo in ((0, 1, 3) if bits <= 8 else (0, 1)):
            typ = "white" if photo == 0 else ("black" if photo == 1 else "indices")
            tags = basic(len(samples),1,photometric=photo,bits=bits)
            if photo == 3:
                entries = 1 << bits
                tags.append(tag(320,3,*(v for channel in range(3) for v in [((i+1)*(channel+3)*439) % 65536 for i in range(entries)])))
            short_image(f"{typ}-{bits}", tags,raw)
    gray_alpha = struct.pack("<8H", 0,0, 32768,65535, 65535,32768, 1024,1)
    short_image("gray16-alpha", basic(4,1,bands=2,bits=16) + [tag(338,3,2)], gray_alpha)
    # 单个 SubIFD 的透明度，不混同首图之后的普通页面。
    submask = bytearray(make_tiff(basic(4,2) + [tag(330, 4, 0)], [bytes(range(10, 18))], False))
    submask_data = len(submask)
    submask.extend(bytes([0xb0, 0x60]))
    submask.extend(bytes(-len(submask) % 8))
    submask_ifd = len(submask)
    for index in range(struct.unpack_from("<H", submask, 8)[0]):
        entry = 10 + 12 * index
        if struct.unpack_from("<H", submask, entry)[0] == 330:
            struct.pack_into("<I", submask, entry+8, submask_ifd)
    submask_tags = sorted(basic(4,2,1,4,1) + [tag(254,4,4), tag(273,4,submask_data), tag(279,4,2)])
    submask.extend(struct.pack("<H", len(submask_tags)))
    for code, typ, count, value in submask_tags:
        submask.extend(struct.pack("<HHI", code, typ, count) + value.ljust(4,b"\0"))
    submask.extend(bytes(4))
    (destination/"subifd-mask.tif").write_bytes(submask)
    rat_xml = b'<GDALMetadata><Item name="DEFAULT_RASTER_ATTRIBUTE_TABLE" sample="0" role="rat"><GDALRasterAttributeTable><FieldDefn index="0"><Name>value</Name><Type>0</Type><Usage>0</Usage></FieldDefn></GDALRasterAttributeTable></Item></GDALMetadata>\0'
    short_image("raster-attribute-table", basic(2,1) + [(42112,2,len(rat_xml),rat_xml)], bytes([7,23]))
    print(f"{len(manifest)} independently built strip/tile pixel and georeferencing fixtures")


if __name__ == "__main__":
    main()
