"""固定 JPEG 编码像元，只改变 APP2 段、取向或是否携带配置；不读取系统色彩配置。"""
from functools import lru_cache
from pathlib import Path
import re
from urllib.parse import urlsplit

from generate_jpeg_icc import after_soi, exif_uncalibrated, icc, profile_from_webp


ROOT = "/jpeg-icc-fixture"


@lru_cache(maxsize=1)
def samples():
    here = Path(__file__).parent
    rgb = profile_from_webp(here / "icc/samples/red-p3.webp")
    gray = profile_from_webp(here / "icc/samples/gray-in-rgb.webp")
    original = (here / "jpeg/icc-rgb-source.jpg").read_bytes()
    oriented = (here / "jpeg/orientation-only.jpg").read_bytes()
    mono = (here / "jpeg/gray.jpg").read_bytes()
    native = (here / "jpeg_icc/native-gray.jpg").read_bytes()
    third = len(rgb) // 3
    parts = [icc(1, 3, rgb[:third]), icc(2, 3, rgb[third:2*third]), icc(3, 3, rgb[2*third:])]
    return {
        # 第一段在最后一个编码扫描以后、实际 EOI 以前抵达，不能误判缺段或无 ICC。
        "late": after_soi(original[:-2] + parts[0] + original[-2:], parts[2], parts[1]),
        "orientation": after_soi(oriented, *reversed(parts)),
        "plain": (here / "jpeg/chart-progressive.jpg").read_bytes(),
        "gray": after_soi(mono, exif_uncalibrated(), icc(2, 2, gray[23:]), icc(1, 2, gray[:23])),
        "invalid": after_soi(original[:-2] + parts[2] + original[-2:], *parts),
        # 两个 native 正文只差 APP2，jpeg 的真实编码像素／网格、量化表与熵数据不变。
        "native-tagged": after_soi(native, icc(2, 2, gray[23:]), icc(1, 2, gray[:23])),
        "native-plain": native,
        "twelve-bit": after_soi((here / "jpeg_icc/gray12.jpg").read_bytes(), icc(1, 1, gray)),
    }


def respond(handler, route, count):
    match = re.fullmatch(re.escape(ROOT) + r"/xyz/0/0/0/(native|color|gray|invalid|reference|twelve-bit)\.jpg", route)
    if urlsplit(handler.path).query or not match:
        handler.respond(404, b"unknown JPEG ICC request")
        return
    choice = match.group(1)
    if choice == "native":
        choice = "native-tagged" if count % 2 else "native-plain"
    elif choice == "color":
        choice = ("late", "orientation", "plain")[(count - 1) % 3]
    elif choice == "reference":
        choice = "plain"
    handler.respond(200, samples()[choice], {"Content-Type": "image/jpeg"})
