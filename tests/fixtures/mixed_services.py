"""同一 EPSG:3857 地图的四个独立匿名服务。只做普通地图 I/O；受控失败不改变配置或系统。"""
from collections import Counter
import json
import math
from pathlib import Path
from urllib.parse import parse_qsl, urlsplit
import uuid

from generate_png import png

ROOT = "/mixed-fixture"
ARC = ROOT + "/arc/rest/services/Mixed/MapServer"
CRS_ROOT = "/mixed-crs-fixture"
XYZ_COLOR = (32, 72, 108, 255)
WMTS_COLOR = (240, 192, 63, 255)
ARC_COLOR = (67, 166, 97, 255)
WMS_OLD = (197, 52, 92, 255)
WMS_NEW = (226, 103, 54, 255)
CLEAR = (0, 0, 0, 0)


def make_connections(origin):
    def entry(protocol, name, address):
        return {"id": str(uuid.uuid4()), "protocol": protocol, "name": name, "url": origin + address, "preferredVersion": "1.3.0",
                "allowHttp": False, "crsAliases": []}
    base = entry("xyz", "四源底图", ROOT + "/xyz/{z}/{x}/{y}.png")
    base["xyzProfile"] = {"kind": "regional", "crs": {"dialect": 0, "text": "EPSG:3857"}, "origin": [0, 24], "tileSize": [32, 24],
                          "pixelRatio": 1, "format": "image/png", "subdomains": [], "constants": [], "attribution": "", "attributionUrl": "",
                          "levels": [{"z": 0, "resolution": 1, "columns": 1, "rows": 1, "limits": [0, 0, 0, 0]}], "displayBounds": [0, 0, 32, 24]}
    return [base, entry("wmts", "四源 WMTS", ROOT + "/wmts.xml"), entry("arcgis-rest", "四源 ArcGIS", ARC),
            entry("wms", "四源 WMS", ROOT + "/wms?SERVICE=WMS")]


def wms_document():
    def address(name):
        return f'<DCPType><HTTP><Get><OnlineResource xlink:href="{ROOT}/{name}"/></Get></HTTP></DCPType>'
    return f'''<WMS_Capabilities xmlns="http://www.opengis.net/wms" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.3.0">
      <Service><Name>WMS</Name><Title>Mixed WMS</Title></Service><Capability><Request>
      <GetMap><Format>image/png</Format>{address("wms-map")}</GetMap>
      <GetFeatureInfo><Format>application/json</Format>{address("wms-info")}</GetFeatureInfo></Request>
      <Layer queryable="1"><Title>Mixed WMS scope</Title><CRS>EPSG:3857</CRS><BoundingBox CRS="EPSG:3857" minx="0" miny="0" maxx="32" maxy="24"/>
      <Layer queryable="1"><Name>overlay</Name><Title>四源红带</Title></Layer></Layer></Capability></WMS_Capabilities>'''.encode()


def wmts_document():
    def operation(name, address):
        return f'<ows:Operation name="{name}"><ows:DCP><ows:HTTP><ows:Get xlink:href="{ROOT}/{address}"/></ows:HTTP></ows:DCP></ows:Operation>'
    return f'''<Capabilities xmlns="http://www.opengis.net/wmts/1.0" xmlns:ows="http://www.opengis.net/ows/1.1" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.0.0">
      <ows:OperationsMetadata>{operation("GetTile","wmts-tile")}{operation("GetFeatureInfo","wmts-info")}</ows:OperationsMetadata>
      <Contents><Layer><ows:Title>四源黄区</ows:Title><ows:Identifier>mask</ows:Identifier><Style isDefault="true"><ows:Identifier>base</ows:Identifier></Style>
      <Format>image/png</Format><InfoFormat>application/json</InfoFormat><TileMatrixSetLink><TileMatrixSet>local</TileMatrixSet></TileMatrixSetLink></Layer>
      <TileMatrixSet><ows:Identifier>local</ows:Identifier><ows:SupportedCRS>urn:ogc:def:crs:EPSG::3857</ows:SupportedCRS>
      <TileMatrix><ows:Identifier>full:A</ows:Identifier><ScaleDenominator>3571.4285714285716</ScaleDenominator><TopLeftCorner>0 24</TopLeftCorner>
      <TileWidth>32</TileWidth><TileHeight>24</TileHeight><MatrixWidth>1</MatrixWidth><MatrixHeight>1</MatrixHeight></TileMatrix></TileMatrixSet></Contents></Capabilities>'''.encode()


