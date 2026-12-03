"""ArcGIS 地图浏览与识别夹具；缓存与动态、目录展示、实际返回范围各有独立判据。"""

import json
import gzip
import re
from urllib.parse import parse_qsl, urlsplit

from generate_png import png


def respond(handler, route, count):
    query = dict(parse_qsl(urlsplit(handler.path).query))
    base = "/arcgis/rest/services"
    suffix = route[len(base):].strip("/")
    sr = {"wkid": 102100, "latestWkid": 3857}
    extent = {"xmin": 10, "ymin": 44, "xmax": 26, "ymax": 50, "spatialReference": sr}

    def reply(value):
        handler.respond(200, json.dumps(value, separators=(",", ":")).encode(), {"Content-Type": "application/json; charset=UTF-8"})

    def reject():
        reply({"error": {"code": 400, "message": "wrong operation context"}})

    temporal = query.get("case") == "temporal"
    # 独立数据表：没有 time 与显式 0 是不同请求。图像内容和 identify 记录使用同一份服务端选择。
    periods = {None: "default", "0": "epoch", "1577923200000": "day2", "1578009600000": "day3"}
    period = periods.get(query.get("time"))
    if "time" in query and (not temporal or period is None):
        reject()
        return

    if suffix in ("", "Raster") and query.get("f") == "json":
        reply({"currentVersion": 11.3, "folders": ["Raster"] if not suffix else [], "services": [{"name": "Raster/Study", "type": "ImageServer"}] if suffix else [{"name": "City", "type": "MapServer"}, {"name": "Roads", "type": "FeatureServer"}]})
        return
    match = re.fullmatch(r"(City/MapServer|Raster/(Study|Elevation)/ImageServer)(?:/(.*))?", suffix)
    if not match:
        reject()
        return
    service, subtype, action = match.groups()
    map_service = service == "City/MapServer"
    if not action and query.get("f") == "json":
        metadata = {"currentVersion": 11.3, "capabilities": "Map,Query,Data" if map_service else "Image,Metadata", "spatialReference": sr,
                    "fullExtent" if map_service else "extent": extent, "singleFusedMapCache": True,
                    "tileInfo": {"rows": 3, "cols": 4, "format": "PNG32", "origin": {"x": 10, "y": 50}, "spatialReference": sr, "lods": [{"level": 2, "resolution": 2}, {"level": 7, "resolution": 1}]},
                    "maxImageWidth": 4096, "maxImageHeight": 4096}
        if map_service:
            metadata.update({"mapName": "城市地图", "supportedImageFormatTypes": "PNG32,JPG", "layers": [{"id": 4, "parentLayerId": -1, "name": "交通", "subLayerIds": [19]}, {"id": 19, "parentLayerId": 4, "defaultVisibility": True, "name": "道路", "subLayerIds": None}]})
        else:
            metadata.update({"name": "像元研究", "pixelType": "U16", "bandCount": 4, "cacheType": "Elevation" if subtype == "Elevation" else "Map"})
            if subtype == "Elevation":
                metadata["tileInfo"]["format"] = "LERC"
        if query.get("case") == "conflict":
            metadata["spatialReference"] = {"wkid": 4326, "latestWkid": 3857}
        elif query.get("case") == "vertical-cache":
            metadata["tileInfo"]["spatialReference"] = {**sr, "vcsWkid": 5703}
        elif query.get("case") == "malformed-cache-reference":
            metadata["tileInfo"]["spatialReference"] = "not a spatial reference object"
        elif query.get("case") == "independent-cache-reference":
            metadata["tileInfo"]["spatialReference"] = {"wkt2": 'ENGCRS["Local cache",EDATUM["Site origin"],CS[Cartesian,2],AXIS["easting",east,ORDER[1]],AXIS["northing",north,ORDER[2]],LENGTHUNIT["metre",1]]'}
        elif query.get("case") == "vertical-service":
            metadata["spatialReference"] = {**sr, "vcsWkid": 5703}
        if temporal:
            metadata["timeInfo"] = {"timeExtent": [-1000, 1578009600000], "hasLiveData": True}
        reply(metadata)
        return
    tile = re.fullmatch(r"tile/(\d+)/(\d+)/(\d+)", action or "")
    if tile:
        if "time" in query:
            reject()
            return
        level, row, col = map(int, tile.groups())
        if level not in (2, 7) or row > (1 if level == 7 else 0) or col > (3 if level == 7 else 1) or subtype == "Elevation":
            reject()
            return
        color = bytes((30 + col * 35, 40 + row * 80, (65 if map_service else 115) + (count - 1) % 2, 255))
        handler.respond(200, png(4, 3, color * 12), {"Content-Type": "image/png"})
        return
    if action in ("export", "exportImage"):
        if query.get("case") == "quality" and not map_service and action == "exportImage":
            from arcgis_quality_service import export
            export(handler, query)
            return
        if action != ("export" if map_service else "exportImage") or query.get("f") != "json" or query.get("format") not in ("png", "png32") or query.get("bboxSR") != "3857" or query.get("imageSR") != "3857":
            reject()
            return
        allowed_dpi = ("96", "144", "192") if query.get("case") == "dpi" else ("96",)
        if map_service and (query.get("dpi") not in allowed_dpi or query.get("layers", "show:19") != "show:19" or "adjustAspectRatio" in query) or not map_service and ("layers" in query or "dpi" in query or query.get("adjustAspectRatio") != "true"):
            reject()
            return
        minimum_x, minimum_y, maximum_x, maximum_y = map(float, query["bbox"].split(","))
        width, height = map(int, query["size"].split(","))
        if not 0 < width <= 4096 or not 0 < height <= 4096:
            reject()
            return
        step_x = (maximum_x - minimum_x) / width
        # 实际图像左右各多一个像元。若按请求范围贴图，最左列/最右列的哨兵会错误出现在画面内。
        metadata = {"href": f"/arcgis-output/{'map' if map_service else 'image'}/{count}/{width+2}/{height}.png", "width": width+2, "height": height,
                    "extent": {"xmin": minimum_x-step_x, "ymin": minimum_y, "xmax": maximum_x+step_x, "ymax": maximum_y, "spatialReference": sr}}
        if temporal:
            metadata["href"] = f"/arcgis-output/{'map' if map_service else 'image'}/{period}/{count}/{width+2}/{height}.png"
        if query.get("case") == "dpi" and map_service:
            metadata["href"] = f"/arcgis-output/map/dpi{query['dpi']}/{count}/{width+2}/{height}.png"
        if hasattr(handler, "oauth_generation"):
            metadata["href"] = f"/arcgis-output/{'map' if map_service else 'image'}/auth{handler.oauth_generation}/{count}/{width+2}/{height}.png"
        fault = query.get("case")
        if fault in ("export-body", "export-gzip", "export-wire", "export-nodes", "export-depth"):
            metadata["href"] = "/arcgis-output/limited/10/6.png"
            if fault == "export-nodes":
                metadata["availableTimes"] = list(range(256))
            elif fault == "export-depth":
                properties = {"gain": 1}
                for _ in range(16):
                    properties = {"style": properties}
                metadata["properties"] = properties
            else:
                metadata["description"] = "Raster layer description. " * 48
                if fault == "export-gzip":
                    data = gzip.compress(json.dumps(metadata, separators=(",", ":")).encode())
                    handler.respond(200, data, {"Content-Type": "application/json", "Content-Encoding": "gzip"})
                    return
        elif fault == "wrong-size":
            metadata["width"] += 1
        elif fault == "missing-extent":
            del metadata["extent"]
        elif fault == "unknown-sr":
            metadata["extent"]["spatialReference"] = {"wkid": 987654321}
        elif fault == "omitted-sr":
            del metadata["extent"]["spatialReference"]
        elif fault == "error":
            reply({"error": {"code": 499, "message": "credential required"}})
            return
        elif fault == "busy":
            handler.respond(503, b"retryable HTTP status but export must not replay", {"Retry-After": "0"})
            return
        reply(metadata)
        return
    if action == "identify" and query.get("f") == "json" and query.get("geometryType") == "esriGeometryPoint" and query.get("returnGeometry") == "false":
        if "compressionQuality" in query:
            reject()
            return
        if map_service:
            if not all(key in query for key in ("geometry", "sr", "mapExtent", "imageDisplay", "tolerance", "layers")) or "pixelSize" in query:
                reject()
                return
            if hasattr(handler, "oauth_generation"):
                reply({"results": [{"layerId": 19, "layerName": "道路", "attributes": {"OBJECTID": 119, "credentialGeneration": handler.oauth_generation}}]})
                return
            if query.get("case") == "dpi":
                reply({"results": [{"layerId": 19, "layerName": "道路", "attributes": {"serviceDpi": query["imageDisplay"].split(",")[-1]}}]})
                return
            if temporal:
                reply({"results": [{"layerId": 19, "layerName": "道路", "attributes": {"OBJECTID": 119, "period": period}}]})
                return
            reply({"results": [{"layerId": 19, "layerName": "道路", "displayFieldName": "名称", "value": "桥", "attributes": {"OBJECTID": 119, "名称": "桥", "坐标": query["geometry"], "范围": query["mapExtent"], "显示": query["imageDisplay"], "层": query["layers"]}}]})
        else:
            if not all(key in query for key in ("geometry", "pixelSize")) or "imageDisplay" in query or "layers" in query:
                reject()
                return
            if temporal:
                reply({"value": period, "location": json.loads(query["geometry"])})
                return
            reply({"value": "17, 30", "properties": {"Values": [17, 30]}, "catalogItems": {"features": [{"attributes": {"OBJECTID": 31, "名称": "原始影像"}}]}, "location": json.loads(query["geometry"])})
        return
    reject()


