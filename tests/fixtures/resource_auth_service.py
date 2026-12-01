"""只识别本夹具生成的公开虚构身份；请求账本只记路由和操作，不记录认证头。"""
import json
import base64
from pathlib import Path
from urllib.parse import urlsplit, parse_qsl
from generate_png import png
from identify_service import capabilities


def respond(handler, route, owner):
    bearer = handler.headers.get("Authorization")
    key = handler.headers.get("X-Api-Key")
    basic_kind = route.split("/")[2] if route.startswith("/auth/basic-") else ""
    if route.startswith("/auth/outside/"):
        owner.record("/auth/observation/outside-with-header" if bearer or key else "/auth/observation/outside-anonymous")
        handler.respond(404, b"outside")
        return
    color = (36, 120, 170, 255) if bearer == "Bearer fixture.blue" and key is None else (180, 60, 42, 255) if key == "fixture.red" and bearer is None else None
    query_key = route.startswith("/auth/query")
    if query_key:
        raw = urlsplit(handler.path).query
        tokens = [value for name, value in parse_qsl(raw, keep_blank_values=True) if name.casefold() == "tk"]
        if bearer or key or tokens != ["map +/=中&夏"] or "tk=map%20%2B%2F%3D%E4%B8%AD%26%E5%A4%8F" not in raw:
            handler.respond(403, b"wrong key placement or encoding")
            return
        color = (70, 100, 200, 255)
    if basic_kind:
        legacy = basic_kind == "basic-legacy"
        sample = "café:été:7" if legacy else "地图:café:7"
        realm = "another" if basic_kind == "basic-wrong-realm" else "maps, east"
        challenge = f'Digest realm="ignored, here", nonce="test", Basic realm="{realm}"'
        if basic_kind == "basic-utf8":
            challenge += ', charset="UTF-8"'
        expected = "Basic " + base64.b64encode(sample.encode("latin-1" if legacy else "utf-8")).decode("ascii")
        if bearer != expected:
            owner.record("/observed/" + basic_kind + ("/wrong-credential" if bearer else "/challenge"))
            handler.respond(401, b"", {"WWW-Authenticate": challenge})
            return
        owner.record("/observed/" + basic_kind + "/authenticated")
        color = (63, 94, 125, 255)
    if not color:
        handler.respond(401, b"", {"WWW-Authenticate": 'Bearer realm="fixture"'})
        return
    if route == "/auth/redirect/capabilities":
        handler.respond(302, b"", {"Location": "/auth/outside/capabilities"})
        return
    if route.endswith("/capabilities"):
        if route.startswith("/auth/slow/"):
            owner.stop_event.wait(0.5)
        data = (Path(__file__).parent / "wms/capabilities-130.xml").read_bytes()
        content = capabilities("identify", data)
        if route.startswith("/auth/query-embedded/"):
            content = content.replace(b"map?deployment=", b"map?tk=inline-key&amp;deployment=")
        handler.respond(200, content, {"Content-Type": "application/xml"})
    elif route.endswith("/map"):
        fields = dict(parse_qsl(urlsplit(handler.path).query, keep_blank_values=True))
        width, height = int(fields["WIDTH"]), int(fields["HEIGHT"])
        if not (0 < width <= 4096 and 0 < height <= 4096):
            handler.respond(400, b"size")
            return
        handler.respond(200, png(width, height, bytes(color) * (width * height)), {"Content-Type": "image/png"})
    elif route.endswith("/info"):
        fields = dict(parse_qsl(urlsplit(handler.path).query, keep_blank_values=True))
        mime = fields.get("INFO_FORMAT", "")
        if mime not in ("application/geo+json", "application/json"):
            handler.respond(400, b"unsupported fixture format")
            return
        body = {"type": "FeatureCollection", "features": [{"type": "Feature", "id": "query" if query_key else "basic" if basic_kind else "blue" if bearer else "red", "geometry": None, "properties": {"visible": True}}]}
        handler.respond(200, json.dumps(body).encode(), {"Content-Type": mime})
    else:
        handler.respond(404, b"")