def chart(kind, box, size, current=False):
    left, bottom, right, top = box
    width, height = size
    # 由实际请求 bbox 计算世界坐标标记，平移/缩放不将图案错误地粘在窗口像素上。
    xs = [left + (x + .5) * (right-left) / width for x in range(width)]
    inside = [0 <= x < 32 for x in xs]
    wms = WMS_NEW if current else WMS_OLD
    rows = []
    cache = {}
    for row in range(height):
        y = top - (row+.5) * (top-bottom) / height
        key = (0 <= y < 24, y >= 12, y >= 9, 10 <= y < 15)
        if key not in cache:
            samples = []
            for x, valid in zip(xs, inside):
                color = CLEAR
                if key[0] and valid:
                    if kind == "xyz":
                        color = XYZ_COLOR
                    elif kind == "wmts" and x < 19 and key[1]:
                        color = WMTS_COLOR
                    elif kind == "arc" and x >= 15 and key[2]:
                        color = ARC_COLOR
                    elif kind == "wms" and 6 <= x < 26 and key[3]:
                        color = wms
                samples.extend(color)
            cache[key] = bytes(samples)
        rows.append(cache[key])
    return png(width, height, b"".join(rows))


def make_crs_connections(origin, native=False):
    connections = make_connections(origin)
    for record in connections:
        record["url"] = record["url"].replace(ROOT + "/", CRS_ROOT + "/", 1)
    return connections


def respond_crs(handler, route, count, directory):
    return respond(handler, route, count, directory, root=CRS_ROOT, change_on_third_wms=True)


def respond(handler, route, count, directory, *, root=ROOT, change_on_third_wms=False):
    work = Path(directory)
    arc = root + "/arc/rest/services/Mixed/MapServer"
    pairs = parse_qsl(urlsplit(handler.path).query, keep_blank_values=True)
    query = {k.upper(): v for k, v in pairs}
    def send(body, mime):
        handler.respond(200, body, {"Content-Type": mime})
    def reply(value):
        send(json.dumps(value, ensure_ascii=False).encode(), "application/json; charset=UTF-8")
    def fail():
        handler.respond(400, b"incorrect mixed map operation")
    def extent(box):
        return dict(zip(("xmin", "ymin", "xmax", "ymax"), box), spatialReference={"wkid": 3857})
    def feature(provider):
        reply({"type": "FeatureCollection", "features": [{"type": "Feature", "id": provider, "geometry": None, "properties": {"mixedOrigin": provider}}]})
    if len(query) != len(pairs):
        fail()
        return
    try:
        if route == root + "/xyz/0/0/0.png" and not query:
            send(chart("xyz", (0,0,32,24), (32,24)), "image/png")
        elif route == root + "/wmts.xml" and not query:
            send(wmts_document().replace(ROOT.encode(), root.encode()), "application/xml")
        elif route in (root + "/wmts-tile", root + "/wmts-info"):
            identify = route.endswith("-info")
            expected = {"REQUEST":"GetFeatureInfo" if identify else "GetTile", "SERVICE":"WMTS","VERSION":"1.0.0","LAYER":"mask","STYLE":"base","TILEMATRIXSET":"local","TILEMATRIX":"full:A","TILECOL":"0","TILEROW":"0"}
            if any(query.get(k) != v for k,v in expected.items()) or query.get("INFOFORMAT" if identify else "FORMAT") != ("application/json" if identify else "image/png"):
                fail()
            elif identify and 0 <= int(query["I"]) < 32 and 0 <= int(query["J"]) < 24:
                feature("MIX_WMTS")
            elif not identify:
                send(chart("wmts", (0,0,32,24), (32,24)), "image/png")
            else:
                fail()
        elif route == root + "/wms" and query.get("SERVICE") == "WMS" and query.get("REQUEST","").lower() == "getcapabilities":
            send(wms_document().replace(ROOT.encode(), root.encode()), "text/xml")
        elif route in (root + "/wms-map", root + "/wms-info"):
            identify = route.endswith("-info")
            if query.get("SERVICE") != "WMS" or query.get("CRS") != "EPSG:3857" or query.get("FORMAT") != "image/png" or query.get("LAYERS") != "overlay" or query.get("REQUEST") != ("GetFeatureInfo" if identify else "GetMap"):
                fail()
                return
            box = tuple(map(float, query["BBOX"].split(",")))
            size = int(query["WIDTH"]), int(query["HEIGHT"])
            if not 0 < size[0] <= 4096 or not 0 < size[1] <= 4096 or len(box)!=4 or not all(math.isfinite(v) for v in box) or not (box[0]<box[2] and box[1]<box[3]):
                fail()
            elif identify:
                if query.get("QUERY_LAYERS") == "overlay" and query.get("INFO_FORMAT") == "application/json" and 0 <= int(query["I"]) < size[0] and 0 <= int(query["J"]) < size[1]:
                    feature("MIX_WMS")
                else:
                    fail()
            elif not change_on_third_wms and (work/"mixed-fail-once.flag").exists() and not (work/"mixed-failure-served.txt").exists():
                (work/"mixed-failure-served.txt").write_text(str(count),encoding="ascii")
                send(b"<ServiceExceptionReport><ServiceException>temporarily unavailable</ServiceException></ServiceExceptionReport>","application/vnd.ogc.se_xml")
            else:
                send(chart("wms", box, size, count >= 3 if change_on_third_wms else (work/"mixed-refresh.flag").exists()), "image/png")
        elif route == arc and query == {"F":"json"}:
            reply({"currentVersion":11.3,"capabilities":"Map,Query,Data","mapName":"四源绿区","spatialReference":{"wkid":3857},
                   "fullExtent":extent((0,0,32,24)),"singleFusedMapCache":False,"maxImageWidth":4096,"maxImageHeight":4096,"supportedImageFormatTypes":"PNG32",
                   "layers":[{"id":7,"name":"绿色覆盖","parentLayerId":-1,"defaultVisibility":True,"subLayerIds":None}]})
        elif route == arc + "/export":
            if query.get("F") != "json" or query.get("FORMAT") != "png32" or query.get("BBOXSR")!="3857" or query.get("IMAGESR")!="3857" or query.get("TRANSPARENT")!="true":
                fail()
                return
            box = tuple(map(float,query["BBOX"].split(","))); size = tuple(map(int,query["SIZE"].split(",")))
            if len(size)!=2 or not all(0 < v <= 4096 for v in size) or len(box)!=4 or not all(math.isfinite(v) for v in box) or not (box[0]<box[2] and box[1]<box[3]):
                fail()
                return
            # 地址只含本次可核对的序号、格网和非秘密参数，引用不引入第二次选择。
            href = root + "/image/" + str(count) + ".png?box=" + ",".join(str(v) for v in box) + "&size=" + ",".join(str(v) for v in size)
            reply({"href":href,"width":size[0],"height":size[1],"extent":extent(box)})
        elif route.startswith(root + "/image/") and route.endswith(".png"):
            box = tuple(map(float,query["BOX"].split(",")));size = tuple(map(int,query["SIZE"].split(",")))
            if len(size)!=2 or not all(0<v<=4096 for v in size) or len(box)!=4 or not all(math.isfinite(v) for v in box):
                fail()
                return
            send(chart("arc",box,size), "image/png")
        elif route == arc + "/identify" and query.get("F")=="json" and query.get("SR")=="3857" and all(k in query for k in ("GEOMETRY","MAPEXTENT","IMAGEDISPLAY")):
            reply({"results":[{"layerId":7,"layerName":"绿色覆盖","attributes":{"mixedOrigin":"MIX_ARCGIS"}}]})
        else:
            fail()
    except (ValueError,KeyError,OverflowError):
        fail()


