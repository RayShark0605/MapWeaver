"""从自制 JPEG 与已有合成 ICC 真值构造分段 APP2；生成与运行均不需要 Pillow 或颜色引擎。"""
from pathlib import Path
import argparse
import struct


def profile_from_webp(path):
    # 仅读回固定样本中显式的 ICC 字节；不解码 WebP，也不把其他编码的颜色输出当成期望值。
    data = path.read_bytes()
    assert data[:4] == b"RIFF" and data[8:12] == b"WEBP"
    position = 12
    while position + 8 <= len(data):
        size = int.from_bytes(data[position+4:position+8], "little")
        chunk = data[position+8:position+8+size]
        if data[position:position+4] == b"ICCP":
            assert chunk[36:40] == b"acsp" and len(chunk) == int.from_bytes(chunk[:4], "big")
            return chunk
        position += 8 + size + size % 2
    raise ValueError("Fixture has no embedded profile")


def marker(code, body):
    return bytes((0xff, code)) + struct.pack(">H", len(body) + 2) + body


def icc(number, count, payload):
    return marker(0xe2, b"ICC_PROFILE\0" + bytes((number, count)) + payload)


def after_soi(jpeg, *pieces):
    assert jpeg[:2] == b"\xff\xd8" and jpeg[-2:] == b"\xff\xd9"
    return jpeg[:2] + b"".join(pieces) + jpeg[2:]


def with_test_tag(profile):
    # 真实 >64 KiB ICC：插入一个自制的二进制私有 tag（不改变颜色矩阵/TRC），而非在配置尾随垃圾。
    count = int.from_bytes(profile[128:132], "big")
    table_end = 132 + 12 * count
    table = bytearray()
    for i in range(count):
        tag, offset, size = struct.unpack_from(">4sII", profile, 132 + 12*i)
        table += struct.pack(">4sII", tag, offset + 12, size)
    payload = b"data" + bytes(4) + struct.pack(">I", 1) + bytes((i % 251 for i in range(65536)))
    table += struct.pack(">4sII", b"mwTt", len(profile) + 12, len(payload))
    result = bytearray(profile[:128]) + struct.pack(">I", count + 1) + table + profile[table_end:] + payload
    result[:4] = struct.pack(">I", len(result))
    return bytes(result)


def exif_uncalibrated():
    # 自制最小 TIFF：IFD0 指向 ExifIFD，ColorSpace=FFFF（未指定设备颜色），不代替 ICC。
    directory = struct.pack("<HHHIII", 1, 0x8769, 4, 1, 26, 0)
    assert len(directory) == 18
    color = struct.pack("<HHHI", 1, 0xa001, 3, 1) + b"\xff\xff\0\0" + bytes(4)
    return marker(0xe1, b"Exif\0\0" + b"II\x2a\0" + struct.pack("<I", 8) + directory + color)


def generate(dest):
    here = Path(__file__).parent
    rgb = profile_from_webp(here / "icc/samples/red-p3.webp")
    gray = profile_from_webp(here / "icc/samples/gray-in-rgb.webp")
    photo = (here / "jpeg/icc-rgb-source.jpg").read_bytes()
    progressive = (here / "jpeg/chart-progressive.jpg").read_bytes()
    orientation = (here / "jpeg/orientation-only.jpg").read_bytes()
    mono = (here / "jpeg/gray.jpg").read_bytes()
    cmyk = (here / "jpeg/unsupported-cmyk.jpg").read_bytes()
    third = len(rgb) // 3
    chunks = [icc(1, 3, rgb[:third]), icc(2, 3, rgb[third:2*third]), icc(3, 3, rgb[2*third:])]
    large = with_test_tag(rgb)
    assert len(large) > 65519
    # progressive 的两段放在扫描之间和最后 EOI 前；JFIF 起点没有获得第一段并不等于没有 ICC。
    scan = progressive.index(b"\xff\xda", progressive.index(b"\xff\xda") + 2)
    cases = {
        "rgb": after_soi(photo, chunks[2], chunks[0], chunks[1]),
        "one": after_soi(photo, icc(1, 1, rgb)),
        "late": after_soi(photo[:-2] + chunks[0] + b"\xff\xd9", chunks[2], chunks[1]),
        "progressive": after_soi(progressive[:scan] + chunks[0] + progressive[scan:-2] + chunks[1] + b"\xff\xd9", chunks[2]),
        "orientation": after_soi(orientation, *reversed(chunks)),
        "gray": after_soi(mono, icc(2, 2, gray[23:]), icc(1, 2, gray[:23])),
        "gray-uncalibrated": after_soi(mono, exif_uncalibrated(), icc(1, 1, gray)),
        "gray-unlabeled": after_soi(mono, exif_uncalibrated()),
        "gray-in-rgb": after_soi(photo, icc(1, 1, gray)), "rgb-in-gray": after_soi(mono, icc(1, 1, rgb)),
        "cmyk": after_soi(cmyk, icc(1, 1, rgb)),
        "missing": after_soi(photo, chunks[0], chunks[2]),
        "duplicate": after_soi(photo, chunks[0], chunks[1], chunks[1], chunks[2]),
        "conflicting-count": after_soi(photo, chunks[0], icc(2, 2, rgb[third:])),
        "late-duplicate": after_soi(photo[:-2] + chunks[2] + b"\xff\xd9", *chunks),
        "zero-index": after_soi(photo, icc(0, 1, rgb)), "bad-index": after_soi(photo, icc(4, 3, rgb)),
        "empty": after_soi(photo, icc(1, 1, b"")), "bad-profile": after_soi(photo, icc(1, 1, b"not a profile")),
        "short-marker": after_soi(photo, marker(0xe2, b"ICC_PROFILE\0" + b"\x01")),
        "short-signature": after_soi(photo, marker(0xe2, b"ICC_PROFILE")),
        "max-segment": after_soi(photo, icc(2, 2, large[65519:]), icc(1, 2, large[:65519])),
        "unrelated": after_soi(photo, *(marker(0xe2, b"test-unrelated\0" + bytes(62000)) for _ in range(14))),
    }
    dest.mkdir(parents=True, exist_ok=True)
    for name, content in cases.items():
        (dest / (name + ".jpg")).write_bytes(content)
    (dest / "wide.icc").write_bytes(rgb)
    (dest / "large.icc").write_bytes(large)


if __name__ == "__main__":
    args = argparse.ArgumentParser()
    args.add_argument("--output", type=Path, required=True)
    generate(args.parse_args().output)
