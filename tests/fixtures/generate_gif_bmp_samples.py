"""自制 BMP/GIF 文件，直接由位/像素坐标生成，无 Pillow、Wuffs、系统图像插件依赖。"""
from pathlib import Path
import struct

W, H = 17, 9
COLORS = ((30, 75, 142), (183, 108, 50), (71, 157, 88), (156, 61, 135))
GIF_GLOBAL = (COLORS[0], (230, 181, 65), (92, 47, 178), (41, 156, 113))
GIF_LOCAL = (COLORS[0], (245, 215, 112), (198, 48, 83), (61, 177, 109))
RGB565 = ((31, 0, 1), (6, 45, 24), (13, 8, 25), (19, 32, 0))
RGB555 = ((31, 0, 1), (6, 23, 24), (13, 8, 25), (19, 16, 0))


def reference_index(x, y):
    left = 0 if y < 4 else 2
    right = left + 1
    if x < 5:
        return left
    if x < 11:
        return (3 - left) if (x - 5) % 2 == 0 else left
    return left if x == 13 else right


def pack_indices(row, depth):
    bits = "".join(f"{i:0{depth}b}" for i in row)
    return bytes(int(bits[i:i+8].ljust(8, "0"), 2) for i in range(0, len(bits), 8))


def bitmap(pixels, bpp, *, core=False, top=False, compression=0, masks=(), dib_size=40, palette=(), profile=None):
    if core:
        dib = struct.pack("<IHHHH", 12, W, H, 1, bpp)
    else:
        dib = bytearray(dib_size)
        struct.pack_into("<IiiHHIIiiII", dib, 0, dib_size, W, -H if top else H, 1, bpp, compression, len(pixels), 0, 0, len(palette), 0)
        if dib_size >= 52:
            for index, mask in enumerate(masks):
                struct.pack_into("<I", dib, 40 + index * 4, mask)
        if dib_size >= 108:
            struct.pack_into("<I", dib, 56, 0x4c494e4b if profile else 0x73524742)
        if dib_size >= 124 and profile:
            struct.pack_into("<III", dib, 108, 4, dib_size + len(pixels), len(profile))
    external_masks = b"".join(struct.pack("<I", mask) for mask in masks) if dib_size == 40 else b""
    table = b"".join(bytes((blue, green, red)) + (b"" if core else b"\0") for red, green, blue in palette)
    start = 14 + len(dib) + len(external_masks) + len(table)
    blob = bytes(dib) + external_masks + table + pixels + (profile or b"")
    return struct.pack("<2sIHHI", b"BM", 14 + len(blob), 0, 0, start) + blob


def rows(kind, depth, top=False):
    packed = bytearray()
    for y in (range(H) if top else reversed(range(H))):
        indices = [reference_index(x, y) for x in range(W)]
        if kind == "indexed":
            row = pack_indices([(i & 1) if depth == 1 else i for i in indices], depth)
        elif kind in ("565", "555"):
            values = []
            for i in indices:
                red, green, blue = (RGB565 if kind == "565" else RGB555)[i]
                value = red | (green << 5) | (blue << 11) if kind == "565" else (red << 10) | (green << 5) | blue
                values.append(struct.pack("<H", value))
            row = b"".join(values)
        else:
            values = bytearray()
            for x, i in enumerate(indices):
                red, green, blue = COLORS[i]
                if kind == "alpha":
                    # 声明的内存通道顺序为 R,A,B,G，不能按常见 BGRA 直接拷贝。
                    values.extend((red, 255 if x < 5 else 127 if x < 11 else 0, blue, green))
                else:
                    values.extend((blue, green, red))
                    if depth == 32:
                        values.append((0, 17, 255, 127)[(x + y) % 4])
            row = bytes(values)
        packed.extend(row)
        packed.extend(bytes([0xa5]) * (-len(row) % 4))
    return bytes(packed)


def rle(depth):
    stream = bytearray()
    for y in reversed(range(H)):
        line = [reference_index(x, y) for x in range(W)]
        if depth == 4:
            stream.extend((5, line[0] * 17, 6, (line[5] << 4) | line[6], 0, 5))
            stream.extend(pack_indices(line[11:16], 4) + b"\0")
            stream.extend((1, line[16] * 17))
        else:
            stream.extend((5, line[0], 0, 7))
            stream.extend(bytes(line[5:12]) + b"\0")
            stream.extend((0, 5))
            stream.extend(bytes(line[12:17]) + b"\0")
        if y:
            stream.extend((0, 0))
    stream.extend((0, 1))
    return bytes(stream)


def gif_literal_stream(indices):
    # 每个 literal 之前都发 clear，使本夹具始终使用合法的 3-bit GIF LZW 码。
    # 只做有界样本编码；期望值来自上面指定的画布坐标，不依赖 LZW 解码器。
    codes = [value for color in indices for value in (4, color)] + [5]
    data = bytearray()
    acc = 0
    bits = 0
    for code in codes:
        acc |= code << bits
        bits += 3
        while bits >= 8:
            data.append(acc & 255)
            acc >>= 8
            bits -= 8
    if bits:
        data.append(acc)
    return b"\x02" + b"".join(bytes([len(data[i:i+7])]) + data[i:i+7] for i in range(0, len(data), 7)) + b"\0"


