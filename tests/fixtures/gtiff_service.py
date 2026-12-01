"""TIFF 服务：区分服务请求格网、实际回图格网与文件内外边界，不用被测 GDAL 计算预言。"""
import json
import re
from urllib.parse import parse_qsl, unquote, urlsplit

from generate_gtiff_samples import HEIGHT, WIDTH, sample
from generate_png import png

ROOT = "/gtiff-fixture"
IMAGE = ROOT + "/arcgis/rest/services/Geo/Calibrated/ImageServer"


def wms():
    return f'''<WMS_Capabilities xmlns="http://www.opengis.net/wms" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.3.0">
      <Service><Name>WMS</Name><Title>TIFF registration</Title></Service><Capability><Request>
      <GetCapabilities><Format>text/xml</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{ROOT}/wms"/></Get></HTTP></DCPType></GetCapabilities>
      <GetMap><Format>image/tiff</Format><Format>image/png</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{ROOT}/wms-map"/></Get></HTTP></DCPType></GetMap>
      <GetFeatureInfo><Format>application/json</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{ROOT}/wms-info"/></Get></HTTP></DCPType></GetFeatureInfo></Request>
      <Layer><Title>Rendered previews</Title><CRS>EPSG:3857</CRS><BoundingBox CRS="EPSG:3857" minx="0" miny="0" maxx="32" maxy="24"/>
      <Layer queryable="1"><Name>registered</Name><Title>Registered rendered image</Title></Layer></Layer></Capability></WMS_Capabilities>'''.encode()


def wmts():
    return f'''<Capabilities xmlns="http://www.opengis.net/wmts/1.0" xmlns:ows="http://www.opengis.net/ows/1.1" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.0.0">
      <ows:OperationsMetadata><ows:Operation name="GetTile"><ows:DCP><ows:HTTP><ows:Get xlink:href="{ROOT}/wmts-kvp"/></ows:HTTP></ows:DCP></ows:Operation></ows:OperationsMetadata>
      <Contents><Layer><ows:Title>TIFF palettes and greys</ows:Title><ows:Identifier>raster</ows:Identifier><Style isDefault="true"><ows:Identifier>base</ows:Identifier></Style>
      <Format>image/tiff</Format><TileMatrixSetLink><TileMatrixSet>metres</TileMatrixSet></TileMatrixSetLink>
      <ResourceURL format="image/tiff" resourceType="tile" template="{ROOT}/wmts-rest/{{TileMatrix}}/{{TileRow}}/{{TileCol}}.tif"/></Layer>
      <TileMatrixSet><ows:Identifier>metres</ows:Identifier><ows:SupportedCRS>urn:ogc:def:crs:EPSG::3857</ows:SupportedCRS><TileMatrix><ows:Identifier>metre:A</ows:Identifier>
      <ScaleDenominator>3571.4285714285716</ScaleDenominator><TopLeftCorner>0 24</TopLeftCorner><TileWidth>32</TileWidth><TileHeight>24</TileHeight>
      <MatrixWidth>1</MatrixWidth><MatrixHeight>1</MatrixHeight></TileMatrix></TileMatrixSet></Contents></Capabilities>'''.encode()


