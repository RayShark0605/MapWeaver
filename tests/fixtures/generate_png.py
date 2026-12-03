"""只用标准库独立生成受控 PNG 字节，不调用产品解码器或 libpng。"""

import argparse
import pathlib
import struct
import sys
import zlib


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def png(width, height, pixels, *, color_type=6, depth=8, interlaced=False, before=(), after=()):
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color_type]
    sample_bytes = channels * (2 if depth == 16 else 1)
    passes = [(0, 0, 1, 1)] if not interlaced else [
        (0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4),
        (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2),
    ]
    rows = bytearray()
    for start_x, start_y, step_x, step_y in passes:
        if start_x >= width:
            continue
        for y in range(start_y, height, step_y):
            rows.append(0)
            if depth < 8:
                values = [pixels[y * width + x] for x in range(start_x, width, step_x)]
                packed = bytearray((len(values) * depth + 7) // 8)
                for index, value in enumerate(values):
                    packed[index * depth // 8] |= value << (8 - depth - index * depth % 8)
                rows.extend(packed)
                continue
            for x in range(start_x, width, step_x):
                offset = (y * width + x) * sample_bytes
                rows.extend(pixels[offset:offset + sample_bytes])
    header = struct.pack(">IIBBBBB", width, height, depth, color_type, 0, 0, int(interlaced))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
            + b"".join(chunk(kind, data) for kind, data in before)
            + chunk(b"IDAT", zlib.compress(rows))
            + b"".join(chunk(kind, data) for kind, data in after) + chunk(b"IEND", b""))


def generate(output):
    output.mkdir(parents=True, exist_ok=True)
    rgba = bytes([255, 0, 0, 128, 0, 255, 0, 255, 10, 20, 30, 0,
                  0, 0, 255, 255, 255, 255, 255, 255, 0, 0, 0, 255])
    rgb = bytes([1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18])
    cases = {
        "rgba": png(3, 2, rgba),
        "adam7": png(3, 2, rgba, interlaced=True),
        "rgb": png(3, 2, rgb, color_type=2),
        "trns": png(3, 2, rgb, color_type=2, before=[(b"tRNS", struct.pack(">HHH", 4, 5, 6))]),
        "srgb": png(3, 2, rgba, before=[(b"gAMA", struct.pack(">I", 45455)),
            (b"cHRM", struct.pack(">8I", 31270, 32900, 64000, 33000, 30000, 60000, 15000, 6000)), (b"sRGB", b"\x00")]),
        "cicp": png(3, 2, rgba, before=[(b"cICP", bytes([1, 13, 0, 1])), (b"sRGB", b"\x00")]),
        "unsupported_cicp": png(3, 2, rgba, before=[(b"cICP", bytes([9, 16, 0, 1])), (b"sRGB", b"\x00")]),
        "icc": png(3, 2, rgba, before=[(b"iCCP", b"fixture\x00\x00" + zlib.compress(bytes(132)))]),
        "gamma": png(3, 2, rgba, before=[(b"gAMA", struct.pack(">I", 100000))]),
        "gray": png(3, 2, bytes(6), color_type=0),
        "palette": png(3, 2, bytes(6), color_type=3, before=[(b"PLTE", bytes([255, 0, 0]))]),
        "sixteen": png(3, 2, b"".join(struct.pack(">HHHH", 32768 + (x & 1), 16384, 65535, 32768) for y in range(2) for x in range(3)), depth=16),
        "apng": png(3, 2, rgba, before=[(b"acTL", struct.pack(">II", 2, 0))]),
        "late_color": png(3, 2, rgba, after=[(b"sRGB", b"\x00")]),
        "duplicate_color": png(3, 2, rgba, before=[(b"sRGB", b"\x00"), (b"sRGB", b"\x00")]),
        "unknown_ancillary": png(3, 2, rgba, before=[(b"vpAg", bytes([1, 2, 3]))]),
    }
    cases.update(apng_samples())
    cases.update(icc_samples(3, 2))
    for depth in (1, 2, 4):
        cases[f"gray{depth}"] = png(3, 2, bytes([0, 1, (1 << depth) - 1, 1, 0, (1 << depth) - 1]), color_type=0, depth=depth)
        cases[f"palette{depth}"] = png(3, 2, bytes([0, 1, 0, 1, 1, 0]), color_type=3, depth=depth,
                                       before=[(b"PLTE", bytes([255, 0, 0, 10, 20, 30])), (b"tRNS", bytes([128, 0]))])
    cases["gray_alpha"] = png(3, 2, bytes([10, 0, 20, 128, 30, 255, 40, 0, 50, 64, 60, 255]), color_type=4)
    cases["palette_adam7"] = png(3, 2, bytes([0, 1, 0, 1, 1, 0]), color_type=3, depth=2, interlaced=True,
                                  before=[(b"PLTE", bytes([255, 0, 0, 10, 20, 30])), (b"tRNS", bytes([128, 0]))])
    cases["truncated"] = cases["rgba"][:-7]
    bad_crc = bytearray(cases["rgba"])
    bad_crc[-1] ^= 1
    cases["bad_crc"] = bad_crc
    for name, data in cases.items():
        (output / f"{name}.png").write_bytes(data)


def icc_samples(width, height):
    # 只用标准库生成 PNG 与自有 ICC 原始数据；无需 Pillow、色彩引擎或系统显示器配置。
    from icc.generate_samples import primary_profile
    rgb = bytes(primary_profile())
    gray = bytes(primary_profile(gray=True))
    def iccp(data, name=b"Synthetic chart", trailing=b""):
        return b"iCCP", name + b"\0\0" + zlib.compress(data) + trailing
    def paint(before, samples=None, **kwargs):
        return png(width, height, bytes((255, 0, 0, 128)) * width * height if samples is None else samples, before=before, **kwargs)
    grayscale = b"".join(struct.pack(">HH", 32768 + (x & 1), 65535) for y in range(height) for x in range(width))
    rgb16 = struct.pack(">HHH", 65535, 0, 0) * width * height
    index = bytes(x & 1 for y in range(height) for x in range(width))
    values = {
        "png-red": paint([iccp(rgb), (b"gAMA", struct.pack(">I", 100000))]),
        "png-green": paint([iccp(rgb)], bytes((0, 255, 0, 255)) * width * height),
        "png-gray-16": paint([iccp(gray)], grayscale, color_type=4, depth=16, interlaced=True),
        "png-rgb-16": paint([iccp(rgb)], rgb16, color_type=2, depth=16),
        "png-priority": paint([iccp(rgb), (b"sRGB", b"\0"), (b"cICP", bytes((1, 13, 0, 1)))]),
        "png-bad-primary": paint([iccp(bytes(132)), (b"sRGB", b"\0")]),
        "png-wrong-model": paint([iccp(gray)]),
        "png-trailing-profile": paint([iccp(rgb, trailing=b"trailing")]),
        "png-two-profiles": paint([iccp(rgb), iccp(rgb)]),
        "png-primary-icc-srgb": paint([iccp(rgb), (b"sRGB", b"\0")]),
        "png-hdr-priority": paint([iccp(rgb), (b"cICP", bytes((9, 16, 0, 1)))]),
        "png-index-icc": paint([iccp(rgb), (b"PLTE", bytes((255, 0, 0, 0, 255, 0))), (b"tRNS", bytes((128, 255)))], index, color_type=3, depth=1),
    }
    # 标准默认 IDAT 不属于后续动画帧；色彩块与 IDAT 在静态预览中仍须保持对应关系。
    after = [(b"fcTL", struct.pack(">IIIIIHHBB", 0, 1, 1, 1, 0, 1, 1, 0, 0)), (b"fdAT", struct.pack(">I", 1) + zlib.compress(bytes((0, 0, 0, 255, 255))))]
    values["png-preview"] = paint([iccp(rgb), (b"acTL", struct.pack(">II", 1, 0))], after=after)
    return values


def apng_samples():
    """按 PNG 第三版 11.3.6 构造 IDAT 默认图与动画结构；不依赖产品或 libpng。"""
    poster = bytes((22, 88, 194, 128)) * 6
    first = bytes((203, 39, 62, 255)) * 6
    overlay = bytes((0, 49, 170, 51, 255))

    def control(frames, plays=0):
        return b"acTL", struct.pack(">II", frames, plays)

    def frame(sequence, width=1, height=1, x=1, y=1, disposal=0, blend=0):
        return b"fcTL", struct.pack(">IIIIIHHBB", sequence, width, height, x, y, 4, 0, disposal, blend)

    def data(sequence, payload):
        return b"fdAT", struct.pack(">I", sequence) + payload

    compressed = zlib.compress(overlay)
    split = [data(1, compressed[:1]), (b"vpAg", b"ok"), data(2, compressed[1:])]
    start = frame(0, 3, 2, 0, 0)
    included = png(3, 2, first, before=[control(2), start], after=[frame(1), data(2, compressed)])
    separate = png(3, 2, poster, before=[control(1)], after=[frame(0), *split])
    # 合法 DEFLATE 存储块：很多空的非最终块与一个存储真实扫描线的最终块。
    # 压缩帧大于测试的内存额度，但预览不应在内存中复制整条 fdAT。
    large = b"\x78\x01" + b"\x00\x00\x00\xff\xff" * 30000 + b"\x01" + struct.pack("<HH", len(overlay), 65535 - len(overlay)) + overlay + struct.pack(">I", zlib.adler32(overlay))
    assert zlib.decompress(large) == overlay
    cases = {"apng_included": included, "apng_control_after_frame": png(3, 2, first, before=[start, control(2)], after=[frame(1), data(2, compressed)]), "apng_poster": separate,
             "apng_large": png(3, 2, poster, before=[control(1)], after=[frame(0), data(1, large)])}
    invalid = {
        "frame_count": ([control(2)], [frame(0), *split]),
        "zero_frames": ([control(0)], [frame(0), *split]),
        "duplicate_control": ([control(1), control(1)], [frame(0), *split]),
        "late_control": ([], [control(1), frame(0), *split]),
        "missing_control": ([], [frame(0), *split]),
        "invalid_fc_length": ([control(1)], [(b"fcTL", b"\x00" * 25), *split]),
        "gap": ([control(1)], [frame(0), data(2, compressed)]),
        "duplicate_seq": ([control(1)], [frame(0), data(0, compressed)]),
        "orphan_data": ([control(1)], [data(0, compressed)]),
        "default_extra_data": ([control(1), start], [data(1, compressed)]),
        "missing_frame_data": ([control(2)], [frame(0), frame(1), data(2, compressed)]),
        "empty_frame_data": ([control(1)], [frame(0), data(1, b"")]),
        "invalid_zlib_header": ([control(1)], [frame(0), data(1, b"not-a-zlib-stream")]),
        "outside_canvas": ([control(1)], [frame(0, 3, 1, 1, 0), *split]),
        "huge_offset": ([control(1)], [frame(0, 1, 1, 0xffffffff, 0), *split]),
        "zero_width": ([control(1)], [frame(0, 0, 1), *split]),
        "bad_default_extent": ([control(1), frame(0, 2, 2, 0, 0)], []),
        "bad_blend": ([control(1)], [frame(0, blend=2), *split]),
        "bad_disposal": ([control(1)], [frame(0, disposal=3), *split]),
        "extra_idat": ([control(1)], [frame(0), *split, (b"IDAT", b"")]),
    }
    for name, (before, after) in invalid.items():
        cases["apng_bad_" + name] = png(3, 2, poster, before=before, after=after)
    for kind in (b"acTL", b"fcTL", b"fdAT", b"IDAT"):
        damaged = bytearray(separate)
        start = damaged.index(kind)
        length = struct.unpack(">I", damaged[start - 4:start])[0]
        damaged[start + 4 + length] ^= 1
        cases["apng_bad_crc_" + kind.decode()] = damaged
    return cases


if __name__ == "__main__":
    # 生成物只落入 --output；导入 ICC 样本定义时也不向源码树写字节码。
    sys.dont_write_bytecode = True
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", required=True, type=pathlib.Path)
    generate(parser.parse_args().output)