def _verify_crs_requests(rows, *, native=False):
    paths = Counter(row["route"] for row in rows)
    prefix = CRS_ROOT
    arc = prefix + "/arc/rest/services/Mixed/MapServer"
    exports = 4 if native else 3
    expected = Counter({prefix + "/xyz/0/0/0.png": 6 if native else 3, prefix + "/wmts-tile": 5 if native else 3,
                        prefix + "/wmts.xml": 1, prefix + "/wms": 1, prefix + "/wms-map": 3, arc: 1, arc + "/export": exports})
    for ordinal in range(1, exports + 1):
        expected[prefix + f"/image/{ordinal}.png"] = 1
    if paths != expected:
        raise RuntimeError("四层两套画布的请求集合不同：" + repr(paths - expected) + "；缺少：" + repr(expected - paths))
    query_rows = lambda path: [{key.upper(): value for key, value in row["query"]} for row in rows if row["route"] == path]
    maps = query_rows(prefix + "/wms-map")
    dynamic = query_rows(arc + "/export")
    if any(entry.get("CRS") != "EPSG:3857" or entry.get("LAYERS") != "overlay" or entry.get("FORMAT") != "image/png" for entry in maps):
        raise RuntimeError("画布切换后 WMS 请求误换成显示 CRS 或选择")
    if any(entry.get("BBOXSR") != "3857" or entry.get("IMAGESR") != "3857" for entry in dynamic):
        raise RuntimeError("画布切换后 ArcGIS 请求没有保持原始制图 CRS")
    if not native:
        def box(entry):
            return tuple(map(float, entry["BBOX"].split(",")))
        if not all(math.isclose(a, b, abs_tol=1e-8) for a, b in zip(box(maps[0]), (0, 0, 32, 24))):
            raise RuntimeError("SDK 初始直接地图源 grid 不等于已知 32×24 米制图样")
        for index in (1, 2):
            left, bottom, right, top = box(maps[index])
            if not (left <= 0.01 and bottom <= 0.01 and right >= 31.99 and top >= 23.99) or not all(math.isclose(a, b, abs_tol=1e-8) for a, b in zip(box(maps[index]), box(dynamic[index]))):
                raise RuntimeError("以度为目标的画布没有产生覆盖四源数据的米制 WMS 和 ArcGIS 请求")
    if (maps[-1]["BBOX"], maps[-1]["WIDTH"], maps[-1]["HEIGHT"]) != (maps[-2]["BBOX"], maps[-2]["WIDTH"], maps[-2]["HEIGHT"]) or (dynamic[-1]["BBOX"], dynamic[-1]["SIZE"]) != (dynamic[-2]["BBOX"], dynamic[-2]["SIZE"]):
        raise RuntimeError("刷新本应使用切换后的同一画布，不应再次移动或重设源范围")
    for entry in query_rows(prefix + "/wmts-tile"):
        if [entry.get(key) for key in ("TILEMATRIXSET", "TILEMATRIX", "TILECOL", "TILEROW")] != ["local", "full:A", "0", "0"]:
            raise RuntimeError("WMTS 未请求图层的实际源矩阵")
    return {"requests": sum(expected.values()), "sourceCrs": "EPSG:3857", "targets": ["EPSG:3857", "EPSG:4326", "EPSG:4326"],
            "wmsRequests": len(maps), "arcExports": len(dynamic), "freshArcReferences": exports,
            "lastWmsSourceBounds": maps[-1]["BBOX"], "lastArcSourceBounds": dynamic[-1]["BBOX"]}


