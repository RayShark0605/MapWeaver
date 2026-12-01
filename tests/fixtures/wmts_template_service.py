"""WMTS 多条 ResourceURL 的固定地图和点查预言；读图失败不得改走另一个地址。"""
from collections import Counter
import json
from urllib.parse import parse_qsl, urlsplit

from generate_png import png

ROOT = "/wmts-template-fixture/"
COLORS = {"kvp": (20, 110, 55), "a": (190, 40, 70), "b": (35, 80, 195), "blue": (15, 80, 212), "dynamic": (203, 142, 63)}


def _resource(role, mime, url):
    return f'<ResourceURL format="{mime}" resourceType="{role}" template="{ROOT}{url}"/>'


def _layer(name, title, styles, sets, dimensions, resources):
    return (f"<Layer><ows:Identifier>{name}</ows:Identifier><ows:Title>{title}</ows:Title>" +
            "".join(f'<Style isDefault="{str(index == 0).lower()}"><ows:Identifier>{style}</ows:Identifier></Style>' for index, style in enumerate(styles)) +
            "<Format>image/png</Format>" + ("<InfoFormat>application/json</InfoFormat>" if name == "chart" else "<InfoFormat>application/json</InfoFormat><InfoFormat>text/plain</InfoFormat>" if name == "split" else "") + dimensions +
            "".join(f"<TileMatrixSetLink><TileMatrixSet>{matrix}</TileMatrixSet></TileMatrixSetLink>" for matrix in sets) + resources + "</Layer>")


def _matrix(identifier):
    return (f"<TileMatrixSet><ows:Identifier>{identifier}</ows:Identifier><ows:SupportedCRS>EPSG:3857</ows:SupportedCRS>"
            "<TileMatrix><ows:Identifier>0</ows:Identifier><ScaleDenominator>3571.4285714285716</ScaleDenominator><TopLeftCorner>0 64</TopLeftCorner>"
            "<TileWidth>64</TileWidth><TileHeight>64</TileHeight><MatrixWidth>1</MatrixWidth><MatrixHeight>1</MatrixHeight></TileMatrix></TileMatrixSet>")


def catalog(has_kvp):
    coordinate = "{TileMatrix}/{TileRow}/{TileCol}"
    chart_resources = "".join(_resource("tile", "image/png", f"{slot}/map/{coordinate}.png") for slot in ("a", "b"))
    chart_resources += "".join(_resource("FeatureInfo", "application/json", f"{slot}/info/{coordinate}/{{I}}/{{J}}") for slot in ("a", "b"))
    dimensions = "<Dimension><ows:Identifier>Time</ows:Identifier><Default>t0</Default><Value>t0</Value><Value>t1</Value></Dimension>"
    qualified = (_resource("tile", "image/png", f"by-style/blue/grid/{coordinate}.png") +
                 _resource("tile", "image/png", f"dynamic/{{Style}}/{{TileMatrixSet}}/{{Time}}/{coordinate}.png?private_hint=fixture-only-value") +
                 _resource("tile", "image/png", f"other/{{NoSuchVariable}}/{coordinate}.png"))
    unavailable = _resource("tile", "image/png", f"fail/map/{coordinate}.png")+_resource("tile", "image/png", f"b/map/{coordinate}.png")
    ops = ""
    if has_kvp:
        ops = "<ows:OperationsMetadata>" + "".join(f'<ows:Operation name="{op}"><ows:DCP><ows:HTTP><ows:Get xlink:href="{ROOT}kvp"/></ows:HTTP></ows:DCP></ows:Operation>'
                                                  for op in ("GetTile", "GetFeatureInfo")) + "</ows:OperationsMetadata>"
    return (f'<Capabilities xmlns="http://www.opengis.net/wmts/1.0" xmlns:ows="http://www.opengis.net/ows/1.1" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.0.0">{ops}<Contents>' +
            _layer("chart", "模板地图", ("default",), ("grid",), "", chart_resources) +
            _layer("qualified", "参数模板", ("red","blue"), ("grid","other"), dimensions, qualified) +
            _layer("failure", "返回失败的模板", ("default",), ("grid",), "", unavailable) +
            _layer("split", "点查分格式", ("default",), ("grid",), "", _resource("tile", "image/png", f"a/map/{coordinate}.png") +
                   "".join(_resource("FeatureInfo", "application/json", f"{slot}/info/{coordinate}/{{I}}/{{J}}") for slot in ("a", "b")) +
                   _resource("FeatureInfo", "text/plain", f"text/info/{coordinate}/{{I}}/{{J}}")) +
            _matrix("grid") + _matrix("other") + "</Contents></Capabilities>").encode()


