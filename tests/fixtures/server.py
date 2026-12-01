"""Controlled loopback HTTP(S) endpoints, never a product backend."""

import gzip
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import re
from pathlib import Path
import ssl
from socketserver import BaseRequestHandler, ThreadingTCPServer
import threading
from urllib.parse import parse_qsl, urlsplit


class FixtureServers:
    def __init__(self, directory: Path, tls_directory: Path, *, signed_images=False):
        self.directory = directory
        self.lock = threading.Lock()
        self.stop_event = threading.Event()
        self.refresh_second = threading.Event()
        self.counts = {}
        self.oauth_codes = {}
        self.oauth_renewal = None
        self.oauth_access = {}
        self.oauth_refresh = ""
        self.oauth_generation = 0
        self.oauth_release = threading.Event()
        self.require_resource_credentials = False
        self.require_arcgis_token = False
        self.servers = []
        self.threads = []
        owner = self

        class Handler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *_):
                pass

            def handle(self):
                try:
                    super().handle()
                except (BrokenPipeError, ConnectionError, ssl.SSLError):
                    pass

            def do_GET(self):
                if self.path.startswith(("http://", "https://")):
                    owner.record("/forbidden-proxy")
                    self.respond(502, b"")
                    return
                route = urlsplit(self.path).path
                with owner.lock:
                    owner.counts[route] = owner.counts.get(route, 0) + 1
                    count = owner.counts[route]
                    with (directory / "requests.jsonl").open("a", encoding="utf-8") as output:
                        fields = parse_qsl(urlsplit(self.path).query, keep_blank_values=True)
                        if route.startswith(("/oauth-fixture/", "/signed-image-fixture/")):
                            fields = []
                        elif route.startswith("/auth/query") or owner.require_arcgis_token:
                            fields = [(key, "[redacted]" if key.casefold() in ("tk", "token") else value) for key, value in fields]
                        output.write(json.dumps({"route": route, "ordinal": count, "query": fields}) + "\n")
                try:
                    self.handle_route(route, count)
                except (BrokenPipeError, ConnectionError, ssl.SSLError):
                    pass

            def do_POST(self):
                route = urlsplit(self.path).path
                if route in ("/oauth-fixture/token", "/oauth-fixture/token-refused", "/oauth-fixture/token-redirect", "/oauth-fixture/no-replay"):
                    from oauth_service import token
                    token(self, owner, route)
                    return
                if route.startswith("/token-fixture/"):
                    from arcgis_token_service import issue
                    issue(self, owner, route)
                    return
                self.respond(404, b"unknown POST")

            def do_CONNECT(self):
                owner.record("/forbidden-proxy")
                self.respond(502, b"")
                self.close_connection = True

            def handle_route(self, route, count):
                if route.startswith("/signed-image-fixture/"):
                    from signed_image_service import respond
                    respond(self, owner, route, count)
                    return
                if route.startswith("/wms-format-fixture/"):
                    from wms_vendor_formats import respond
                    respond(self, route, count)
                    return
                if route.startswith("/mixed-crs-fixture/"):
                    from mixed_services import respond_crs
                    respond_crs(self, route, count, directory)
                    return
                if route.startswith("/wmts-template-fixture/"):
                    from wmts_template_service import respond
                    respond(self, owner, route, count)
                    return
                if route.startswith("/wmts-dimension-fixture/"):
                    from wmts_dimension_service import respond
                    respond(self, owner, route, count)
                    return
                if route.startswith("/png-sdr-fixture/"):
                    from png_sdr_service import respond
                    respond(self, route, count)
                    return
                if route.startswith("/gtiff-fixture/"):
                    from gtiff_service import respond
                    respond(self, route, count)
                    return
                if route.startswith("/mixed-fixture/"):
                    from mixed_services import respond
                    respond(self, route, count, directory)
                    return
                if route.startswith("/jpeg-icc-fixture/"):
                    from jpeg_icc_service import respond
                    respond(self, route, count)
                    return
                if route.startswith("/icc-fixture/"):
                    from icc.service import respond
                    respond(self, route, count)
                    return
                if route.startswith("/gif-bmp-fixture/"):
                    from gif_bmp_service import respond
                    respond(self, route, count)
                    return
                if route.startswith("/apng-fixture/"):
                    from apng_service import respond
                    respond(self, route, count)
                    return
                if route.startswith("/webp-fixture/"):
                    from webp_service import respond
                    respond(self, route, count)
                    return
                if owner.oauth_renewal and (route.startswith("/arcgis/rest/services/") or route.startswith("/arcgis-output/")):
                    from oauth_service import allow_resource
                    if not allow_resource(self, owner, route):
                        self.respond(401, b"wrong resource access")
                        return
                if route == "/oauth-fixture/authorize":
                    from oauth_service import authorize
                    authorize(self, owner)
                    return
                if route.startswith("/xyz-regional/"):
                    from xyz_regional_service import respond
                    respond(self, owner, route, count)
                    return
                if owner.require_arcgis_token and route.startswith(("/arcgis/rest/", "/arcgis-output/")):
                    from arcgis_token_service import accepts_resource
                    if not accepts_resource(self, owner, route):
                        self.respond(200, b'{"error":{"code":498,"message":"invalid test identity"}}', {"Content-Type":"application/json"})
                        return
                if owner.require_resource_credentials:
                    authorization = self.headers.get("Authorization")
                    if route.startswith(("/wmts/", "/tiles/", "/arcgis/rest/")):
                        expected = "fixture.wmts" if route.startswith("/wmts/") else "fixture.xyz" if route.startswith("/tiles/") else "fixture.arc"
                        if authorization != "Bearer " + expected:
                            self.respond(401, b"missing scoped fixture identity")
                            return
                    if route.startswith("/arcgis-output/"):
                        owner.record("/observed/reference-with-header" if authorization else "/observed/reference-anonymous")
                        if authorization:
                            self.respond(403, b"public output cannot use the parent identity")
                            return
                if route.startswith("/auth/"):
                    from resource_auth_service import respond
                    respond(self, route, owner)
                    return
                if route.startswith("/arcgis/rest/services"):
                    from arcgis_service import respond
                    respond(self, route, count)
                    return
                if route.startswith("/arcgis-output/"):
                    from arcgis_service import image
                    image(self, route)
                    return
                jpeg_tile = re.fullmatch(r"/(jpeg-tiles|jpeg-live)/1/([01])/([01])\.jpg", route)
                if jpeg_tile:
                    column, row = int(jpeg_tile[2]), int(jpeg_tile[3])
                    offset = (count - 1) % 4 if jpeg_tile[1] == "jpeg-live" else 0
                    data = (Path(__file__).parent / "jpeg" / f"tile-{(column + 2 * row + offset) % 4}.jpg").read_bytes()
                    self.respond(200, data, {"Content-Type": "image/jpeg"})
                    return
                if route == "/combined/service":
                    protocol = dict((key.upper(), value.upper()) for key, value in parse_qsl(urlsplit(self.path).query)).get("SERVICE")
                    if protocol == "WMTS":
                        from wmts_service import respond
                        respond(self, "/wmts/service")
                        return
                    if protocol == "WMS":
                        route = "/scene/black/capabilities"
                if route.startswith("/wmts/"):
                    from wmts_service import respond
                    respond(self, route)
                    return
                tile = re.fullmatch(r"/(tiles|one-missing)/(\d+)/(\d+)/(\d+)\.png", route)
                if tile:
                    from generate_png import png
                    zoom, column, row = map(int, tile.groups()[1:])
                    if zoom > 30 or max(column, row) >= 1 << zoom or (tile[1] == "one-missing" and column == 0 and row == 1):
                        self.respond(404, b"outside matrix")
                        return
                    color = bytes((160 if column % 2 else 30, 180 if row % 2 else 20, (40 + count) % 256, 255))
                    self.respond(200, png(256, 256, color * (256 * 256)), {"Content-Type": "image/png"})
                    return
                if route.startswith("/gui/") and route.endswith("/capabilities"):
                    content = (Path(__file__).parent / "wms/capabilities-130.xml").read_bytes()
                    content = content.replace(b"<CRS>EPSG:4326</CRS>", b"").replace(b"<CRS>EPSG:32650</CRS>", b"").replace(b"<CRS>LOCAL:fixture</CRS>", b"")
                    content = content.replace(b"<Style><Name>paint &amp; blue+green</Name><Title>Not a request name</Title></Style>", b"")
                    if "/two-formats/" not in route:
                        content = content.replace(b"<Format>image/jpeg</Format>", b"")
                    if "/markup/" in route:
                        content = content.replace(b"<Title>Named parent</Title>", b'<Title>&lt;img src="https://maps.example.invalid/label.png"&gt;</Title>')
                    if "/engineering/" in route:
                        content = content.replace(b"CRS:84", b"LOCAL:fixture")
                    if "/geographic-only/" in route:
                        content = re.sub(rb"<BoundingBox\b[^>]*/>", b"", content)
                    if "/noextent/" in route:
                        content = re.sub(rb"<BoundingBox\b[^>]*/>", b"", content)
                        content = re.sub(rb"<EX_GeographicBoundingBox>.*?</EX_GeographicBoundingBox>", b"", content, flags=re.S)
                    self.respond(200, content, {"Content-Type": "application/xml"})
                    return
                if route.startswith("/scene/") and route.endswith("/capabilities"):
                    content = (Path(__file__).parent / "wms/capabilities-130.xml").read_bytes()
                    if "/jpeg-only/" in route:
                        content = content.replace(b"<Format>image/png</Format>", b"")
                    if "/cgcs2000/" in route:
                        content = (Path(__file__).parent / "wms/cgcs2000-111.xml").read_bytes()
                    if "/cgcs2000-limited-fail/" in route:
                        content = (Path(__file__).parent / "wms/cgcs2000-130-limited.xml").read_bytes()
                    if "/limited" in route:
                        content = content.replace(b"<MaxWidth>4096</MaxWidth>", b"<MaxWidth>3</MaxWidth>").replace(b"<MaxHeight>4096</MaxHeight>", b"<MaxHeight>3</MaxHeight>")
                    if "/fixed/" in route:
                        content = content.replace(b'<Layer queryable="1">', b'<Layer queryable="1" fixedWidth="4" fixedHeight="3">')
                    if "/nosubsets/" in route:
                        content = content.replace(b'<Layer queryable="1">', b'<Layer queryable="1" noSubsets="1" fixedWidth="8" fixedHeight="6">')
                    if "/global/" in route:
                        content = content.replace(b'<BoundingBox CRS="CRS:84" minx="10" miny="20" maxx="70" maxy="50"/>', b'<BoundingBox CRS="CRS:84" minx="-180" miny="-90" maxx="180" maxy="90"/>')
                        content = content.replace(b'<BoundingBox CRS="EPSG:4326" minx="20" miny="10" maxx="50" maxy="70"/>', b'<BoundingBox CRS="EPSG:4326" minx="-90" miny="-180" maxx="90" maxy="180"/>')
                    if "/noextent/" in route:
                        content = re.sub(rb"<BoundingBox\b[^>]*/>", b"", content)
                        content = re.sub(rb"<EX_GeographicBoundingBox>.*?</EX_GeographicBoundingBox>", b"", content, flags=re.S)
                    from identify_service import capabilities
                    content = capabilities(route.split("/")[2], content)
                    self.respond(200, content, {"Content-Type": "application/xml"})
                    return
                if route.startswith("/scene/") and route.endswith("/info"):
                    from identify_service import answer
                    parameters = dict(parse_qsl(urlsplit(self.path).query, keep_blank_values=True))
                    with owner.lock:
                        logs = [json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()]
                    maps = [dict(item["query"]) for item in logs if item["route"] == route[:-4] + "map"]
                    if "slow" in route:
                        owner.stop_event.wait(1.5)
                    if route == "/scene/identify-native/info" and count == 2:
                        self.respond(200, b"<ServiceExceptionReport><ServiceException/></ServiceExceptionReport>", {"Content-Type": "application/vnd.ogc.se_xml"})
                        return
                    try:
                        answer(self, route, parameters, maps)
                    finally:
                        if "slow" in route:
                            owner.record(route[:-4] + "answered")
                    return
                if route.startswith(("/scene/", "/gui/")) and route.endswith("/map"):
                    from generate_png import png
                    parameters = dict(parse_qsl(urlsplit(self.path).query, keep_blank_values=True))
                    width, height = int(parameters["WIDTH"]), int(parameters["HEIGHT"])
                    kind = route.split("/")[2]
                    if kind.startswith("identify-dpi"):
                        options = parameters.get("FORMAT_OPTIONS")
                        green = {None: 33, "dpi:144": 144, "dpi:192": 192, "dpi:96": 96}.get(options)
                        if green is None:
                            self.respond(400, b"unexpected vendor option")
                            return
                        self.respond(200, png(width, height, bytes((35, green, 82, 255)) * (width * height)), {"Content-Type": "image/png"})
                        return
                    if kind.startswith("identify-dimensions"):
                        time_value, height_value, scenario = (parameters.get(key) for key in ("TIME", "ELEVATION", "DIM_Scenario"))
                        headers = {"Content-Type": "image/png"}
                        if kind.endswith("nearest"):
                            if time_value == "current":
                                time_value = "2026-01-03"  # 故意不报告实际时间，不能从影像颜色推断。
                            if height_value == "125":
                                height_value = "150"
                                headers["Warning"] = "99 Nearest value used: ELEVATION=150 m"
                        if time_value not in ("2026-01-01", "2026-01-02", "2026-01-03") or height_value not in ("50", "100", "150") or scenario not in ("base", "Run + A"):
                            self.respond(400, b"missing or invalid dimension")
                            return
                        color = bytes((int(time_value[-2:]) * 40, int(height_value), 210 if scenario == "Run + A" else 10, 255))
                        self.respond(200, png(width, height, color * (width * height)), headers)
                        return
                    if kind == "jpeg-only":
                        if (width, height, parameters.get("FORMAT")) != (32, 16, "image/jpeg"):
                            self.respond(400, b"unexpected JPEG request")
                        else:
                            self.respond(200, (Path(__file__).parent / "jpeg/chart-progressive.jpg").read_bytes(), {"Content-Type": "Image/JPEG; profile=fixture"})
                        return
                    if kind == "empty-image" or (kind == "empty-on-refresh" and count > 1):
                        self.respond(200, b"", {"Content-Type": "image/png"})
                        return
                    if kind == "info-refresh" and count > 1:
                        kind = "bad"
                    if kind == "refresh":
                        if count == 1:
                            if not owner.refresh_second.wait(8):
                                self.respond(500, b"barrier timeout")
                                return
                            owner.record("/scene/old-read-released")
                            kind = "red"
                        else:
                            owner.refresh_second.set()
                            kind = "blue"
                    if kind == "held":
                        owner.stop_event.wait(8)
                    if kind == "slow-layer":
                        owner.stop_event.wait(1)
                    if kind == "bad":
                        self.respond(200, b"broken PNG", {"Content-Type": "image/png"})
                        return
                    sample = {"black": [0, 0, 0, 255], "red": [255, 0, 0, 128], "blue": [0, 0, 255, 255], "transparent": [10, 20, 30, 0], "identify-transparent": [10, 20, 30, 0]}.get(kind, [255, 0, 0, 128])
                    if kind.startswith("limited") and (width > 3 or height > 3):
                        self.respond(400, b"declared size constraint", {"Content-Type": "text/plain"})
                        return
                    if kind == "fixed" and (width != 4 or height != 3):
                        self.respond(400, b"declared fixed size", {"Content-Type": "text/plain"})
                        return
                    if kind in ("limited-fail", "cgcs2000-limited-fail") and count == 2:
                        self.respond(200, b"invalid second tile", {"Content-Type": "image/png"})
                        return
                    pixels = bytes(sample) * (width * height)
                    if kind == "pattern":
                        pixels = bytes([10, 0, 0, 255, 20, 0, 0, 255, 30, 0, 0, 255, 40, 0, 0, 255, 50, 0, 0, 255, 60, 0, 0, 255])
                    if kind == "display-pattern":
                        pixels = bytes(value for row in range(height) for column in range(width) for value in ((column + 1) * 17 % 256, (row + 1) * 29 % 256, (column + row) * 7 % 256, 255))
                    content_type = "IMAGE/PNG ; profile=fixture" if kind == "mime" else "text/html" if kind == "wrong-mime" else "image/png"
                    extra = [(b"vpAg", bytes(2048))] if kind == "large" else []
                    self.respond(200, png(width, height, pixels, before=extra), {"Content-Type": content_type})
                    return
                if route in ("/wms/warnings", "/wms/warnings-http"):
                    content = (Path(__file__).parent / "wms/capabilities-130.xml").read_bytes()
                    content = content.replace(b"<Name>WMS</Name>", b"<Name>Fixture dataset</Name>")
                    content = content.replace(b"<Title>Named parent</Title>", b"")
                    content = content.replace(b"<Name>parent</Name>", b"<Name>parent</Name><Style><Name>paint &amp; blue+green</Name><Title>Nearest style</Title></Style>")
                    content = content.replace(b"<Name>child</Name>", b"<Name>child</Name><Name>ambiguous</Name>", 1)
                    if route.endswith("-http"):
                        content = content.replace(b"map?deployment=fixture%2Bbase", (owner.urls["http"] + "/wms/http-map?deployment=fixture%2Bbase").encode())
                    self.respond(200, content)
                    return
                if route == "/wms/http-endpoint":
                    content = (Path(__file__).parent / "wms/capabilities-130.xml").read_bytes()
                    content = content.replace(b"map?deployment=fixture%2Bbase", (owner.urls["http"] + "/wms/http-map?deployment=fixture%2Bbase").encode())
                    self.respond(200, content)
                    return
                if route == "/wms/to-http":
                    self.respond(302, b"", {"Location": owner.urls["http"] + "/wms/http-endpoint"})
                    return
                if route == "/wms/http-roundtrip":
                    self.respond(302, b"", {"Location": owner.urls["http"] + "/wms/to-https"})
                    return
                if route == "/wms/to-https":
                    self.respond(302, b"", {"Location": owner.urls["valid"] + "/wms/http-endpoint"})
                    return
                if route == "/wms/http-map":
                    self.respond(200, b"fixture-wms-map-request")
                    return
                if route == "/wms/redirect":
                    self.respond(302, b"", {"Location": "/wms/sub/capabilities130"})
                    return
                if route in ("/wms/sub/capabilities130", "/wms/capabilities130", "/wms/capabilities111"):
                    version = "111" if route.endswith("111") else "130"
                    content = (Path(__file__).parent / "wms" / f"capabilities-{version}.xml").read_bytes()
                    content = content.replace(b"https://schemas.opengis.net/wms/1.1.1/WMS_MS_Capabilities.dtd", (owner.urls["valid"] + "/wms/external-dtd").encode())
                    self.respond(200, content)
                    return
                if route == "/wms/slow-capabilities":
                    content = (Path(__file__).parent / "wms/capabilities-130.xml").read_bytes()
                    self.send_response(200)
                    self.send_header("Content-Length", str(len(content)))
                    self.end_headers()
                    self.wfile.write(content[:1])
                    self.wfile.flush()
                    owner.stop_event.wait(3)
                    self.wfile.write(content[1:])
                    return
                if route == "/wms/exception":
                    self.respond(200, b"<ServiceExceptionReport><ServiceException>secret-sentinel</ServiceException></ServiceExceptionReport>")
                    return
                if route == "/wms/html":
                    self.respond(200, b"<html>secret-sentinel</html>")
                    return
                if route == "/wms/malformed":
                    self.respond(200, b"<WMS_Capabilities")
                    return
                if route == "/drop":
                    self.close_connection = True
                    return
                if route == "/replace-ca":
                    (tls_directory / "trusted/ca.pem").write_bytes(b"changed-fixture-resource")
                    self.respond(200, b"fixture-response")
                    return
                if route == "/interim-headers":
                    self.send_response_only(103)
                    self.send_header("Content-Encoding", "gzip")
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.respond(200, b"fixture-response")
                    return
                if route.startswith("/redirect/"):
                    remaining = int(route.rsplit("/", 1)[1])
                    self.respond(302, b"", {"Location": f"/redirect/{remaining - 1}" if remaining else "/ok"})
                    return
                if route == "/loop":
                    self.respond(302, b"", {"Location": "/loop"})
                    return
                if route == "/downgrade":
                    self.respond(302, b"", {"Location": owner.urls["http"] + "/ok"})
                    return
                if route.startswith("/mixed-redirect/"):
                    remaining = int(route.rsplit("/", 1)[1])
                    target = owner.urls["http" if remaining % 2 == 0 else "valid"]
                    self.respond(302, b"", {"Location": target + (f"/mixed-redirect/{remaining - 1}" if remaining else "/ok")})
                    return
                if route == "/mixed-deadline-first":
                    owner.stop_event.wait(0.45)
                    self.respond(302, b"", {"Location": owner.urls["http"] + "/mixed-deadline-second"})
                    return
                if route == "/mixed-deadline-second":
                    owner.stop_event.wait(0.45)
                    self.respond(302, b"", {"Location": owner.urls["valid"] + "/mixed-deadline-finished"})
                    return
                if route == "/redirect-secret":
                    self.respond(302, b"", {"Location": "/ok?token=fixture-secret-sentinel"})
                    return
                if route in ("/retry-once", "/retry-always", "/retry-after", "/retry-too-late") and (route != "/retry-once" or count == 1):
                    headers = {"Retry-After": "1"} if route == "/retry-after" else {"Retry-After": "120"} if route == "/retry-too-late" else {}
                    self.respond(503, b"temporary", headers)
                    return
                if route == "/slow":
                    self.send_response(200)
                    self.send_header("Content-Length", "5")
                    self.end_headers()
                    self.wfile.write(b"x")
                    self.wfile.flush()
                    owner.stop_event.wait(3)
                    self.wfile.write(b"xxxx")
                    return
                if route == "/truncated":
                    self.send_response(200)
                    self.send_header("Content-Length", "50")
                    self.end_headers()
                    self.wfile.write(b"short")
                    self.close_connection = True
                    return
                if route == "/encoded-large":
                    self.respond(200, bytes(range(256)) * 20)
                    return
                if route == "/gzip-large":
                    self.respond(200, gzip.compress(b"x" * 100000, mtime=0), {"Content-Encoding": "gzip"})
                    return
                if route == "/gzip":
                    self.respond(200, gzip.compress(b"fixture-response", mtime=0), {"Content-Encoding": "gzip"})
                    return
                if route in ("/unknown-length", "/unknown-length-large"):
                    self.send_response(200)
                    self.send_header("Connection", "close")
                    self.end_headers()
                    self.wfile.write(b"fixture-response" if route == "/unknown-length" else b"x" * 5120)
                    self.close_connection = True
                    return
                self.respond(200, b"fixture-response")

            def respond(self, status, content, headers=None):
                headers = dict(headers or {})
                self.send_response(status)
                self.send_header("Content-Length", str(len(content)))
                self.send_header("Content-Type", headers.pop("Content-Type", "application/octet-stream"))
                for key, value in headers.items():
                    self.send_header(key, value)
                self.end_headers()
                self.wfile.write(content)

        self.urls = {}
        class StalledTlsHandler(BaseRequestHandler):
            def handle(self):
                self.request.settimeout(5)
                observed = False
                try:
                    while self.request.recv(16384):
                        if not observed:
                            observed = True
                            owner.record("/tls-handshake")
                    owner.record("/tls-peer-closed")
                except ConnectionError:
                    owner.record("/tls-peer-closed")
                except TimeoutError:
                    pass

        stalled = ThreadingTCPServer(("localhost", 0), StalledTlsHandler)
        stalled.daemon_threads = False
        self.servers.append(stalled)
        self.urls["stalled-tls"] = f"https://localhost:{stalled.server_address[1]}"
        for name in ("http", "valid", "expired", "wrong-host", "missing-chain") + (("signed-cdn",) if signed_images else ()):
            server = ThreadingHTTPServer(("localhost", 0), Handler)
            server.daemon_threads = False
            if name != "http":
                context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
                certificate_name = "valid" if name in ("missing-chain", "signed-cdn") else name
                certificate = tls_directory / (f"{certificate_name}.pem" if name == "missing-chain" else f"{certificate_name}-chain.pem")
                context.load_cert_chain(certificate, tls_directory / f"{certificate_name}.key")
                server.socket = context.wrap_socket(server.socket, server_side=True)
            self.urls[name] = f"{'http' if name == 'http' else 'https'}://localhost:{server.server_port}"
            self.servers.append(server)
        for server in self.servers:
            thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.05})
            thread.start()
            self.threads.append(thread)

    def record(self, route):
        with self.lock:
            self.counts[route] = self.counts.get(route, 0) + 1
            with (self.directory / "requests.jsonl").open("a", encoding="utf-8") as output:
                output.write(json.dumps({"route": route, "ordinal": self.counts[route]}) + "\n")

    def close(self):
        self.stop_event.set()
        for server in self.servers:
            server.shutdown()
            server.server_close()
        for thread in self.threads:
            thread.join(timeout=10)
            if thread.is_alive():
                raise RuntimeError("Fixture server thread did not stop")
