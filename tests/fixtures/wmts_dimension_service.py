"""WMTS 单值驱动真实色片和点查；逐次核对绑定、矩阵、片内位置及斜杠编码。"""
import json
from urllib.parse import parse_qsl, unquote, urlsplit

from generate_png import png


ROOT = "/wmts-dimension-fixture/"
CASES = (("runs", "run/a", 17), ("time", "2024-01-05", 103), ("time", "current", 199))


def layer(name, key, declaration):
    return f"""<Layer><ows:Identifier>{name}</ows:Identifier><Style isDefault="true"><ows:Identifier>default</ows:Identifier></Style>
      <Format>image/png</Format><InfoFormat>application/json</InfoFormat><Dimension><ows:Identifier>{key}</ows:Identifier>{declaration}</Dimension>
      <TileMatrixSetLink><TileMatrixSet>grid</TileMatrixSet></TileMatrixSetLink>
      <ResourceURL format="image/png" resourceType="tile" template="{ROOT}tile/{name}/{{{key}}}/{{TileMatrix}}/{{TileRow}}/{{TileCol}}"/>
      <ResourceURL format="application/json" resourceType="FeatureInfo" template="{ROOT}info/{name}/{{{key}}}/{{TileMatrix}}/{{TileRow}}/{{TileCol}}/{{I}}/{{J}}"/></Layer>"""


def catalog():
    operations = "".join(f'<ows:Operation name="{name}"><ows:DCP><ows:HTTP><ows:Get xlink:href="{ROOT}kvp/{path}"/></ows:HTTP></ows:DCP></ows:Operation>'
                         for name, path in (("GetTile", "map"), ("GetFeatureInfo", "info")))
    return (f'<Capabilities xmlns="http://www.opengis.net/wmts/1.0" xmlns:ows="http://www.opengis.net/ows/1.1" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.0.0">'
            f'<ows:OperationsMetadata>{operations}</ows:OperationsMetadata><Contents>' +
            layer("runs", "Run", "<Default>run/b</Default><Value>run/a</Value><Value>run/b</Value>") +
            layer("time", "Time", "<ows:UOM>ISO8601</ows:UOM><Default>2024-01-03</Default><Current>true</Current><Value>2024-01-01/2024-01-09/P2D</Value>") +
            "<TileMatrixSet><ows:Identifier>grid</ows:Identifier><ows:SupportedCRS>EPSG:3857</ows:SupportedCRS><TileMatrix><ows:Identifier>0</ows:Identifier>"
            "<ScaleDenominator>3571.4285714285716</ScaleDenominator><TopLeftCorner>0 4</TopLeftCorner><TileWidth>4</TileWidth><TileHeight>4</TileHeight>"
            "<MatrixWidth>1</MatrixWidth><MatrixHeight>1</MatrixHeight></TileMatrix></TileMatrixSet></Contents></Capabilities>").encode()


def operation(route, pairs):
    relative = route[len(ROOT):]
    if relative in ("kvp/map", "kvp/info"):
        query = dict(pairs)
        info = relative == "kvp/info"
        name = query.get("LAYER", "")
        key = "Run" if name == "runs" else "Time"
        value = query.get(key, "")
        expected = {"SERVICE": "WMTS", "VERSION": "1.0.0", "REQUEST": "GetFeatureInfo" if info else "GetTile", "LAYER": name, "STYLE": "default",
                    "FORMAT": "image/png", "TILEMATRIXSET": "grid", "TILEMATRIX": "0", "TILEROW": "0", "TILECOL": "0", key: value}
        if info:
            expected.update({"INFOFORMAT": "application/json", "I": "2", "J": "1"})
        if len(query) != len(pairs) or query != expected:
            raise ValueError("wrong KVP parameters or tile/point context")
        binding = "KVP"
    else:
        fields = relative.split("/")
        info = fields[0] == "info"
        if pairs or fields[0] not in ("tile", "info") or len(fields) != (8 if info else 6) or fields[3:6] != ["0", "0", "0"] or (info and fields[6:] != ["2", "1"]):
            raise ValueError("wrong REST resource or point context")
        name, value = fields[1], unquote(fields[2])
        binding = "REST"
    red = next((color for layer_name, member, color in CASES if (layer_name, member) == (name, value)), None)
    if red is None:
        raise ValueError("request contains a member that should have been rejected")
    return binding, info, name, value, red


def respond(handler, _owner, route, _count):
    request = urlsplit(handler.path)
    pairs = parse_qsl(request.query, keep_blank_values=True)
    if route == ROOT + "catalog" and not pairs:
        handler.respond(200, catalog(), {"Content-Type": "text/xml"})
        return
    try:
        _, info, _, value, red = operation(route, pairs)
        if value == "run/a" and "run%2Fa" not in handler.path:
            raise ValueError("slash was not encoded as a single component")
    except ValueError:
        handler.respond(400, b"wrong WMTS dimension or map context")
        return
    if info:
        body = json.dumps({"type": "Feature", "id": value, "geometry": None, "properties": {"matched": value}}).encode()
        handler.respond(200, body, {"Content-Type": "application/json"})
    else:
        handler.respond(200, png(4, 4, bytes((red, 32, 61, 255)) * 16), {"Content-Type": "image/png"})


def verify(rows):
    """验证真实接收的 1 次目录、6 次取图、6 次点选；不能让额外或非法请求躲在成功计数中。"""
    visits = [row for row in rows if row["route"].startswith(ROOT)]
    if len(visits) != 13 or visits[0]["route"] != ROOT + "catalog" or visits[0].get("query"):
        raise AssertionError(f"expected one catalog and twelve operations, received {len(visits)}")
    observed = [operation(row["route"], row["query"])[:4] for row in visits[1:]]
    expected = [(binding, info, name, value) for binding in ("KVP", "REST") for name, value, _ in CASES for info in (False, True)]
    if observed != expected:
        raise AssertionError(f"unexpected WMTS dimension operation sequence: {observed}")
    return len(visits)
