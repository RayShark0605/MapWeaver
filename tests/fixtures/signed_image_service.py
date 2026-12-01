"""Disposable ArcGIS export references; never record query strings or header values."""
from collections import Counter
import json
import struct
from urllib.parse import parse_qsl, urlsplit
import zlib

ROOT = "/signed-image-fixture"
PALETTE = ((34, 113, 167), (181, 64, 100), (63, 157, 93))
EXTENT = {"xmin": 0, "ymin": 0, "xmax": 8, "ymax": 6, "spatialReference": {"wkid": 3857}}


def image(color, size=(8, 6)):
    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))
    width, height = size
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress((b"\0" + bytes(color) * width) * height)) + chunk(b"IEND", b""))


def wire_query(case, ordinal=1):
    if case == "same" and ordinal == 2:
        return "sequence=2&token=fixture%2bR+exact%2F&tag=Z"
    if case in ("cdn", "cdn-deny", "neighbor"):
        return "X-Amz-Credential=fixture%2Fscope&X-Amz-Security-Token=test%2b%2F&X-Amz-Signature=fixture%2Bonly"
    if case in ("http", "http-deny", "same-http", "directory"):
        return "X-Goog-Credential=fixture%2Fscope&X-Goog-Signature=fixture-only+%3d"
    if case == "ordinary":
        return "view=public%2Bmap"
    return "tag=one&tag=two&s%69g=fixture%2fExact+raw%20gap%3d&last=%2B"


def respond(handler, owner, route, count):
    def js(value):
        handler.respond(200, json.dumps(value).encode(), {"Content-Type": "application/json"})
    def refuse():
        # A boolean failure, not the rejected value.
        owner.record(ROOT + "/unexpected")
        handler.respond(400, b"unexpected fixture contract")
    parts = route[len(ROOT):].strip("/").split("/")
    incoming = urlsplit(handler.path).query
    params = dict(parse_qsl(incoming))
    if parts == ["native-start"]:
        handler.respond(302, b"", {"Location": owner.urls["signed-cdn"] + ROOT + "/native/rest/services?f=json"})
        return
    if parts == ["native", "rest", "services"]:
        js({"currentVersion": 11.4, "folders": [], "services": [{"name": "Atlas", "type": "MapServer"}]})
        return
    if parts == ["native", "rest", "services", "Atlas", "MapServer"]:
        bounds = dict(EXTENT, xmax=800, ymax=600)
        js({"currentVersion": 11.4, "mapName": "签名出图示例", "capabilities": "Map", "supportedImageFormatTypes": "PNG32",
            "layers": [], "spatialReference": {"wkid": 3857}, "initialExtent": bounds, "fullExtent": bounds})
        return
    if parts == ["native", "rest", "services", "Atlas", "MapServer", "export"]:
        size = tuple(map(int, params.get("size", "0,0").split(",")))
        bbox = tuple(map(float, params.get("bbox", "").split(",")))
        if len(size) != 2 or not all(0 < side <= 4096 for side in size) or len(bbox) != 4:
            return refuse()
        bounds = dict(zip(("xmin", "ymin", "xmax", "ymax"), bbox), spatialReference={"wkid": 3857})
        js({"href": ROOT + f"/native/allowed/map.png?sig=disposable%2bmap&generation={count}", "width": 32, "height": 24, "extent": bounds})
        return
    if parts == ["native", "allowed", "map.png"]:
        generation = params.get("generation", "")
        if not generation.isdigit() or incoming != "sig=disposable%2bmap&generation=" + generation or any(handler.headers.get(name) for name in ("Authorization", "Proxy-Authorization", "Referer", "Cookie")):
            return refuse()
        handler.respond(200, image(PALETTE[2 if int(generation) % 2 == 0 else 0], (32, 24)), {"Content-Type": "image/png"})
        return
    if parts == ["directory-start"]:
        handler.respond(302, b"", {"Location": owner.urls["signed-cdn"] + ROOT + "/directory/rest/services?f=json"})
        return
    if parts == ["directory", "rest", "services"]:
        js({"currentVersion": 11.4, "folders": [], "services": [{"name": "Atlas", "type": "MapServer"}]})
        return
    directory = parts[:4] == ["directory", "rest", "services", "Atlas"]
    if directory or parts[0] == "service":
        case = "directory" if directory else parts[1]
        args = parts[4:] if directory else parts[2:]
        image_server = case in ("cdn", "cdn-deny", "neighbor")
        needs_parent = case != "ordinary" and not directory
        if (params.get("tk") != ("only-parent" if needs_parent else None) or handler.headers.get("Authorization")
                or handler.headers.get("Proxy-Authorization") or params.get("f") != "json"):
            return refuse()
        kind = "ImageServer" if image_server else "MapServer"
        if args == [kind]:
            js({"currentVersion": 11.4, "mapName": "Signed fixture", "name": "Signed fixture",
                "serviceDataType": "esriImageServiceDataTypeGeneric", "capabilities": "Image" if image_server else "Map",
                "singleFusedMapCache": False, "supportedImageFormatTypes": "PNG32",
                "layers": [], "spatialReference": {"wkid": 3857}, "initialExtent": EXTENT, "fullExtent": EXTENT, "extent": EXTENT})
            return
        if args != [kind, "exportImage" if image_server else "export"] or params.get("size") != "8,6" or params.get("format", "").lower() != "png32":
            return refuse()
        target = "/allowed/" + case + ".png"
        if case == "neighbor":
            target = "/allowed-neighbor/" + case + ".png"
        prefix = owner.urls["http"] if case in ("http", "http-deny", "same-http") else owner.urls["signed-cdn"] if case in ("cdn", "cdn-deny", "neighbor", "ordinary", "directory") else ""
        if case == "same" and count == 2:
            prefix = owner.urls["valid"].replace("localhost", "LOCALHOST")
        href = prefix + ROOT + target + "?" + wire_query(case, count)
        js({"href": href, "width": 8, "height": 6, "extent": EXTENT})
        return
    if len(parts) == 2 and parts[0] in ("allowed", "allowed-neighbor", "final"):
        case = parts[1].removesuffix(".png")
        if (any(handler.headers.get(name) for name in ("Authorization", "Proxy-Authorization", "Referer", "Cookie", "X-Api-Key"))
                or incoming != wire_query(case, count) or case in ("cdn-deny", "http-deny", "same-http", "neighbor")):
            return refuse()
        if case == "redirect":
            handler.respond(302, b"", {"Location": owner.urls["signed-cdn"] + ROOT + "/must-not-follow.png?sig=disposable"})
            return
        if case == "expired":
            handler.respond(403, b"expired disposable reference")
            return
        if case == "ordinary" and parts[0] == "allowed":
            handler.respond(302, b"", {"Location": owner.urls["http"] + ROOT + "/final/ordinary.png?" + incoming})
            return
        color = PALETTE[count - 1] if case == "same" and count <= 2 else PALETTE[2]
        handler.respond(200, image(color), {"Content-Type": "image/png"})
        return
    refuse()


