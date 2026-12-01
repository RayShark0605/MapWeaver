"""只读受控 WebP 地图端点：独立固定像元、32×24 单瓦片、显式内容类型；不运行产品解码器。"""
import json
from pathlib import Path
import re
from urllib.parse import parse_qsl, unquote, urlsplit

from generate_png import png

ROOT = "/webp-fixture"
SAMPLES = Path(__file__).with_name("webp")
ARC = ROOT + "/arcgis/rest/services/StrictMixed/MapServer"


def wms_document():
    layers = "".join(f"<Layer><Name>{name}</Name><Title>{name}</Title></Layer>" for name in ("lossless", "lossy", "lossy-alpha"))
    return f'''<WMS_Capabilities xmlns="http://www.opengis.net/wms" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.3.0">
      <Service><Name>WMS</Name><Title>WebP raster fixture</Title></Service>
      <Capability><Request><GetCapabilities><Format>text/xml</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{ROOT}/wms"/></Get></HTTP></DCPType></GetCapabilities>
      <GetMap><Format>image/webp</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{ROOT}/wms-map"/></Get></HTTP></DCPType></GetMap></Request>
      <Layer><Title>WebP raster</Title><CRS>EPSG:3857</CRS><BoundingBox CRS="EPSG:3857" minx="0" miny="0" maxx="32" maxy="24"/>
      {layers}</Layer></Capability></WMS_Capabilities>'''.encode()


def wmts_document():
    return f'''<Capabilities xmlns="http://www.opengis.net/wmts/1.0" xmlns:ows="http://www.opengis.net/ows/1.1" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.0.0">
      <ows:OperationsMetadata><ows:Operation name="GetTile"><ows:DCP><ows:HTTP><ows:Get xlink:href="{ROOT}/wmts-kvp"/></ows:HTTP></ows:DCP></ows:Operation></ows:OperationsMetadata>
      <Contents><Layer><ows:Title>WebP grid</ows:Title><ows:Identifier>color</ows:Identifier><Style isDefault="true"><ows:Identifier>base</ows:Identifier></Style>
      <Format>image/webp</Format><TileMatrixSetLink><TileMatrixSet>metres</TileMatrixSet></TileMatrixSetLink>
      <ResourceURL format="image/webp" resourceType="tile" template="{ROOT}/wmts-rest/{{TileMatrix}}/{{TileRow}}/{{TileCol}}.webp"/></Layer>
      <TileMatrixSet><ows:Identifier>metres</ows:Identifier><ows:SupportedCRS>urn:ogc:def:crs:EPSG::3857</ows:SupportedCRS>
      <TileMatrix><ows:Identifier>local:A</ows:Identifier><ScaleDenominator>3571.4285714285716</ScaleDenominator><TopLeftCorner>0 24</TopLeftCorner>
      <TileWidth>32</TileWidth><TileHeight>24</TileHeight><MatrixWidth>1</MatrixWidth><MatrixHeight>1</MatrixHeight></TileMatrix></TileMatrixSet></Contents></Capabilities>'''.encode()


