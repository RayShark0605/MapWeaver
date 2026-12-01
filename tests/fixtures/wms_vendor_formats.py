"""WMS 的原始 FORMAT 与返回编码是两件事；用调色板透明图及独立有损图检验两代和点查。"""
from collections import Counter
import json
from pathlib import Path
from urllib.parse import parse_qsl, urlsplit

from generate_png import png


ROOT = "/wms-format-fixture/"
FORMATS = {
    "palette": "image/png8", "mixed": "image/vnd.jpeg-png", "mixed8": "image/vnd.jpeg-png8",
    "png8-jpeg": "image/png8", "mixed-gif": "image/vnd.jpeg-png", "mislabeled": "image/vnd.jpeg-png8",
    "exception": "image/vnd.jpeg-png", "not-a-mime": "image/vnd.jpeg-png8",
}
WIDTH, HEIGHT = 64, 32
INDEXED = png(WIDTH, HEIGHT, (bytes(WIDTH // 2) + bytes([1]) * (WIDTH // 2)) * HEIGHT, color_type=3,
              before=[(b"PLTE", bytes([30,121,183,188,62,109])), (b"tRNS", bytes([255,128]))])


def respond(handler, route, count):
    parts = route.removeprefix(ROOT).split("/")
    kind = parts[0]
    pairs = parse_qsl(urlsplit(handler.path).query, keep_blank_values=True)
    query = {key.upper():value for key,value in pairs}
    if kind not in FORMATS or len(query) != len(pairs) or len(parts)>2:
        handler.respond(400,b"unknown WMS format case")
        return
    def send(body, mime):
        handler.respond(200, body, {"Content-Type":mime})
    token = FORMATS[kind]
    if len(parts)==1 and query.get("REQUEST","").lower()=="getcapabilities" and query.get("SERVICE","").upper()=="WMS":
        address = ROOT + kind
        document = f'''<WMS_Capabilities xmlns="http://www.opengis.net/wms" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.3.0">
          <Service><Name>WMS</Name><Title>WMS format fixture</Title></Service><Capability><Request>
          <GetMap><Format>{token}</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{address}/map"/></Get></HTTP></DCPType></GetMap>
          <GetFeatureInfo><Format>application/json</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{address}/info"/></Get></HTTP></DCPType></GetFeatureInfo></Request>
          <Layer><Title>Format layers</Title><CRS>EPSG:3857</CRS><BoundingBox CRS="EPSG:3857" minx="0" miny="0" maxx="64" maxy="32"/>
          <Layer queryable="1" noSubsets="1" fixedWidth="64" fixedHeight="32"><Name>chart</Name><Title>格式图</Title></Layer></Layer></Capability></WMS_Capabilities>'''
        send(document.encode(),"text/xml")
        return
    if len(parts)!=2 or parts[1] not in ("map","info"):
        handler.respond(400,b"unknown operation")
        return
    info = parts[1]=="info"
    expected={"SERVICE":"WMS","REQUEST":"GetFeatureInfo" if info else "GetMap","VERSION":"1.3.0","LAYERS":"chart","STYLES":"",
              "FORMAT":token,"CRS":"EPSG:3857","WIDTH":"64","HEIGHT":"32","TRANSPARENT":"TRUE"}
    if any(query.get(key)!=value for key,value in expected.items()) or tuple(map(float,query.get("BBOX","").split(","))) != (0,0,64,32):
        handler.respond(400,b"wrong WMS selection or changed map context")
        return
    if info:
        if query.get("INFO_FORMAT")!="application/json" or query.get("QUERY_LAYERS")!="chart" or not 0 <= int(query["I"]) < WIDTH or not 0 <= int(query["J"]) < HEIGHT:
            handler.respond(400,b"incorrect GetFeatureInfo context")
            return
        marker = token + ":" + query["I"] + ":" + query["J"]
        send(json.dumps({"type":"FeatureCollection", "features":[{"type":"Feature", "id":marker, "geometry":None, "properties":{"sourceFormat":token}}]}).encode(),"application/json")
        return
    jpeg = Path(__file__).with_name("jpeg") / "arcgis-quality-75.jpg"
    if kind=="png8-jpeg" or (kind=="mixed" and count%2==0) or (kind=="mixed8" and count%2==1):
        send(jpeg.read_bytes(),"image/jpeg")
    elif kind=="mixed-gif":
        send((Path(__file__).with_name("gif_bmp") / "static87.gif").read_bytes(),"image/gif")
    elif kind=="mislabeled":
        send(jpeg.read_bytes(),"image/png")
    elif kind=="not-a-mime":
        send(INDEXED,token)
    elif kind=="exception":
        send(b"<ServiceExceptionReport><ServiceException>LayerNotDefined</ServiceException></ServiceExceptionReport>","application/vnd.ogc.se_xml")
    else:
        send(INDEXED,"image/png; mode=8bit" if kind=="palette" else "image/png")


def verify(rows):
    """与无 Qt 外部消费者互校：每一个实际查询都必须携带上一次绘图的原始格式和格网。"""
    counts = Counter(row["route"] for row in rows if row["route"].startswith(ROOT))
    expected = {ROOT+name:1 for name in FORMATS}
    expected.update({ROOT+name+"/map": 6 if name=="palette" else 2 if name in ("mixed","mixed8") else 1 for name in FORMATS})
    expected.update({ROOT+name+"/info":1 if name=="palette" else 2 for name in ("palette","mixed","mixed8")})
    if counts!=expected:
        raise AssertionError(f"WMS vendor format request counts differ: {dict(counts)}")
    latest = {}
    for row in rows:
        route = row["route"]
        if not route.startswith(ROOT) or not route.endswith(("/info","/map")):
            continue
        kind, operation = route[len(ROOT):].split("/")
        query = {key.upper():value for key,value in row["query"]}
        context = tuple(query.get(key) for key in ("VERSION","LAYERS","STYLES","CRS","BBOX","WIDTH","HEIGHT","FORMAT","TRANSPARENT"))
        if operation=="map":
            latest[kind] = context
        elif context!=latest.get(kind) or query.get("FORMAT")!=FORMATS[kind] or (query.get("I"),query.get("J"))!=("51","16"):
            raise AssertionError("GetFeatureInfo did not copy the original map selection and source pixel")
    return {"physicalRequests":sum(counts.values()), "physicalRoutes":len(counts)}


def verify_native(rows, work):
    """安装窗口只做一次选择和一次刷新，不以 GUI 请求数冒充独立 SDK 的负例。"""
    expected = {ROOT+"mixed":1, ROOT+"mixed/map":2}
    if Counter(row["route"] for row in rows)!=expected:
        raise AssertionError("WMS 安装窗口出图、刷新之外出现非预期请求")
    requests = [{key.upper():value for key,value in row["query"]} for row in rows if row["route"]==ROOT+"mixed/map"]
    if requests[0]!=requests[1] or requests[0].get("FORMAT")!=FORMATS["mixed"] or requests[0].get("TRANSPARENT")!="TRUE":
        raise AssertionError("WMS 安装窗口刷新没有保留混合输出的同一原始选择")
    lines = (Path(work)/"wms-vendor-pixels.txt").read_text(encoding="utf-8-sig").splitlines()
    if len(lines)!=2 or not lines[0].startswith("png=") or not lines[1].startswith("jpeg="):
        raise AssertionError("缺少安装窗口的 PNG/JPEG 两次采样")
    colors = [[list(map(int,rgb.split(","))) for rgb in line.split("=",1)[1].split("|")] for line in lines]
    expected_colors = [[(30,121,183),(225,191,200)],[(184,56,45),(44,161,93)]]
    for actual,reference,tolerance in zip(colors,expected_colors,(1,5)):
        if len(actual)!=2 or any(len(pair)!=3 or max(abs(a-b) for a,b in zip(pair,target))>tolerance for pair,target in zip(actual,reference)):
            raise AssertionError("WMS 原生窗口未显示预期透明合成或 JPEG 颜色")
    return {"wmsMapFormat":FORMATS["mixed"],"physicalRequests":3,"transparentPngOnWhite":colors[0],"opaqueJpeg":colors[1]}