def verify(counts, request_log):
    expected = Counter()
    for case in ("same", "cdn", "cdn-deny", "http", "http-deny", "same-http", "neighbor", "redirect", "expired", "ordinary"):
        kind = "ImageServer" if case in ("cdn", "cdn-deny", "neighbor") else "MapServer"
        prefix = ROOT + "/service/" + case + "/" + kind
        expected[prefix] = 1
        expected[prefix + ("/exportImage" if kind == "ImageServer" else "/export")] = 2 if case == "same" else 1
    for case in ("same", "cdn", "http", "redirect", "expired", "ordinary", "directory"):
        expected[ROOT + "/allowed/" + case + ".png"] = 2 if case == "same" else 1
    expected[ROOT + "/final/ordinary.png"] = 1
    expected[ROOT + "/directory-start"] = expected[ROOT + "/directory/rest/services"] = 1
    expected[ROOT + "/directory/rest/services/Atlas/MapServer"] = expected[ROOT + "/directory/rest/services/Atlas/MapServer/export"] = 2
    observed = Counter({key: value for key, value in counts.items() if key.startswith(ROOT)})
    if observed != expected:
        raise RuntimeError("Signed image request totals or destinations differ: " + repr(observed - expected) + " / " + repr(expected - observed))
    payload = request_log.read_text(encoding="utf-8")
    if any(value in payload for value in ("only-parent", "fixture%2", "disposable", "Exact", "X-Amz-Credential", "X-Goog-Credential")):
        raise RuntimeError("A disposable credential was unexpectedly retained in the observation log")
    print(f"PASS: {sum(expected.values())} physical requests; exact signed query, no parent credentials, per-connection target, refresh, pixels and rejected redirects", flush=True)


def verify_desktop(counts):
    prefix = ROOT + "/native/rest/services"
    expected = Counter({ROOT + "/native-start": 2, prefix: 2, prefix + "/Atlas/MapServer": 2,
                        prefix + "/Atlas/MapServer/export": 3, ROOT + "/native/allowed/map.png": 2})
    observed = Counter({key: value for key, value in counts.items() if key.startswith(ROOT)})
    if observed != expected:
        raise RuntimeError("Signed image desktop request totals differ: " + repr(observed - expected) + " / " + repr(expected - observed))
    print("PASS: 11 desktop requests; first export without image, second and refreshed export with exactly one image each", flush=True)
