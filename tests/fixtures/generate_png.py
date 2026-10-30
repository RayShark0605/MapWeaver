"""只用标准库独立生成受控 PNG 字节，不调用产品解码器或 libpng。"""

import argparse
import pathlib
import struct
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
        "sixteen": png(3, 2, bytes(48), depth=16),
        "apng": png(3, 2, rgba, before=[(b"acTL", struct.pack(">II", 2, 0))]),
        "late_color": png(3, 2, rgba, after=[(b"sRGB", b"\x00")]),
        "duplicate_color": png(3, 2, rgba, before=[(b"sRGB", b"\x00"), (b"sRGB", b"\x00")]),
        "unknown_ancillary": png(3, 2, rgba, before=[(b"vpAg", bytes([1, 2, 3]))]),
    }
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


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", required=True, type=pathlib.Path)
    generate(parser.parse_args().output)
