"""生成自制 WebP 固定样本。Pillow 只在重新制作时需要，正式测试直接读取随附的 RIFF 文件。"""
import io
from pathlib import Path
import struct

from PIL import Image, ImageCms


def chunk(kind, data):
    return kind + struct.pack("<I", len(data)) + data + (b"\0" if len(data) % 2 else b"")


def riff(payload):
    return b"RIFF" + struct.pack("<I", 4 + len(payload)) + b"WEBP" + payload


def uint24(value):
    return value.to_bytes(3, "little")


def extended(flags, width, height):
    return chunk(b"VP8X", bytes((flags, 0, 0, 0)) + uint24(width - 1) + uint24(height - 1))


def encoded(image, lossless=True):
    output = io.BytesIO()
    image.save(output, "WEBP", lossless=lossless, quality=92, method=6, exact=True)
    return output.getvalue()


def image_chunks(data):
    offset = 12
    parts = []
    while offset < len(data):
        size = int.from_bytes(data[offset + 4:offset + 8], "little")
        end = offset + 8 + size + size % 2
        assert end <= len(data)
        if data[offset:offset + 4] in (b"ALPH", b"VP8 ", b"VP8L"):
            parts.append(data[offset:end])
        offset = end
    assert offset == len(data) and parts
    return b"".join(parts)


def frame(x, y, image, no_blend=False):
    # RFC 9649: ANMF 坐标以两个像元为单位，尺寸均减一。仅组装容器，不自制 VP8/VP8L。
    assert not (x % 2 or y % 2)
    header = uint24(x // 2) + uint24(y // 2) + uint24(image.width - 1) + uint24(image.height - 1)
    return chunk(b"ANMF", header + uint24(120) + bytes((2 if no_blend else 0,)) + image_chunks(encoded(image)))


def make_samples():
    size = (32, 24)
    static = Image.new("RGBA", size, (27, 97, 193, 255))
    static.paste((158, 80, 38, 128), (16, 0, 28, 24))
    static.paste((0, 0, 0, 0), (28, 0, 32, 24))
    lossy = Image.new("RGB", size, (56, 132, 179))
    lossy.paste((172, 74, 35), (16, 0, 32, 24))
    translucent = lossy.convert("RGBA")
    translucent.paste((172, 74, 35, 128), (16, 0, 32, 24))
    foreground = Image.new("RGBA", (16, 12), (198, 48, 83, 255))
    foreground.paste((40, 188, 96, 128), (8, 0, 16, 12))
    # 故意采用不透明黄色背景提示、偏移首图块与完全不同的第二画布。
    header = extended(0x12, *size) + chunk(b"ANIM", bytes((15, 218, 240, 255, 0, 0)))
    animation = riff(header + frame(8, 6, foreground) + frame(0, 0, Image.new("RGB", size, (15, 36, 205)), no_blend=True))
    expected = Image.new("RGBA", size)
    expected.paste(foreground, (8, 6))
    with Image.open(io.BytesIO(animation)) as reader:
        assert reader.n_frames == 2
        assert reader.convert("RGBA").tobytes() == expected.tobytes()
        reader.seek(1)
        assert reader.convert("RGB").tobytes() == Image.new("RGB", size, (15, 36, 205)).tobytes()
    baseline = encoded(static)
    changed = static.copy()
    changed.paste((102, 177, 42, 255), (0, 0, 16, 24))
    srgb = bytearray(ImageCms.ImageCmsProfile(ImageCms.createProfile("sRGB")).tobytes())
    srgb[24:36] = struct.pack(">6H", 2020, 1, 1, 0, 0, 0)
    srgb[84:100] = bytes(16)
    assert ImageCms.ImageCmsProfile(io.BytesIO(srgb)).profile.profile_description
    exif = Image.Exif()
    exif[274] = 6
    return {
        "lossless.webp": baseline,
        "lossless-next.webp": encoded(changed),
        "lossy.webp": encoded(lossy, False),
        "lossy-alpha.webp": encoded(translucent, False),
        "animation.webp": animation,
        "small.webp": encoded(Image.new("RGB", (16, 12), (198, 48, 83))),
        "srgb-icc.webp": riff(extended(0x30, *size) + chunk(b"ICCP", bytes(srgb)) + image_chunks(baseline)),
        "oriented.webp": riff(extended(0x18, *size) + image_chunks(baseline) + chunk(b"EXIF", exif.tobytes())),
    }


if __name__ == "__main__":
    target = Path(__file__).with_name("webp")
    target.mkdir(exist_ok=True)
    for filename, data in make_samples().items():
        (target / filename).write_bytes(data)