def respond(handler, _owner, route, _count):
    relative = route[len(ROOT):]
    pairs = parse_qsl(urlsplit(handler.path).query, keep_blank_values=True)
    if relative in ("both.xml", "rest.xml"):
        fields = {key.upper(): value.upper() for key, value in pairs}
        allowed = {"SERVICE": "WMTS", "VERSION": "1.0.0", "REQUEST": "GETCAPABILITIES"}
        if len(fields) != len(pairs) or any(allowed.get(key) != value for key, value in fields.items()):
            handler.respond(400, b"wrong capabilities parameters")
            return
        handler.respond(200, catalog(relative == "both.xml"), {"Content-Type": "text/xml"})
        return
    fields = relative.split("/")
    info = False
    if relative == "kvp":
        query = dict(pairs)
        info = query.get("REQUEST") == "GetFeatureInfo"
        expected = {"SERVICE": "WMTS", "VERSION": "1.0.0", "REQUEST": "GetFeatureInfo" if info else "GetTile", "LAYER": "chart", "STYLE": "default", "FORMAT": "image/png",
                    "TILEMATRIXSET": "grid", "TILEMATRIX": "0", "TILEROW": "0", "TILECOL": "0"}
        if info:
            expected.update({"INFOFORMAT": "application/json", "I": query.get("I",""), "J": query.get("J","")})
        if len(query) != len(pairs) or query != expected or (info and not all(query[k].isdigit() and 0 <= int(query[k]) < 64 for k in ("I","J"))):
            handler.respond(400, b"wrong KVP context")
            return
        slot = "kvp"
    elif relative == "text/info/0/0/0/7/11" and not pairs:
        handler.respond(200, b"independent-text", {"Content-Type": "text/plain; charset=utf-8"})
        return
    elif relative == "fail/map/0/0/0.png":
        handler.respond(404, b"selected resource unavailable")
        return
    elif relative == "by-style/blue/grid/0/0/0.png" and not pairs:
        slot = "blue"
    elif len(fields)==7 and fields[0]=="dynamic" and fields[1] in ("red","blue") and fields[2] in ("grid","other") and fields[3] in ("t0","t1") and fields[4:]==["0","0","0.png"] and pairs==[("private_hint","fixture-only-value")]:
        slot = "dynamic"
    elif len(fields) in (5,7) and fields[0] in ("a", "b") and not pairs:
        slot = fields[0]
        info = fields[1] == "info"
        if ((not info and fields[1:] != ["map","0","0","0.png"]) or (info and
                (len(fields)!=7 or fields[2:5]!=["0","0","0"] or not all(x.isdigit() and 0 <= int(x) < 64 for x in fields[5:])))):
            handler.respond(400, b"wrong REST context")
            return
    else:
        handler.respond(404,b"unknown WMTS template address")
        return
    if info:
        handler.respond(200, json.dumps({"type":"Feature","id":"info-"+slot,"geometry":None,"properties":{"selected":"info-"+slot}}).encode(), {"Content-Type":"application/json"})
    else:
        handler.respond(200, png(64,64,bytes((*COLORS[slot],255))*(64*64)), {"Content-Type":"image/png"})


def verify(rows):
    """请求计数由自动消费者独占的场景给出；不统计其他夹具，不能以一次中间响应代替像元/点查。"""
    own = [(row["route"][len(ROOT):],dict(row.get("query",()))) for row in rows if row["route"].startswith(ROOT)]
    expected = {"both.xml":1,"rest.xml":1,"kvp":3,"a/map/0/0/0.png":3,"b/map/0/0/0.png":2,"a/info/0/0/0/7/11":1,
                "b/info/0/0/0/7/11":1,"by-style/blue/grid/0/0/0.png":1,"dynamic/blue/grid/t1/0/0/0.png":1,"text/info/0/0/0/7/11":1,"fail/map/0/0/0.png":1}
    if Counter(route for route,_ in own) != expected:
        raise AssertionError(f"WMTS actual path counts differ: {Counter(route for route,_ in own)}")
    operations = [query.get("REQUEST") for route,query in own if route=="kvp"]
    if operations != ["GetTile","GetFeatureInfo","GetFeatureInfo"]:
        raise AssertionError(f"unexpected automatic KVP requests: {operations}")
    return len(own)
