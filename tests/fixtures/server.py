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
    def __init__(self, directory: Path, tls_directory: Path):
        self.directory = directory
        self.lock = threading.Lock()
        self.stop_event = threading.Event()
        self.refresh_second = threading.Event()
        self.counts = {}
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
                        output.write(json.dumps({"route": route, "ordinal": count, "query": parse_qsl(urlsplit(self.path).query, keep_blank_values=True)}) + "\n")
                try:
                    self.handle_route(route, count)
                except (BrokenPipeError, ConnectionError, ssl.SSLError):
                    pass

            def do_CONNECT(self):
                owner.record("/forbidden-proxy")
                self.respond(502, b"")
                self.close_connection = True

            def handle_route(self, route, count):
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
                    self.respond(200, content, {"Content-Type": "application/xml"})
                    return
                if route.startswith(("/scene/", "/gui/")) and route.endswith("/map"):
                    from generate_png import png
                    parameters = dict(parse_qsl(urlsplit(self.path).query, keep_blank_values=True))
                    width, height = int(parameters["WIDTH"]), int(parameters["HEIGHT"])
                    kind = route.split("/")[2]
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
                    sample = {"black": [0, 0, 0, 255], "red": [255, 0, 0, 128], "blue": [0, 0, 255, 255], "transparent": [10, 20, 30, 0]}.get(kind, [255, 0, 0, 128])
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
        for name in ("http", "valid", "expired", "wrong-host", "missing-chain"):
            server = ThreadingHTTPServer(("localhost", 0), Handler)
            server.daemon_threads = False
            if name != "http":
                context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
                certificate_name = "valid" if name == "missing-chain" else name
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
