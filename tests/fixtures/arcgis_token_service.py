"""只接受固定的测试账号；不把 POST 表单、认证头或查询 token 写入日志。"""
import json
import time
from urllib.parse import parse_qsl, urlsplit


def issue(handler, owner, route):
    owner.record(route)
    size = int(handler.headers.get("Content-Length", "0"))
    if not (0 < size <= 65536) or not handler.headers.get("Content-Type", "").startswith("application/x-www-form-urlencoded"):
        handler.respond(400, b"invalid form")
        return
    values = parse_qsl(handler.rfile.read(size).decode("ascii"), keep_blank_values=True)
    form = dict(values)
    if len(form) != len(values) or form.get("f") != "json" or urlsplit(handler.path).query or handler.headers.get("Authorization"):
        handler.respond(400, b"invalid operation")
        return
    name = route.split("/")[2]
    if name == "redirect":
        handler.respond(307, b"", {"Location": "/token-fixture/outside/generateToken"})
        return
    if name == "unavailable":
        handler.respond(503, b"")
        return
    if "token" in form:
        valid = name == "portal" and set(form) == {"token", "f", "serverUrl"} and form["token"] == "portal.only" and form["serverUrl"] == owner.urls["valid"] + "/arcgis"
        token, marker = "server.exchanged", "exchange"
    else:
        valid = form.get("username") == "测试员" and form.get("password") == "sample +/&=" and form.get("expiration") == "37"
        valid = valid and (form.get("client") == "requestip" if name == "portal" else (form.get("client"), form.get("referer")) == ("referer", "https://app.example.invalid/map"))
        token, marker = ("portal.only" if name == "portal" else "server.direct"), "issue"
    if not valid:
        handler.respond(200, b'{"error":{"code":400,"message":"synthetic rejection"}}', {"Content-Type":"application/json"})
        return
    owner.record("/token-observed/" + marker)
    if name == "slow":
        owner.stop_event.wait(0.7)
    expiry = int(time.time() * 1000) + (-1000 if name == "expired" else 120000)
    if name == "short":
        with owner.lock:
            ordinal = owner.counts[route]
            token = "short-lived-fixture-" + str(ordinal)
            expiry = int(time.time() * 1000) + (4200 if ordinal == 1 else 90000)
            owner.short_grant = (token, expiry)
    result = {"token":token, "expires":str(expiry) if name=="server" else expiry, "ssl":True}
    handler.respond(200, json.dumps(result).encode(), {"Content-Type":"application/json"})


def accepts_resource(handler, owner, route):
    bearer = handler.headers.get("Authorization")
    esri = handler.headers.get("X-Esri-Authorization")
    referer = handler.headers.get("Referer")
    query = [value for key,value in parse_qsl(urlsplit(handler.path).query) if key.casefold()=="token"]
    if route.startswith("/arcgis-output/"):
        valid = not (bearer or esri or query or referer)
        owner.record("/token-observed/anonymous-image" if valid else "/token-observed/incorrect-image-identity")
        return valid
    direct = esri=="Bearer server.direct" and referer=="https://app.example.invalid/map" and not bearer and not query
    short_grant = getattr(owner, "short_grant", None)
    if short_grant and int(time.time()*1000) < short_grant[1]:
        direct = direct or (esri == "Bearer " + short_grant[0] and referer == "https://app.example.invalid/map" and not bearer and not query)
    exchanged = query==["server.exchanged"] and not (bearer or esri or referer)
    supplied = bearer=="Bearer manual.resource" and not (esri or query)
    if direct or exchanged or supplied:
        owner.record("/token-observed/" + ("direct-resource" if direct else "exchanged-resource" if exchanged else "manual-resource"))
        return True
    return False
