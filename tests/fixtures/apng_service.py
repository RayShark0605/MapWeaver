"""APNG 默认图的受控服务，全部样本用标准库按 PNG 第三版产生，不调用产品解码器。"""

import json
import re
import struct
from urllib.parse import parse_qsl, urlsplit
import zlib

from generate_png import png


ROOT = "/apng-fixture"
ARC = ROOT + "/arcgis/rest/services/StrictMixed/MapServer"
SIZE = (32, 24)
INCLUDED = bytes((203, 39, 62, 255))
POSTER = bytes((22, 88, 194, 255))
ANIMATION = bytes((49, 170, 51, 255))
GROUND = bytes((33, 71, 107, 255))


def render(case):
    width, height = SIZE
    full = width * height
    if case in ("regular", "ground"):
        return png(width, height, (GROUND if case == "ground" else ANIMATION) * full)
    included = case == "included"
    control = (b"acTL", struct.pack(">II", 2 if included or case == "bad" else 1, 0))
    def frame(sequence):
        return (b"fcTL", struct.pack(">IIIIIHHBB", sequence, width, height, 0, 0, 1, 25, 0, 0))
    # IDAT 的独立蓝色海报不属于动画时，后续第一张动画画布为完全不同的绿色。
    other = zlib.compress((b"\x00" + ANIMATION * width) * height)
    start = [control, frame(0)] if included else [control]
    end = [frame(1 if included else 0), (b"fdAT", struct.pack(">I", 2 if included else 1) + other)]
    return png(width, height, (INCLUDED if included else POSTER) * full, before=start, after=end)


def wms_document():
    return f'''<WMS_Capabilities xmlns="http://www.opengis.net/wms" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.3.0">
      <Service><Name>WMS</Name><Title>APNG default image</Title></Service><Capability><Request>
      <GetCapabilities><Format>text/xml</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{ROOT}/wms"/></Get></HTTP></DCPType></GetCapabilities>
      <GetMap><Format>image/apng</Format><Format>image/png</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{ROOT}/wms-map"/></Get></HTTP></DCPType></GetMap>
      <GetFeatureInfo><Format>application/json</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{ROOT}/wms-info"/></Get></HTTP></DCPType></GetFeatureInfo></Request>
      <Layer><Title>Preview</Title><CRS>EPSG:3857</CRS><BoundingBox CRS="EPSG:3857" minx="0" miny="0" maxx="32" maxy="24"/>
      <Layer queryable="1"><Name>dated</Name><Title>Dated APNG poster</Title><Dimension name="time" units="ISO8601" default="2025-01-01">2025-01-01,2025-01-02</Dimension></Layer>
      </Layer></Capability></WMS_Capabilities>'''.encode()


def respond(handler, route, count):
    pairs = parse_qsl(urlsplit(handler.path).query, keep_blank_values=True)
    query = {key.upper(): value for key, value in pairs}
    if len(query) != len(pairs):
        handler.respond(400, b"duplicate parameter")
        return
    def send(content, mime):
        handler.respond(200, content, {"Content-Type": mime})
    if route == ROOT + "/wms" and query.get("SERVICE", "").upper() == "WMS" and query.get("REQUEST", "").lower() == "getcapabilities":
        send(wms_document(), "application/xml")
        return
    if route in (ROOT + "/wms-map", ROOT + "/wms-info"):
        if (query.get("LAYERS") != "dated" or query.get("FORMAT") != "image/apng" or query.get("CRS") != "EPSG:3857"
                or (query.get("WIDTH"), query.get("HEIGHT")) != ("32", "24") or query.get("TIME") != "2025-01-02"):
            handler.respond(400, b"wrong WMS map context")
            return
        if route.endswith("-map") and query.get("REQUEST") == "GetMap":
            send(render("poster"), "image/apng")
        elif (route.endswith("-info") and query.get("REQUEST") == "GetFeatureInfo" and query.get("INFO_FORMAT") == "application/json"
              and query.get("QUERY_LAYERS") == "dated" and (query.get("I"), query.get("J")) == ("17", "8")):
            reply = {"type": "FeatureCollection", "features": [{"type": "Feature", "geometry": None, "id": "poster-2025-01-02",
                                                                "properties": {"mapFormat": query["FORMAT"], "time": query["TIME"]}}]}
            send(json.dumps(reply).encode(), "application/json")
        else:
            handler.respond(400, b"wrong WMS operation")
        return
    if route == ARC and query == {"F": "json"}:
        reference = {"wkid": 3857}
        result = {"mapName": "Strict mixed", "capabilities": "Map", "spatialReference": reference, "singleFusedMapCache": True,
                  "fullExtent": {"xmin": 0, "ymin": 0, "xmax": 32, "ymax": 24, "spatialReference": reference},
                  "tileInfo": {"rows": 24, "cols": 32, "format": "MIXED", "spatialReference": reference,
                               "origin": {"x": 0, "y": 24}, "lods": [{"level": 0, "resolution": 1, "scale": 3571.4285714285716}]}}
        send(json.dumps(result).encode(), "application/json")
        return
    if route == ARC + "/tile/0/0/0" and not pairs:
        # MIXED 承诺 PNG/JPEG，不自动扩张为独立的 image/apng MIME。
        send(render("included"), "image/apng")
        return
    tile = re.fullmatch(re.escape(ROOT) + r"/xyz/0/0/0/([a-z-]+)\.(?:png|apng)", route)
    if not tile or pairs:
        handler.respond(404, b"unknown APNG resource")
        return
    variant = tile.group(1)
    if variant == "default":
        send(render(("included", "poster", "regular")[(count - 1) % 3]), "image/png")
        return
    choices = {
        "ground": ("ground", "image/png"), "explicit": ("included", "image/apng"), "wrapped": ("poster", "image/png"),
        "png-accepts-apng": ("poster", "image/apng"), "claimed": ("regular", "image/apng"),
        "plain": ("regular", "image/png"), "bad": ("bad", "image/apng"),
    }
    if variant not in choices:
        handler.respond(404, b"unknown APNG sample")
        return
    case, mime = choices[variant]
    send(render(case), mime)