def respond(handler, route, count):
    pairs = parse_qsl(urlsplit(handler.path).query, keep_blank_values=True)
    query = {key.upper(): value for key, value in pairs}
    if len(pairs) != len(query):
        handler.respond(400, b"duplicate operation field")
        return
    def send(body, mime):
        handler.respond(200, body, {"Content-Type": mime})
    def tiff(name):
        send(sample(name), "image/tiff")
    if route == ROOT + "/wms" and query.get("SERVICE") == "WMS" and query.get("REQUEST") == "GetCapabilities":
        send(wms(), "application/xml")
        return
    if route in (ROOT + "/wms-map", ROOT + "/wms-info") and query.get("LAYERS") == "registered" and query.get("FORMAT") == "image/tiff" and query.get("CRS") == "EPSG:3857" and (query.get("WIDTH"), query.get("HEIGHT")) == ("32", "24"):
        if route.endswith("-map") and query.get("REQUEST") == "GetMap":
            tiff("area" if count % 2 else "point")
        elif route.endswith("-info") and query.get("REQUEST") == "GetFeatureInfo" and query.get("QUERY_LAYERS") == "registered" and (query.get("I"), query.get("J")) == ("11", "9"):
            send(json.dumps({"type": "FeatureCollection", "features": [{"type": "Feature", "geometry": None, "id": "registered:11:9", "properties": {"format": query["FORMAT"]}}]}).encode(), "application/json")
        else:
            handler.respond(400, b"wrong TIFF map query")
        return
    if route == ROOT + "/wmts.xml" and not pairs:
        send(wmts(), "text/xml")
        return
    if route == ROOT + "/wmts-kvp" and (query.get("SERVICE"), query.get("REQUEST"), query.get("LAYER"), query.get("STYLE"), query.get("FORMAT"), query.get("TILEMATRIXSET"), query.get("TILEMATRIX"), query.get("TILEROW"), query.get("TILECOL")) == ("WMTS", "GetTile", "raster", "base", "image/tiff", "metres", "metre:A", "0", "0"):
        tiff("palette")
        return
    if unquote(route) == ROOT + "/wmts-rest/metre:A/0/0.tif" and not pairs:
        tiff("gray16")
        return
    if route == ROOT + "/xyz/0/0/0/ground.png" and not pairs:
        send(png(WIDTH, HEIGHT, bytes((33, 71, 107, 255)) * WIDTH * HEIGHT), "image/png")
        return
    tile = re.fullmatch(re.escape(ROOT) + r"/xyz/0/0/0/(native|plain|area|point|near|over|east-half|west-half|wrong-crs|multi|associated|mask)\.tif", route)
    if tile and not pairs:
        variant = tile.group(1)
        tiff(("area", "east-half", "multi")[(count - 1) % 3] if variant == "native" else variant)
        return
    extent = {"xmin": 0, "ymin": 0, "xmax": WIDTH, "ymax": HEIGHT, "spatialReference": {"wkid": 3857}}
    mode = query.get("CASE", "match")
    if route == IMAGE and query.get("F") == "json" and mode in ("match", "wrong", "desktop-jpeg"):
        send(json.dumps({"currentVersion": 11.3, "name": "Calibrated raster", "capabilities": "Image,Metadata",
                         "extent": extent, "spatialReference": {"wkid": 3857}, "supportedImageFormatTypes": "TIFF,PNG",
                         "maxImageWidth": 2048, "maxImageHeight": 2048}).encode(), "application/json")
        return
    if route == IMAGE + "/exportImage" and query.get("F") == "json" and query.get("FORMAT", "").lower() == "tiff":
        native = mode == "desktop-jpeg"
        size_ok = bool(re.fullmatch(r"[1-9]\d{0,3},[1-9]\d{0,3}", query.get("SIZE", ""))) if native else query.get("SIZE") == "32,24"
        if (mode not in ("match", "wrong", "desktop-jpeg") or not size_ok or query.get("BBOXSR") != "3857" or query.get("IMAGESR") != "3857"
                or query.get("ADJUSTASPECTRATIO") != "true" or "DPI" in query or "LAYERS" in query):
            handler.respond(400, b"wrong TIFF export grid")
            return
        compression = query.get("COMPRESSION", "").upper()
        quality = query.get("COMPRESSIONQUALITY")
        if compression == "JPEG" and quality in ("0", "100") and mode in ("match", "desktop-jpeg"):
            variant, size = "export-jpeg" + quality, (64, 32)
        elif not native and compression in ("", "NONE", "LZ77") and quality is None:
            variant = ("export-" + mode) if not compression else "export-" + compression.lower()
            size = (34, 24)
            extent.update(xmin=-1, xmax=33)
        else:
            handler.respond(400, b"unsupported TIFF compression or quality in fixture")
            return
        send(json.dumps({"href": ROOT + f"/ref/{count}/{variant}.tif", "extent": extent, "width": size[0], "height": size[1]}).encode(), "application/json")
        return
    body = re.fullmatch(re.escape(ROOT) + r"/ref/[1-9]\d*/(export-match|export-wrong|export-none|export-lz77|export-jpeg0|export-jpeg100)\.tif", route)
    if body and not pairs:
        tiff(body.group(1))
        return
    handler.respond(404, b"unknown GTiff operation")
