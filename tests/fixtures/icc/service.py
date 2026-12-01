"""ICC 受控资源端。直接读取自制固定样本，运行产品测试不需要 Pillow 或色彩管理工具。"""
from pathlib import Path
from urllib.parse import parse_qsl, urlsplit

ROOT = "/icc-fixture"
SAMPLES = Path(__file__).with_name("samples")


def respond(handler, route, count):
    del count
    pairs = parse_qsl(urlsplit(handler.path).query, keep_blank_values=True)
    params = {key.upper(): value for key, value in pairs}
    if len(pairs) != len(params):
        handler.respond(400, b"duplicate ICC fixture parameters")
        return
    if route in (ROOT + "/wms", ROOT + "/png-wms") and params.get("SERVICE", "").upper() == "WMS" and params.get("REQUEST", "").lower() == "getcapabilities":
        as_png = route.endswith("/png-wms")
        mime = "image/png" if as_png else "image/webp"
        address = ROOT + ("/png-wms-map" if as_png else "/wms-map")
        children = (("<Layer><Name>red-p3</Name><Title>半透明宽域红</Title></Layer><Layer><Name>green-p3</Name><Title>不透明宽域绿</Title></Layer>")
                    if as_png else "<Layer><Name>p3</Name><Title>Wide red</Title></Layer>")
        document = f'''<WMS_Capabilities xmlns="http://www.opengis.net/wms" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.3.0">
          <Service><Name>WMS</Name><Title>Color samples</Title></Service>
          <Capability><Request><GetMap><Format>{mime}</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{address}"/></Get></HTTP></DCPType></GetMap></Request>
          <Layer><Title>Samples</Title><CRS>EPSG:3857</CRS><BoundingBox CRS="EPSG:3857" minx="0" miny="0" maxx="32" maxy="24"/>
          {children}</Layer></Capability></WMS_Capabilities>'''.encode()
        handler.respond(200, document, {"Content-Type": "text/xml"})
        return
    if route in (ROOT + "/wms-map", ROOT + "/png-wms-map"):
        as_png = route.endswith("/png-wms-map")
        name = params.get("LAYERS")
        if (params.get("REQUEST", "").lower() != "getmap" or name not in (("red-p3", "green-p3") if as_png else ("p3",)) or params.get("FORMAT") != ("image/png" if as_png else "image/webp")
                or params.get("CRS") != "EPSG:3857" or (params.get("WIDTH"), params.get("HEIGHT")) != ("32", "24")
                or tuple(map(float, params["BBOX"].split(","))) != (0, 0, 32, 24)):
            handler.respond(400, b"not the declared Direct map grid")
            return
        filename = ("png-red.png" if name == "red-p3" else "png-green.png") if as_png else "red-p3.webp"
    elif not pairs and route.startswith(ROOT + "/tiles/"):
        table = {
            "warp/0/0/0": "red-p3.webp",
            "plain-first/0/0/0": "plain.png", "plain-first/0/1/0": "red-p3.webp",
            "icc-first/0/0/0": "red-p3.webp", "icc-first/0/1/0": "plain.png",
            "plain-only/0/0/0": "plain.png", "animation/0/0/0": "preview-p3.webp",
            "gray-profile/0/0/0": "gray-in-rgb.webp",
        }
        for name in ("png-red", "png-green", "png-gray-16", "png-rgb-16", "png-preview", "png-priority", "png-bad-primary"):
            table[name + "/0/0/0"] = name + ".png"
        filename = table.get(route[len(ROOT + "/tiles/"):])
        if filename is None:
            handler.respond(404, b"not an ICC fixture tile")
            return
    else:
        handler.respond(404, b"not an ICC fixture operation")
        return
    handler.respond(200, (SAMPLES / filename).read_bytes(), {"Content-Type": "image/png" if filename.endswith(".png") else "image/webp"})