def gif_image(x, y, width, height, indices, *, local=(), interlaced=False):
    flags = (0x81 if local else 0) | (0x40 if interlaced else 0)
    descriptor = b"," + struct.pack("<HHHHB", x, y, width, height, flags)
    order = [row for start, step in ((0, 8), (4, 8), (2, 4), (1, 2)) for row in range(start, height, step)] if interlaced else range(height)
    return descriptor + b"".join(bytes(rgb) for rgb in local) + gif_literal_stream([indices[row * width + col] for row in order for col in range(width)])


def gif(header, background, table, contents):
    return header + struct.pack("<HHBBB", W, H, 0xf1 if table else 0x70, background, 0) + b"".join(bytes(rgb) for rgb in table) + contents + b";"


def generate():
    result = {}
    for depth in (1, 2, 4, 8):
        palette = COLORS[:2] if depth == 1 else COLORS
        result[f"index{depth}.bmp"] = bitmap(rows("indexed", depth), depth, palette=palette)
    core_palette = COLORS + ((0, 0, 0),) * 12
    result["core.bmp"] = bitmap(rows("indexed", 4), 4, core=True, palette=core_palette)
    result["rgb16.bmp"] = bitmap(rows("555", 16), 16)
    result["rgb24.bmp"] = bitmap(rows("rgb", 24), 24)
    result["top-down.bmp"] = bitmap(rows("rgb", 24, True), 24, top=True)
    result["reserved.bmp"] = bitmap(rows("rgb", 32), 32)
    result["masks16.bmp"] = bitmap(rows("565", 16), 16, compression=3, masks=(0x001f, 0x07e0, 0xf800))
    result["alpha32.bmp"] = bitmap(rows("alpha", 32, True), 32, top=True, compression=6, dib_size=108,
                                   masks=(0xff, 0xff000000, 0x00ff0000, 0x0000ff00))
    # 仍是同一 R,X,B,G 的物理字节，但只声明 RGB 三掩码。后接的绿色优化调色项不是 alpha。
    result["table32.bmp"] = bitmap(rows("alpha", 32, True), 32, top=True, compression=3,
                                   masks=(0xff, 0xff000000, 0x00ff0000), palette=((0, 255, 0),))
    for depth, mode in ((4, 2), (8, 1)):
        result[f"rle{depth}.bmp"] = bitmap(rle(depth), depth, compression=mode, palette=COLORS)
        # 从底行写两个明确的索引0；跨行 DELTA 后在上一行写双色；再上一行写三个0，提前 EOB。
        band = bytes((4, 0x23)) if depth == 4 else bytes((1, 2, 1, 3, 1, 2, 1, 3))
        sparse = bytes((2, 0, 0, 2, 3, 1)) + band + bytes((0, 0, 3, 0, 0, 1))
        result[f"holes{depth}.bmp"] = bitmap(sparse, depth, compression=mode, palette=COLORS)
    result["linked.bmp"] = bitmap(rows("rgb", 24), 24, dib_size=124, profile=b"fixture-only.icc\0")
    broken = bytearray(result["masks16.bmp"])
    struct.pack_into("<I", broken, 14 + 40 + 4, 0x001f)
    result["overlap.bmp"] = broken
    # 编码行声明为 W+1 个像素，不能通过截断多余像素来伪成功。
    result["overrun.bmp"] = bitmap(bytes((W + 1, 2, 0, 1)), 8, compression=1, palette=COLORS)
    gce = b"!\xf9\x04" + struct.pack("<BHB", 9, 4, 1) + b"\0"
    loop = b"!\xff\x0bNETSCAPE2.0\x03\x01\x00\x00\x00"
    first = gif_image(4, 2, 9, 5, [3 if y == 4 and x < 2 else 2 if x < 5 else 1 for y in range(5) for x in range(9)], local=GIF_LOCAL, interlaced=True)
    second = gif_image(0, 0, W, H, [2] * (W * H))
    result["static87.gif"] = gif(b"GIF87a", 0, COLORS, gif_image(0, 0, W, H, [reference_index(x, y) for y in range(H) for x in range(W)], interlaced=True))
    result["animated.gif"] = gif(b"GIF89a", 1, GIF_GLOBAL, loop + gce + first + second)
    result["single-loop.gif"] = gif(b"GIF89a", 1, GIF_GLOBAL, loop + gce + first)
    result["local-only.gif"] = gif(b"GIF89a", 0, (), gce + first)
    result["late-outside.gif"] = gif(b"GIF89a", 1, GIF_GLOBAL, gce + first + gif_image(16, 0, 2, 1, [1, 2]))
    result["no-trailer.gif"] = result["animated.gif"][:-1]
    return result


if __name__ == "__main__":
    dest = Path(__file__).with_name("gif_bmp")
    dest.mkdir(exist_ok=True)
    for name, encoded in generate().items():
        (dest / name).write_bytes(encoded)
