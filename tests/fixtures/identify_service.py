"""受控 WMS 点选：只接受对应服务真实发过的 GetMap 参数，响应回显片内坐标。"""
import json
from pathlib import Path


def capabilities(kind, content):
    if "identify" not in kind:
        return content
    if "111" in kind:
        content = (Path(__file__).parent / "wms/capabilities-111.xml").read_bytes().replace(b"<Layer>", b'<Layer queryable="1">', 1)
    if kind in ("identify-dpi-fixed", "identify-dpi-conflict", "identify-dpi-duplicate"):
        value = {"identify-dpi-fixed": "DPI%3A144", "identify-dpi-conflict": "dpi%3A96", "identify-dpi-duplicate": "dpi%3A144&amp;format_options=dpi%3A144"}[kind]
        content = content.replace(b"map?deployment=fixture%2Bbase", b"map?deployment=fixture%2Bbase&amp;FoRmAt_OpTiOnS=" + value.encode())
    if kind.startswith("identify-dimensions"):
        legacy = "111" in kind
        if legacy:
            content = content.replace(b'<Dimension name="time" units="ISO8601"/>', b'').replace(b'<Extent name="time" default="2026-01-01">2026-01-01,2026-02-01</Extent>', b'')
        declarations = ""
        for name, units, default, domain in (("time", "ISO8601", "", "2026-01-01/2026-01-03/P1D"), ("Elevation", "m", ' default="100"', "50/150/50"), ("Scenario", "unit", "", "base,Run + A")):
            if kind.endswith("nearest"):
                default += ' nearestValue="1"' if name == "Elevation" else ' current="1"' if name == "time" else ''
            declaration = f'<Dimension name="{name}" units="{units}"'
            declarations += (declaration + f'/><Extent name="{name}"{default}>{domain}</Extent>' if legacy else declaration + f'{default}>{domain}</Dimension>')
        content = content.replace(b"<Name>parent</Name>", b"<Name>parent</Name>" + declarations.encode())
    formats = ("application/json", "application/geo+json", "application/vnd.ogc.gml/3.1.1", "application/vnd.ogc.gml", "text/plain", "text/html")
    tags = "".join(f"<Format>{item}</Format>" for item in formats)
    operation = f'<GetFeatureInfo>{tags}<DCPType><HTTP><Get><OnlineResource xmlns:x="http://www.w3.org/1999/xlink" x:href="info?tenant=fixture"/></Get></HTTP></DCPType></GetFeatureInfo>'
    if "ambiguous" in kind:
        operation += operation.replace("info?tenant=fixture", "other")
    return content.replace(b"</Request>", operation.encode() + b"</Request>")


def answer(handler, route, parameters, maps):
    kind = route.split("/")[2]
    modern = parameters.get("VERSION") == "1.3.0"
    column = parameters.get("I" if modern else "X", "")
    row = parameters.get("J" if modern else "Y", "")
    context = {key: value for key, value in parameters.items() if key not in ("REQUEST", "I", "J", "X", "Y", "INFO_FORMAT", "QUERY_LAYERS", "tenant")}
    if not (any({key: value for key, value in item.items() if key not in ("REQUEST", "deployment")} == context for item in maps)
            and parameters.get("REQUEST") == "GetFeatureInfo" and parameters.get("tenant") == "fixture"
            and parameters.get("QUERY_LAYERS") == parameters.get("LAYERS") and column.isdigit() and row.isdigit()
            and int(column) < int(parameters["WIDTH"]) and int(row) < int(parameters["HEIGHT"])):
        handler.respond(400, b"context mismatch")
        return
    mime = parameters["INFO_FORMAT"]
    record = {"type": "Feature", "geometry": None, "id": f"{column}:{row}", "properties": {"name": "中文", "empty": "", "missingValue": None, "large": 9007199254740993, "nested": [True, None]}}
    if kind.startswith("identify-dpi"):
        record["properties"]["serviceDpi"] = parameters.get("FORMAT_OPTIONS", "none")
    if "large-body" in kind:
        body = b" " * 16384
    elif "broken" in kind:
        body = b'{"broken":'
    elif "exception" in kind:
        mime, body = "application/vnd.ogc.se_xml", b"<ServiceExceptionReport><ServiceException/></ServiceExceptionReport>"
    elif "bad-encoding" in kind:
        body = b"\xc3\x28"
    elif "doctype" in kind:
        body = b'<!DOCTYPE sample><sample/>'
    elif "html-login" in kind:
        mime, body = "text/html", b"<html>fixture</html>"
    elif "duplicate" in kind:
        body = b'{"a":null,"a":true}'
    elif "unknown" in kind:
        body = b'{"other":[]}'
    elif mime.startswith("text/html"):
        body = b'<b>literal only</b>'
    elif mime.startswith("text/plain"):
        body = f"pixel={column}:{row}".encode()
    elif "gml" in mime:
        body = b'<wfs:FeatureCollection xmlns:wfs="http://www.opengis.net/wfs" xmlns:gml="http://www.opengis.net/gml" xmlns:f="urn:fixture"><gml:featureMember><f:road fid="road.1"><f:code>002</f:code></f:road></gml:featureMember></wfs:FeatureCollection>'
    else:
        body = json.dumps({"type": "FeatureCollection", "features": [] if "empty" in kind else [record]}, ensure_ascii=False).encode()
    handler.respond(200, body, {"Content-Type": mime + "; charset=UTF-8"})
