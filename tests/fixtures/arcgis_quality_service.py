"""独立 ImageServer 质量夹具；样本是对同一已渲染图像的真实 JPEG 编码，不把质量当像元值。"""
from pathlib import Path
import json
import re
from urllib.parse import urlsplit

from generate_png import png


def export(handler, query):
    format_name = query.get("format", "").lower()
    quality = query.get("compressionQuality")
    if (query.get("f") != "json" or query.get("bboxSR") != "3857" or query.get("imageSR") != "3857"
            or query.get("adjustAspectRatio") != "true" or "dpi" in query or "layers" in query
            or format_name not in ("jpg", "jpeg", "jpgpng", "png") or quality not in (None, "0", "75", "100")
            or (quality is not None and format_name == "png")):
        handler.respond(400, b"unexpected image export or quality")
        return
    coords = [float(value) for value in query["bbox"].split(",")]
    width, height = (int(value) for value in query["size"].split(","))
    if len(coords) != 4 or not (0 < width <= 4096 and 0 < height <= 4096):
        handler.respond(400, b"invalid grid")
        return
    # 服务按原始 64x32 渲染图返回准确尺寸/范围，不假称正文等于窗口尺寸。
    actual = "png" if format_name == "png" or (format_name == "jpgpng" and query.get("mixed") == "png") else "jpg"
    reference = f"/arcgis-output/quality/{'absent' if quality is None else quality}.{actual}"
    extent = dict(zip(("xmin", "ymin", "xmax", "ymax"), coords))
    extent["spatialReference"] = {"wkid": 3857}
    handler.respond(200, json.dumps({"href": reference, "extent": extent, "width": 64, "height": 32}).encode(), {"Content-Type": "application/json"})


def image(handler, route):
    match = re.fullmatch(r"/arcgis-output/quality/(absent|0|75|100)\.(jpg|png)", route)
    if not match or urlsplit(handler.path).query:
        handler.respond(400, b"invalid image reference")
        return
    quality, encoding = match.groups()
    if encoding == "png":
        row = bytes((184, 56, 45, 255)) * 32 + bytes((44, 161, 93, 128)) * 32
        handler.respond(200, png(64, 32, row * 32), {"Content-Type": "image/png"})
        return
    filename = "arcgis-quality-" + ("75" if quality == "absent" else quality) + ".jpg"
    handler.respond(200, (Path(__file__).with_name("jpeg") / filename).read_bytes(), {"Content-Type": "image/jpeg"})
