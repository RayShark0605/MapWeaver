"""只在重制自有夹具时需要 Pillow。矩阵、标签、真值独立于产品 CMM；运行消费端只读取固定字节。"""
from io import BytesIO
from pathlib import Path
from struct import pack

ROOT = Path(__file__).with_name("samples")


def signed_fixed(number):
    return pack(">i", round(number * 65536))


def xyz(coords):
    return b"XYZ " + bytes(4) + b"".join(signed_fixed(value) for value in coords)


def primary_profile(gray=False):
    # Display P3 的线性 primaries，D65 -> 嵌入配置的 D50 PCS。所有输入是手工定义的矩阵/TRC。
    p3_d65 = ((0.4865709486482162, 0.2289745640697488, 0.0), (0.2656676931690931, 0.6917385218365064, 0.0451133818589026),
              (0.1982172852343625, 0.0792869140937450, 1.043944368900976))
    adapt = ((1.0479297925449969, 0.02294687060160965, -0.05019226628920524), (0.02962780877005599, 0.9904344267538791, -0.017073799063418826),
             (-0.009243058152591178, 0.015055144896577895, 0.7518742814281371))
    table = {b"wtpt": xyz((0.9642, 1, 0.8249))}
    label = "Synthetic chart".encode("utf-16be")
    text = b"mluc" + bytes(4) + pack(">II", 1, 12) + b"enUS" + pack(">II", len(label), 28) + label
    table.update({b"desc": text, b"cprt": text})
    linear = b"curv" + bytes(4) + pack(">IH", 1, 256)
    if gray:
        table[b"kTRC"] = linear
    else:
        for name, column in zip((b"r", b"g", b"b"), p3_d65):
            table[name + b"XYZ"] = xyz([sum(a*b for a, b in zip(row, column)) for row in adapt])
            table[name + b"TRC"] = linear
    header = bytearray(128)
    header[8:12] = pack(">I", 0x04300000)
    header[12:24] = b"mntr" + (b"GRAY" if gray else b"RGB ") + b"XYZ "
    header[24:36] = pack(">HHHHHH", 2020, 1, 1, 0, 0, 0)
    header[36:40] = b"acsp"
    header[68:80] = b"".join(map(signed_fixed, (0.9642, 1, 0.8249)))
    directory = bytearray()
    data = bytearray()
    start = 132 + len(table)*12
    for name, entry in table.items():
        directory.extend(name + pack(">II", start + len(data), len(entry)))
        data.extend(entry + bytes(-len(entry) % 4))
    header[:4] = pack(">I", start + len(data))
    return header + pack(">I", len(table)) + directory + data


def chunk(kind, data):
    return kind + pack("<I", len(data)) + data + bytes(len(data) % 2)


def u24(value):
    return value.to_bytes(3, "little")


def frame(width, height, x, y):
    from PIL import Image
    stream = BytesIO()
    Image.new("RGBA", (width, height), (255, 0, 0, 128)).save(stream, format="WEBP", lossless=True, exact=True)
    return chunk(b"ANMF", u24(x//2) + u24(y//2) + u24(width-1) + u24(height-1) + u24(80) + b"\0" + stream.getvalue()[12:])


def main():
    import sys
    from PIL import Image
    ROOT.mkdir(exist_ok=True)
    image = Image.new("RGBA", (32, 24), (255, 0, 0, 128))
    rgb = bytes(primary_profile())
    image.save(ROOT / "red-p3.webp", format="WEBP", lossless=True, exact=True, icc_profile=rgb)
    image.save(ROOT / "gray-in-rgb.webp", format="WEBP", lossless=True, exact=True, icc_profile=bytes(primary_profile(True)))
    Image.new("RGBA", (32, 24), (32, 64, 96, 255)).save(ROOT / "plain.png")
    body = (chunk(b"VP8X", bytes((0x32, 0, 0, 0)) + u24(31) + u24(23)) + chunk(b"ICCP", rgb) +
            chunk(b"ANIM", bytes((0, 255, 255, 255, 0, 0))) + frame(16, 12, 8, 6) + frame(32, 24, 0, 0))
    (ROOT / "preview-p3.webp").write_bytes(b"RIFF" + pack("<I", len(body)+4) + b"WEBP" + body)
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    from generate_png import icc_samples
    for name, body in icc_samples(32, 24).items():
        (ROOT / (name + ".png")).write_bytes(body)


if __name__ == "__main__":
    main()