def image(handler, route):
    if route.startswith("/arcgis-output/quality/"):
        from arcgis_quality_service import image as rendered_quality_image
        rendered_quality_image(handler, route)
        return
    match = re.fullmatch(r"/arcgis-output/(map|image)/(?:(default|epoch|day2|day3|auth[0-3]|dpi(?:96|144|192))/)?(\d+)/(\d+)/(\d+)\.png", route)
    if not match or urlsplit(handler.path).query:
        handler.respond(404, b"bad current reference")
        return
    kind = match[1]
    period = match[2]
    generation, width, height = map(int, match.groups()[2:])
    if not (0 < width <= 4098 and 0 < height <= 4096):
        handler.respond(400, b"invalid image")
        return
    green = {"default": 35, "epoch": 65, "day2": 95, "day3": 125}.get(period, 70 if kind == "map" else 140)
    if period and period.startswith("auth"):
        green = 60 + 25 * int(period[4:])
    if period and period.startswith("dpi"):
        green = int(period[3:])
    row = b"".join(bytes((245, 1, 220, 255)) if col in (0, width-1) else bytes(((col-1) % 180 + 20, green, 90 + generation % 4, 255)) for col in range(width))
    handler.respond(200, png(width, height, row * height), {"Content-Type": "image/png"})
