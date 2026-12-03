"""WMTS 1.0.0 受控服务，按真实标识、行列、日期及片内坐标应答。"""

from copy import deepcopy
import json
from pathlib import Path
import re
from urllib.parse import parse_qsl, unquote, urlsplit
import xml.etree.ElementTree as ET

from generate_png import png


def ambiguous_catalog(data):
    wmts = "{http://www.opengis.net/wmts/1.0}"
    ows = "{http://www.opengis.net/ows/1.1}"
    root = ET.fromstring(data)
    contents = root.find(wmts + "Contents")
    layer = contents.find(wmts + "Layer")
    matrix_set = contents.find(wmts + "TileMatrixSet")

    def copy_as(source, name):
        copy = deepcopy(source)
        copy.find(ows + "Identifier").text = name
        contents.append(copy)
        return copy

    copy_as(layer, "conflict-layer")
    another = copy_as(layer, "conflict-layer")
    another.find(ows + "Title").text = "另一张地图"
    another.find(wmts + "ResourceURL").set("template", "/wmts/other/{Time}/{TileMatrix}/{TileRow}/{TileCol}.png")
    shifted = copy_as(matrix_set, "conflict-set")
    shifted.find(wmts + "TileMatrix/" + wmts + "TopLeftCorner").text = "50 30"
    copy_as(matrix_set, "conflict-set")
    set_user = copy_as(layer, "set-user")
    set_user.find(wmts + "TileMatrixSetLink/" + wmts + "TileMatrixSet").text = "conflict-set"
    linked = copy_as(layer, "link-user")
    other_link = deepcopy(linked.find(wmts + "TileMatrixSetLink"))
    other_link.find(".//" + wmts + "MaxTileCol").text = "0"
    linked.append(other_link)
    return ET.tostring(root, encoding="utf-8")


def respond(handler, route):
    params = {k.upper(): v for k, v in parse_qsl(urlsplit(handler.path).query)}
    if route.startswith("/wmts/jpeg-tile/"):
        if not re.fullmatch(r"/wmts/jpeg-tile/(?:level:A|level%3[Aa]A)/[01]/[01]\.jpg", route):
            handler.respond(404, b"wrong tile grid")
            return
        data = (Path(__file__).parent / "jpeg/gray.jpg").read_bytes()
        handler.respond(200, data, {"Content-Type": "image/jpeg"})
        return
    if route in ("/wmts/grid.xml", "/wmts/service", "/wmts/local.xml", "/wmts/missing.xml", "/wmts/jpeg.xml", "/wmts/shared.xml", "/wmts/fixed-date.xml", "/wmts/ambiguous.xml"):
        if route.endswith("service") and (params.get("SERVICE", "").upper(), params.get("REQUEST", "").lower()) != ("WMTS", "getcapabilities"):
            handler.respond(400, b"invalid capabilities operation")
        else:
            data = (Path(__file__).parent / "wmts/grid.xml").read_bytes()
            if route.endswith("ambiguous.xml"):
                data = ambiguous_catalog(data)
            if route.endswith("local.xml"):
                data = data.replace(b"<Style isDefault=", b"<ows:WGS84BoundingBox><ows:LowerCorner>11 45</ows:LowerCorner><ows:UpperCorner>16 49</ows:UpperCorner></ows:WGS84BoundingBox><Style isDefault=")
                data = data.replace(b"<Default>2020-07-04</Default>", b"")
            if route.endswith("missing.xml"):
                data = data.replace(b'/wmts/tile"', b'/wmts/missing-tile"')
            if route.endswith("fixed-date.xml"):
                data = data.replace(b'/wmts/tile"', b'/wmts/tile?Time=2020-07-04"')
            if route.endswith("jpeg.xml"):
                data = data.replace(b"image/png", b"image/jpeg").replace(b"/wmts/rest/{Time}/{TileMatrix}/{TileRow}/{TileCol}.png", b"/wmts/jpeg-tile/{TileMatrix}/{TileRow}/{TileCol}.jpg")
            if route.endswith("shared.xml"):
                data = data.replace(b"EPSG::4326", b"EPSG::3857").replace(b"397569609.975977", b"3571.4285714285716").replace(b"50 10</TopLeftCorner>", b"10 50</TopLeftCorner>")
            handler.respond(200, data, {"Content-Type": "application/xml"})
        return
    info = route == "/wmts/info" or route.startswith("/wmts/pick/")
    if route in ("/wmts/tile", "/wmts/info", "/wmts/missing-tile"):
        if not all(params.get(k) == v for k, v in {"SERVICE": "WMTS", "VERSION": "1.0.0", "REQUEST": "GetFeatureInfo" if info else "GetTile", "LAYER": "grid", "STYLE": "base", "TILEMATRIXSET": "geographic", "TILEMATRIX": "level:A"}.items()):
            handler.respond(400, b"wrong WMTS selection")
            return
        if params.get("INFOFORMAT" if info else "FORMAT") != ("application/json" if info else "image/png"):
            handler.respond(400, b"wrong WMTS format")
            return
        date, row, col = (params.get(k, "") for k in ("TIME", "TILEROW", "TILECOL"))
        pixel_i, pixel_j = params.get("I", ""), params.get("J", "")
    else:
        match = re.fullmatch(r"/wmts/(rest|pick)/([^/]+)/level:A/(\d+)/(\d+)(?:\.png|/(\d+)/(\d+))", unquote(route))
        if not match:
            handler.respond(404, b"unknown template")
            return
        _, date, row, col, pixel_i, pixel_j = match.groups()
    if date not in ("2020-07-04", "2020-09-05") or row not in ("0", "1") or col not in ("0", "1"):
        handler.respond(400, b"outside layer or invalid dimension")
        return
    if route == "/wmts/missing-tile" and row == "1" and col == "1":
        handler.respond(404, b"missing WMTS tile")
        return
    if info:
        if pixel_i not in ("0", "1", "2", "3") or pixel_j not in ("0", "1", "2"):
            handler.respond(400, b"invalid tile pixel")
            return
        hit = {"type": "Feature", "id": f"{date}:{row}:{col}:{pixel_i}:{pixel_j}", "geometry": None, "properties": {"row": int(row), "col": int(col)}}
        handler.respond(200, json.dumps(hit).encode(), {"Content-Type": "application/json"})
    else:
        color = bytes((160 if col == "1" else 30, 180 if row == "1" else 20, 90 if date == "2020-09-05" else 40, 255))
        handler.respond(200, png(4, 3, color * 12), {"Content-Type": "image/png"})
