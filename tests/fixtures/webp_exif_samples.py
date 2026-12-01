"""Handwritten bounded RIFF/TIFF metadata; pixels come from the bundled original WebP artwork, never from MapWeaver."""
import struct
from pathlib import Path


def make_exif(values=(), *, little=True, thumbnail=False, color=None):
    order = "<" if little else ">"
    def word(value):
        return struct.pack(order + "H", value)
    def long_word(value):
        return struct.pack(order + "I", value)
    def short_tag(tag, value):
        return word(tag) + word(3) + long_word(1) + word(value) + b"\0\0"
    entries = [short_tag(274, value) for value in values]
    extension = b""
    if color is not None:
        color_directory = 8 + 2 + 12 * (len(entries) + 1) + 4
        entries.append(word(34665) + word(4) + long_word(1) + long_word(color_directory))
        extension = word(1) + short_tag(40961, color) + long_word(0)
    next_directory = 8 + 2 + 12 * len(entries) + 4 + len(extension) if thumbnail else 0
    if thumbnail:
        extension += word(1) + short_tag(274, 8) + long_word(0)
    return (b"II" if little else b"MM") + word(42) + long_word(8) + word(len(entries)) + b"".join(entries) + long_word(next_directory) + extension


def with_exif(image, exif):
    def chunk(name, body):
        return name + struct.pack("<I", len(body)) + body + (b"\0" if len(body) % 2 else b"")
    assert image[:4] == b"RIFF" and image[8:12] == b"WEBP"
    chunks = bytearray(image[12:])
    if chunks[:4] == b"VP8X":
        chunks[8] |= 8
    else:
        assert chunks[:4] == b"VP8L"
        chunks = bytearray(chunk(b"VP8X", bytes((0x18, 0, 0, 0, 31, 0, 0, 23, 0, 0)))) + chunks
    content = b"WEBP" + chunks + chunk(b"EXIF", exif)
    return b"RIFF" + struct.pack("<I", len(content)) + content


def sample(source_dir: Path, mode: str):
    source = ("animation" if mode == "animation" else "srgb-icc" if mode == "icc" else "lossless") + ".webp"
    metadata = {
        "animation": make_exif((5,), little=False),
        "no-tag": make_exif(thumbnail=True),
        "icc": make_exif((3,), color=65535),
        "broken": make_exif((6,))[:-5],
        "conflict": make_exif((1, 7)),
        "uncalibrated": make_exif((6,), color=65535),
    }[mode]
    return with_exif((source_dir / source).read_bytes(), metadata)
