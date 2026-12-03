"""独立的 GIF/BMP 地图测试服务，物理大小 17×9；只发送仓库自制的有界样本。"""
import json
from pathlib import Path
import re
from urllib.parse import parse_qsl, unquote, urlsplit

from generate_png import png


ROOT = "/gif-bmp-fixture"
PATH = Path(__file__).with_name("gif_bmp")
SAMPLES = frozenset(("static87.gif", "animated.gif", "single-loop.gif", "local-only.gif", "late-outside.gif", "no-trailer.gif",
                     "index1.bmp", "index2.bmp", "index4.bmp", "index8.bmp", "core.bmp", "rgb16.bmp", "rgb24.bmp", "top-down.bmp",
                     "reserved.bmp", "masks16.bmp", "alpha32.bmp", "table32.bmp", "rle4.bmp", "rle8.bmp", "holes4.bmp", "holes8.bmp", "linked.bmp", "overlap.bmp", "overrun.bmp"))
ARC = ROOT + "/arcgis/rest/services/Palettes/"
MIXED = ROOT + "/arcgis/rest/services/Mixed"


def wms_document():
    return f'''<WMS_Capabilities xmlns="http://www.opengis.net/wms" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.3.0">
      <Service><Name>WMS</Name><Title>Palette raster fixture</Title></Service><Capability><Request>
      <GetCapabilities><Format>text/xml</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{ROOT}/wms"/></Get></HTTP></DCPType></GetCapabilities>
      <GetMap><Format>image/gif</Format><Format>image/bmp</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{ROOT}/wms-map"/></Get></HTTP></DCPType></GetMap></Request>
      <Layer><Title>Palette rasters</Title><CRS>EPSG:3857</CRS><BoundingBox CRS="EPSG:3857" minx="0" miny="0" maxx="17" maxy="9"/>
      <Layer><Name>rendered</Name><Title>Rendered field</Title></Layer></Layer></Capability></WMS_Capabilities>'''.encode()


def wmts_document():
    return f'''<Capabilities xmlns="http://www.opengis.net/wmts/1.0" xmlns:ows="http://www.opengis.net/ows/1.1" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.0.0">
      <ows:OperationsMetadata><ows:Operation name="GetTile"><ows:DCP><ows:HTTP><ows:Get xlink:href="{ROOT}/wmts-kvp"/></ows:HTTP></ows:DCP></ows:Operation></ows:OperationsMetadata>
      <Contents><Layer><ows:Title>Palette tile grid</ows:Title><ows:Identifier>color</ows:Identifier><Style isDefault="true"><ows:Identifier>base</ows:Identifier></Style>
      <Format>image/bmp</Format><Format>image/gif</Format><TileMatrixSetLink><TileMatrixSet>metres</TileMatrixSet></TileMatrixSetLink>
      <ResourceURL format="image/gif" resourceType="tile" template="{ROOT}/wmts-rest/{{TileMatrix}}/{{TileRow}}/{{TileCol}}.gif"/>
      <ResourceURL format="image/bmp" resourceType="tile" template="{ROOT}/wmts-rest/{{TileMatrix}}/{{TileRow}}/{{TileCol}}.bmp"/></Layer>
      <TileMatrixSet><ows:Identifier>metres</ows:Identifier><ows:SupportedCRS>urn:ogc:def:crs:EPSG::3857</ows:SupportedCRS><TileMatrix><ows:Identifier>odd:A</ows:Identifier>
      <ScaleDenominator>3571.4285714285716</ScaleDenominator><TopLeftCorner>0 9</TopLeftCorner><TileWidth>17</TileWidth><TileHeight>9</TileHeight>
      <MatrixWidth>1</MatrixWidth><MatrixHeight>1</MatrixHeight></TileMatrix></TileMatrixSet></Contents></Capabilities>'''.encode()