def verify_crs_sdk(rows):
    verified = _verify_crs_requests(rows)
    print(f"PASS: {verified['requests']} physical reads; original four sources before/after CRS switch and refresh; independent spatial pixels and retained frames", flush=True)
    return verified


def verify_crs_native(rows, work):
    verified = _verify_crs_requests(rows, native=True)
    work = Path(work)
    observation = json.loads((work / "mixed-crs-ui.json").read_text(encoding="utf-8-sig"))
    if observation != {"initial": "EPSG:3857", "switched": "EPSG:4326", "refreshed": "EPSG:4326", "visibleLayers": 4, "sampleCountPerChart": 5}:
        raise RuntimeError("原生窗口 CRS、图层身份或非中心像元观测不匹配")
    for stage in ("04-3857", "05-4326", "06-4326-refresh"):
        if not (work / (stage + ".png")).is_file():
            raise RuntimeError("原生受控场景缺少实际地图画面的采样回执")
    return dict(verified, observed=observation)


def verify_native(rows, work):
    counts = Counter(row["route"] for row in rows)
    evidence = json.loads((Path(work)/"mixed-ui.json").read_text(encoding="utf-8-sig"))
    if any(not evidence.get(item) for item in ("allLayers", "visibility", "order", "identify", "xyzNoIdentify", "zoom", "pan", "freshPixels", "partial", "retry")):
        raise RuntimeError("四源工作台缺少实际原生交互证据")
    if not all(counts[path] >= 1 for path in (ROOT+"/wms", ROOT+"/wms-map", ROOT+"/wmts.xml", ROOT+"/wmts-tile", ROOT+"/xyz/0/0/0.png", ARC, ARC+"/export")):
        raise RuntimeError("未向四个实际栅格来源读图")
    maps = [dict((k.upper(),v) for k,v in r["query"]) for r in rows if r["route"]==ROOT+"/wms-map"]
    if len({q["BBOX"] for q in maps}) < 3:
        raise RuntimeError("平移/缩放没有实际改变服务视野")
    ordinals = [int(x) for x in (Path(work)/"mixed-navigation-ordinals.txt").read_text(encoding="ascii").split(",")]
    if len(ordinals)!=4 or not all(1 <= x <= len(maps) for x in ordinals) or ordinals[0]>=ordinals[1] or ordinals[2]>=ordinals[3]:
        raise RuntimeError("导航的实际 WMS 请求序号不完整")
    def view(ordinal):
        left,bottom,right,top = map(float,maps[ordinal-1]["BBOX"].split(","))
        return ((left+right)/2,(bottom+top)/2,right-left,top-bottom)
    z0,z1,p0,p1=map(view,ordinals)
    if not (z1[2]<z0[2]*.95 and z1[3]<z0[3]*.95 and math.isclose(p1[2],p0[2],rel_tol=1e-7) and math.isclose(p1[3],p0[3],rel_tol=1e-7)
            and math.hypot(p1[0]-p0[0],p1[1]-p0[1])>.01):
        raise RuntimeError("地图请求没有验证到单独的缩放与等比例平移")
    def from_query(path):
        return [dict((k.upper(),v) for k,v in item["query"]) for item in rows if item["route"]==path]
    def displayed_before(info_path, drawing_path):
        at = next(index for index,row in enumerate(rows) if row["route"]==info_path)
        last = next((row for row in reversed(rows[:at]) if row["route"]==drawing_path), None)
        if last is None:
            raise RuntimeError("点查之前没有该来源的物理出图：" + drawing_path)
        return {key.upper():value for key,value in last["query"]}
    for path in (ROOT+"/wms-info",ROOT+"/wmts-info",ARC+"/identify"):
        if counts[path]!=1:
            raise RuntimeError("不应为纯 XYZ 或重放多发点查：" + path)
    wms = from_query(ROOT+"/wms-info")[0]
    displayed = displayed_before(ROOT+"/wms-info", ROOT+"/wms-map")
    if any(displayed.get(k)!=wms.get(k) for k in ("BBOX","WIDTH","HEIGHT","LAYERS","FORMAT","CRS")):
        raise RuntimeError("WMS 点查不是已显示的地图上下文")
    tile = from_query(ROOT+"/wmts-info")[0]
    displayed_tile = displayed_before(ROOT+"/wmts-info", ROOT+"/wmts-tile")
    if tile["TILEMATRIX"]!="full:A" or any(displayed_tile.get(k)!=tile.get(k) for k in ("LAYER","STYLE","TILEMATRIXSET","TILEMATRIX","TILECOL","TILEROW")) or not (0<=int(tile["I"])<32 and 0<=int(tile["J"])<24):
        raise RuntimeError("WMTS 点查未定位真实瓦片")
    arc = from_query(ARC+"/identify")[0]
    exported = displayed_before(ARC+"/identify", ARC+"/export")
    bbox = tuple(map(float,arc["MAPEXTENT"].split(",")))
    if len(bbox)!=4 or not all(abs(a-b)<1e-7 for a,b in zip(bbox,map(float,exported["BBOX"].split(",")))) or exported["SIZE"]!=",".join(arc["IMAGEDISPLAY"].split(",")[:2]):
        raise RuntimeError("ArcGIS 点查并非来源导出的实际格网")
    west,south,east,north=map(float,wms["BBOX"].split(","))
    wms_point=(west+(east-west)*(int(wms["I"])+.5)/int(wms["WIDTH"]), north-(north-south)*(int(wms["J"])+.5)/int(wms["HEIGHT"]))
    tile_point=(int(tile["I"])+.5, 24-int(tile["J"])-.5)
    arc_point=tuple(map(float,arc["GEOMETRY"].split(",")))
    # WMS 首次点查会打开结果面板并改变窗口绘图区；每次均应落在各自有色标记及相同两源像元邻域，不能强行等同屏幕坐标。
    if (len(arc_point)!=2 or not (6<=wms_point[0]<26 and 10<=wms_point[1]<15 and 0<=tile_point[0]<19 and 12<=tile_point[1]<24 and 15<=arc_point[0]<32 and 9<=arc_point[1]<24)
            or any(math.hypot(point[0]-arc_point[0],point[1]-arc_point[1])>2 for point in (wms_point,tile_point))):
        raise RuntimeError("三个点查没有对应到实测有色区域的共同邻域")
    ordinal = int((Path(work)/"mixed-failure-served.txt").read_text(encoding="ascii"))
    if ordinal >= counts[ROOT+"/wms-map"]:
        raise RuntimeError("受控失败后没有新的 WMS 请求")
    return {"mixedWorkbench":evidence,"fourAnonymousRasterSources":True,"wmsMapRequests":len(maps),"differentWmsViews":len({q["BBOX"] for q in maps}),
            "queryableOrigins":["MIX_WMS","MIX_WMTS","MIX_ARCGIS"], "failureWmsOrdinal":ordinal, "wmtsTilePixel":[int(tile["I"]),int(tile["J"])],
            "zoomScale":[z0[2],z1[2]], "panSourceOffset":[p1[0]-p0[0],p1[1]-p0[1]], "identifyPoints":[wms_point,tile_point,arc_point]}