def respond(handler, route, count):
    pairs = parse_qsl(urlsplit(handler.path).query, keep_blank_values=True)
    params = {key.upper(): value for key, value in pairs}
    if len(params) != len(pairs):
        handler.respond(400, b"duplicate field")
        return

    def data(body, content_type):
        handler.respond(200, body, {"Content-Type": content_type})

    def sample(filename, content_type="image/webp"):
        data((SAMPLES / filename).read_bytes(), content_type)

    if route == ROOT + "/wms" and params.get("SERVICE", "").upper() == "WMS" and params.get("REQUEST", "").lower() == "getcapabilities":
        data(wms_document(), "text/xml")
    elif route == ROOT + "/wms-map":
        name = params.get("LAYERS")
        if (name not in ("lossless", "lossy", "lossy-alpha") or params.get("REQUEST", "").lower() != "getmap" or params.get("FORMAT") != "image/webp"
                or params.get("CRS") != "EPSG:3857" or (params.get("WIDTH"), params.get("HEIGHT")) != ("32", "24")
                or tuple(map(float, params.get("BBOX", "").split(","))) != (0.0, 0.0, 32.0, 24.0)):
            handler.respond(400, b"wrong WebP map context")
            return
        sample(("lossless-next" if name == "lossless" and count % 2 == 0 else name) + ".webp")
    elif route == ROOT + "/wmts.xml" and not pairs:
        data(wmts_document(), "application/xml")
    elif route == ROOT + "/wmts-kvp" and (params.get("SERVICE"), params.get("REQUEST"), params.get("FORMAT"), params.get("LAYER"), params.get("STYLE"), params.get("TILEMATRIXSET"), params.get("TILEMATRIX"), params.get("TILEROW"), params.get("TILECOL")) == ("WMTS", "GetTile", "image/webp", "color", "base", "metres", "local:A", "0", "0"):
        sample("lossless.webp")
    elif unquote(route) == ROOT + "/wmts-rest/local:A/0/0.webp" and not pairs:
        sample("lossy-alpha.webp")
    elif route == ARC and params == {"F": "json"}:
        reference = {"wkid": 3857}
        extent = {"xmin": 0, "ymin": 0, "xmax": 32, "ymax": 24, "spatialReference": reference}
        result = {"mapName": "Strict mixed", "capabilities": "Map", "spatialReference": reference, "fullExtent": extent, "singleFusedMapCache": True,
                  "tileInfo": {"rows": 24, "cols": 32, "format": "MIXED", "spatialReference": reference, "origin": {"x": 0, "y": 24},
                               "lods": [{"level": 0, "resolution": 1, "scale": 3571.4285714285716}]}}
        data(json.dumps(result).encode(), "application/json")
    elif route == ARC + "/tile/0/0/0" and not pairs:
        sample("lossless.webp")  # MIXED 只准 PNG/JPEG；即使有真正 WebP 解码器也不能接受。
    elif route == ROOT + "/xyz/0/0/0/base.png" and not pairs:
        data(png(32, 24, bytes((33, 71, 107, 255)) * 32 * 24), "image/png")
    elif re.fullmatch(re.escape(ROOT) + r"/xyz/0/[01]/0/partial-ground\.png", route) and not pairs:
        data(png(32, 24, bytes((33, 71, 107, 255)) * 32 * 24), "image/png")
    elif (part := re.fullmatch(re.escape(ROOT) + r"/xyz/0/([01])/0/partial\.webp", route)) and not pairs:
        if part.group(1) == "0" and count == 1:
            sample("animation.webp")
        else:
            data((SAMPLES / "animation.webp").read_bytes()[:-11], "image/webp")
    elif (match := re.fullmatch(re.escape(ROOT) + r"/xyz/0/0/0/([a-z-]+)\.webp", route)) and not pairs:
        name = match.group(1)
        if name.startswith("exif-") and name[5:] in ("animation", "no-tag", "icc", "broken", "conflict", "uncalibrated"):
            from webp_exif_samples import sample as exif_sample
            data(exif_sample(SAMPLES, name[5:]), "image/webp")
        elif name in ("animation", "lossless", "lossy", "lossy-alpha", "small", "srgb-icc", "oriented"):
            sample(name + ".webp")
        elif name == "damaged-icc":
            container = bytearray((SAMPLES / "srgb-icc.webp").read_bytes())
            payload = container.index(b"ICCP") + 8
            assert bytes(container[payload + 36:payload + 40]) == b"acsp"
            container[payload + 36:payload + 40] = b"bad!"
            data(bytes(container), "image/webp")
        elif name == "wrong-mime":
            sample("lossless.webp", "image/png")
        elif name == "not-webp":
            data(png(32, 24, bytes((0, 0, 0, 255)) * 32 * 24), "image/webp")
        elif name == "truncated":
            data((SAMPLES / "animation.webp").read_bytes()[:-11], "image/webp")
        else:
            handler.respond(404, b"unknown sample")
    else:
        handler.respond(404, b"unknown WebP operation")