def respond(handler, route, count):
    fields = parse_qsl(urlsplit(handler.path).query, keep_blank_values=True)
    query = {k.upper(): v for k, v in fields}
    if len(fields) != len(query):
        handler.respond(400, b"duplicate field")
        return
    def send(body, mime):
        handler.respond(200, body, {"Content-Type": mime})
    def sample(name):
        if name not in SAMPLES:
            handler.respond(404, b"unknown image")
        else:
            send((PATH / name).read_bytes(), "image/gif" if name.endswith(".gif") else "image/bmp")
    if route == ROOT + "/wms" and query.get("SERVICE") == "WMS" and query.get("REQUEST") == "GetCapabilities":
        send(wms_document(), "text/xml")
        return
    if route == ROOT + "/wms-map" and query.get("REQUEST") == "GetMap" and query.get("LAYERS") == "rendered" and query.get("CRS") == "EPSG:3857" and (query.get("WIDTH"), query.get("HEIGHT")) == ("17", "9"):
        if query.get("FORMAT") == "image/gif":
            sample("static87.gif" if count == 1 else "animated.gif")
        elif query.get("FORMAT") == "image/bmp":
            sample("table32.bmp")
        else:
            handler.respond(400, b"undeclared WMS format")
        return
    if route == ROOT + "/wmts.xml" and not fields:
        send(wmts_document(), "application/xml")
        return
    if route == ROOT + "/wmts-kvp" and (query.get("SERVICE"), query.get("REQUEST"), query.get("LAYER"), query.get("STYLE"), query.get("TILEMATRIXSET"), query.get("TILEMATRIX"), query.get("TILEROW"), query.get("TILECOL")) == ("WMTS", "GetTile", "color", "base", "metres", "odd:A", "0", "0"):
        if query.get("FORMAT") == "image/bmp":
            sample("rle8.bmp")
        elif query.get("FORMAT") == "image/gif":
            sample("single-loop.gif")
        else:
            handler.respond(400, b"undeclared WMTS format")
        return
    if not fields and unquote(route) in (ROOT + "/wmts-rest/odd:A/0/0.gif", ROOT + "/wmts-rest/odd:A/0/0.bmp"):
        sample("local-only.gif" if route.endswith(".gif") else "rle4.bmp")
        return
    extent = {"xmin": 0, "ymin": 0, "xmax": 17, "ymax": 9, "spatialReference": {"wkid": 3857}}
    mixed = re.fullmatch(re.escape(MIXED) + r"(Gif|Bmp)/MapServer(/tile/0/0/0)?", route)
    if mixed and not mixed.group(2) and query == {"F": "json"}:
        body = {"mapName": "Strict mixed", "capabilities": "Map", "spatialReference": {"wkid": 3857}, "singleFusedMapCache": True,
                "fullExtent": extent, "tileInfo": {"rows": 9, "cols": 17, "format": "MIXED", "spatialReference": {"wkid": 3857},
                                                   "origin": {"x": 0, "y": 9}, "lods": [{"level": 0, "resolution": 1, "scale": 3571.4285714285716}]}}
        send(json.dumps(body).encode(), "application/json")
        return
    if mixed and mixed.group(2) and not fields:
        sample("animated.gif" if mixed.group(1) == "Gif" else "reserved.bmp")
        return
    if route in (ARC + "MapServer", ARC + "ImageServer") and query == {"F": "json"}:
        is_map = route.endswith("/MapServer")
        body = {"currentVersion": 11.3, "capabilities": "Map,Query" if is_map else "Image,Metadata", "spatialReference": {"wkid": 3857},
                "fullExtent" if is_map else "extent": extent, "supportedImageFormatTypes": "GIF,BMP", "maxImageWidth": 1024, "maxImageHeight": 1024}
        if is_map:
            body["mapName"] = "Palettes"
        else:
            body["name"] = "Palettes"
        send(json.dumps(body).encode(), "application/json")
        return
    if route in (ARC + "MapServer/export", ARC + "ImageServer/exportImage") and query.get("F") == "json" and query.get("FORMAT") in ("gif", "bmp") and query.get("SIZE") == "17,9" and query.get("BBOXSR") == "3857" and query.get("IMAGESR") == "3857":
        is_map = route.endswith("/export")
        if is_map and query.get("DPI") != "96" or not is_map and ("DPI" in query or query.get("ADJUSTASPECTRATIO") != "true") or "COMPRESSIONQUALITY" in query:
            handler.respond(400, b"wrong service operation options")
            return
        name = "animated.gif" if query["FORMAT"] == "gif" else "reserved.bmp"
        send(json.dumps({"href": ROOT + "/published/" + name, "extent": extent, "width": 17, "height": 9}).encode(), "application/json")
        return
    if route.startswith(ROOT + "/published/") and not fields:
        sample(route.rsplit("/", 1)[-1])
        return
    leaf = re.fullmatch(re.escape(ROOT) + r"/xyz/0/0/0/([\w-]+\.(?:gif|bmp|png))", route)
    if leaf and not fields:
        name = leaf.group(1)
        if name == "ground.png":
            send(png(17, 9, bytes((33, 71, 107, 255)) * 17 * 9), "image/png")
        else:
            sample(name)
        return
    handler.respond(404, b"unknown GIF/BMP operation")
