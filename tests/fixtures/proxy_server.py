"""Disposable loopback-only HTTP/CONNECT/SOCKS5 fixtures, not product proxies."""

import base64
import json
from pathlib import Path
import select
import socket
from socketserver import BaseRequestHandler, ThreadingTCPServer
from http.server import BaseHTTPRequestHandler
import threading
import time
from urllib.parse import urlsplit

from server import FixtureServers


FIXTURE_USERNAME = "fixture-user"
FIXTURE_PASSWORD = "fixture-password"
SYNTHETIC_HOST = "proxy-target.invalid"


class ProxyServers:
    """Own all listener, accepted-client and upstream lifetimes explicitly."""

    def __init__(self, directory: Path, tls_directory: Path):
        self.directory = directory
        self.control_directory = directory / "control"
        self.control_directory.mkdir()
        self.log = directory / "proxy-requests.jsonl"
        self.log.write_text("", encoding="utf-8")
        self.lock = threading.Lock()
        self.stop_event = threading.Event()
        self.sockets = set()
        self.sequence_counts = {}
        self.servers = []
        self.threads = []
        self.origins = FixtureServers(directory, tls_directory)
        self.urls = dict(self.origins.urls)
        http_port = urlsplit(self.urls["http"]).port
        self.urls["socksSynthetic"] = f"http://{SYNTHETIC_HOST}:{http_port}"
        self.allowed_ports = {urlsplit(url).port for url in self.origins.urls.values()}
        self.proxies = {}
        owner = self

        # Only add header-presence observations in this independent fixture.
        # The existing source routes and environment-proxy trap stay unchanged.
        for server in self.origins.servers:
            original_handler = server.RequestHandlerClass
            if not hasattr(original_handler, "do_GET"):
                continue

            class ObservedOriginHandler(original_handler):
                def do_GET(self):
                    sentinel = base64.b64encode(f"{FIXTURE_USERNAME}:{FIXTURE_PASSWORD}".encode()).decode()
                    credential_present = any(FIXTURE_USERNAME in value or FIXTURE_PASSWORD in value or sentinel in value for value in self.headers.values())
                    owner.record("origin", "source", route=urlsplit(self.path).path, proxyAuthorizationPresent="Proxy-Authorization" in self.headers, credentialSentinelPresent=credential_present)
                    super().do_GET()

            server.RequestHandlerClass = ObservedOriginHandler

        class OwnedServer(ThreadingTCPServer):
            allow_reuse_address = False
            daemon_threads = False
            block_on_close = True

            def get_request(self):
                connection, address = super().get_request()
                connection.settimeout(1)
                owner.track(connection)
                return connection, address

            def shutdown_request(self, connection):
                try:
                    super().shutdown_request(connection)
                finally:
                    owner.untrack(connection)

            def handle_error(self, *_):
                owner.record(self.proxy_name, "handler-error")

        class HttpProxyHandler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *_):
                pass

            def handle(self):
                try:
                    super().handle()
                except (BrokenPipeError, ConnectionError, TimeoutError, OSError):
                    pass

            def respond(self, status, headers=None):
                self.send_response(status)
                self.send_header("Content-Length", "0")
                self.send_header("Connection", "close")
                for name, value in (headers or {}).items():
                    self.send_header(name, value)
                self.end_headers()
                self.close_connection = True

            def authorize(self):
                if self.server.proxy_name in ("httpReject", "environmentTrap"):
                    owner.record(self.server.proxy_name, "rejected")
                    self.respond(502)
                    return False
                if self.server.proxy_name != "httpAuth":
                    return True
                expected = "Basic " + base64.b64encode(f"{FIXTURE_USERNAME}:{FIXTURE_PASSWORD}".encode()).decode()
                if self.headers.get("Proxy-Authorization") != expected:
                    owner.record(self.server.proxy_name, "auth-rejected")
                    self.respond(407, {"Proxy-Authenticate": 'Basic realm="fixture"'})
                    return False
                owner.record(self.server.proxy_name, "auth-accepted")
                return True

            def do_GET(self):
                if not self.authorize():
                    return
                target = urlsplit(self.path)
                if target.scheme != "http" or not target.hostname or target.username is not None:
                    self.respond(400)
                    return
                route = target.path or "/"
                if self.server.proxy_name == "httpHeld" and route == "/proxy/held-redirect":
                    owner.record(self.server.proxy_name, "held", route=route)
                    if owner.wait_for_release(self.connection, self.server.proxy_name, route, "redirect"):
                        owner.record(self.server.proxy_name, "redirect-released", route=route)
                        self.respond(302, {"Location": owner.urls["http"] + "/wms/capabilities130"})
                    self.close_connection = True
                    return
                if self.server.proxy_name == "httpHeld" and route.startswith("/proxy/hold/"):
                    owner.record(self.server.proxy_name, "held", route=route)
                    owner.wait_for_release(self.connection, self.server.proxy_name, route, route.rsplit("/", 1)[1])
                    self.close_connection = True
                    return
                if self.server.proxy_name == "httpHeld" and route == "/proxy/held-retry":
                    if owner.next_sequence(route) == 1:
                        owner.record(self.server.proxy_name, "held", route=route)
                        if owner.wait_for_release(self.connection, self.server.proxy_name, route, "retry"):
                            self.respond(503)
                        self.close_connection = True
                        return
                    owner.record(self.server.proxy_name, "retry-forward", route=route)
                    route = "/wms/capabilities130"
                port = target.port or 80
                if not owner.allowed(target.hostname, port):
                    owner.record(self.server.proxy_name, "target-rejected")
                    self.respond(502)
                    return
                upstream = owner.connect(port)
                try:
                    path = route + ("?" + target.query if target.query else "")
                    outgoing = [f"GET {path} HTTP/1.1"]
                    hop_headers = {"proxy-authorization", "proxy-connection", "connection", "keep-alive", "upgrade", "te", "trailer", "transfer-encoding"}
                    hop_headers.update(part.strip().lower() for part in self.headers.get("Connection", "").split(","))
                    for name, value in self.headers.items():
                        if name.lower() not in hop_headers:
                            outgoing.append(f"{name}: {value}")
                    outgoing.append("Connection: close")
                    upstream.sendall(("\r\n".join(outgoing) + "\r\n\r\n").encode("iso-8859-1"))
                    owner.record(self.server.proxy_name, "http-forward", route=route, authenticated=self.server.proxy_name == "httpAuth")
                    owner.relay(self.connection, upstream)
                finally:
                    owner.close_socket(upstream)
                self.close_connection = True

            def do_CONNECT(self):
                if not self.authorize():
                    return
                target = urlsplit("//" + self.path)
                if not target.hostname or target.port is None or not owner.allowed(target.hostname, target.port):
                    owner.record(self.server.proxy_name, "target-rejected")
                    self.respond(502)
                    return
                upstream = owner.connect(target.port)
                try:
                    self.connection.sendall(b"HTTP/1.1 200 Connection established\r\n\r\n")
                    owner.record(self.server.proxy_name, "connect", authenticated=self.server.proxy_name == "httpAuth")
                    owner.relay(self.connection, upstream)
                finally:
                    owner.close_socket(upstream)
                self.close_connection = True

        class SocksProxyHandler(BaseRequestHandler):
            def receive(self, num_bytes):
                content = bytearray()
                while len(content) < num_bytes and not owner.stop_event.is_set():
                    part = self.request.recv(num_bytes - len(content))
                    if not part:
                        raise ConnectionError("Fixture peer closed")
                    content.extend(part)
                if len(content) != num_bytes:
                    raise ConnectionError("Fixture is stopping")
                return bytes(content)

            def handle(self):
                try:
                    self.negotiate()
                except (BrokenPipeError, ConnectionError, TimeoutError, OSError, UnicodeError, ValueError):
                    pass

            def negotiate(self):
                version, num_methods = self.receive(2)
                if version != 5:
                    return
                methods = self.receive(num_methods)
                authenticated = self.server.proxy_name == "socks5Auth"
                method = 2 if authenticated else 0
                if method not in methods:
                    self.request.sendall(b"\x05\xff")
                    return
                self.request.sendall(bytes((5, method)))
                if authenticated:
                    version, num_username_bytes = self.receive(2)
                    username = self.receive(num_username_bytes)
                    num_password_bytes = self.receive(1)[0]
                    password = self.receive(num_password_bytes)
                    if version != 1 or username != FIXTURE_USERNAME.encode() or password != FIXTURE_PASSWORD.encode():
                        owner.record(self.server.proxy_name, "auth-rejected")
                        self.request.sendall(b"\x01\x01")
                        return
                    owner.record(self.server.proxy_name, "auth-accepted")
                    self.request.sendall(b"\x01\x00")
                version, command, reserved, address_type = self.receive(4)
                if version != 5 or command != 1 or reserved != 0:
                    return
                if address_type == 3:
                    hostname = self.receive(self.receive(1)[0]).decode("ascii")
                elif address_type == 1:
                    hostname = socket.inet_ntop(socket.AF_INET, self.receive(4))
                elif address_type == 4:
                    hostname = socket.inet_ntop(socket.AF_INET6, self.receive(16))
                else:
                    return
                port = int.from_bytes(self.receive(2), "big")
                if not owner.allowed(hostname, port):
                    owner.record(self.server.proxy_name, "target-rejected")
                    self.request.sendall(b"\x05\x02\x00\x01\x7f\x00\x00\x01\x00\x00")
                    return
                upstream = owner.connect(port)
                try:
                    if address_type == 3 and hostname == SYNTHETIC_HOST:
                        owner.record(self.server.proxy_name, "remote-dns")
                    owner.record(self.server.proxy_name, "socks-connect", remoteDns=address_type == 3, authenticated=authenticated)
                    self.request.sendall(b"\x05\x00\x00\x01\x7f\x00\x00\x01\x00\x00")
                    owner.relay(self.request, upstream)
                finally:
                    owner.close_socket(upstream)

        try:
            for name in ("http", "httpAuth", "httpSecond", "httpReject", "httpHeld", "socks5", "socks5Auth", "environmentTrap"):
                handler = SocksProxyHandler if name.startswith("socks5") else HttpProxyHandler
                server = OwnedServer(("127.0.0.1", 0), handler)
                server.proxy_name = name
                self.servers.append(server)
                self.proxies[name] = {"host": "127.0.0.1", "port": server.server_address[1]}
                thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.02}, name=f"fixture-{name}")
                thread.start()
                self.threads.append(thread)
        except BaseException:
            self.close()
            raise

    def record(self, proxy, event, **fields):
        with self.lock:
            with self.log.open("a", encoding="utf-8") as output:
                output.write(json.dumps({"proxy": proxy, "event": event, **fields}) + "\n")

    def allowed(self, hostname, port):
        # No arbitrary DNS or destination is ever contacted by this fixture.
        return hostname.lower() in ("localhost", "127.0.0.1", "::1", SYNTHETIC_HOST) and port in self.allowed_ports

    def next_sequence(self, name):
        with self.lock:
            ordinal = self.sequence_counts.get(name, 0) + 1
            self.sequence_counts[name] = ordinal
            return ordinal

    def track(self, connection):
        with self.lock:
            self.sockets.add(connection)

    def untrack(self, connection):
        with self.lock:
            self.sockets.discard(connection)

    def connect(self, port):
        connection = socket.create_connection(("127.0.0.1", port), timeout=1)
        connection.settimeout(1)
        self.track(connection)
        return connection

    def close_socket(self, connection):
        try:
            connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        connection.close()
        self.untrack(connection)

    def relay(self, client, upstream):
        deadline = time.monotonic() + 12
        while not self.stop_event.is_set() and time.monotonic() < deadline:
            ready, _, _ = select.select((client, upstream), (), (), 0.02)
            for source in ready:
                content = source.recv(65536)
                if not content:
                    return
                destination = upstream if source is client else client
                destination.sendall(content)

    def wait_for_release(self, client, proxy, route, name):
        deadline = time.monotonic() + 8
        while not self.stop_event.is_set() and time.monotonic() < deadline:
            if (self.control_directory / f"{name}.release").is_file():
                return True
            ready, _, _ = select.select((client,), (), (), 0.02)
            if ready:
                try:
                    if not client.recv(1, socket.MSG_PEEK):
                        self.record(proxy, "peer-closed", route=route)
                        return False
                except OSError:
                    self.record(proxy, "peer-closed", route=route)
                    return False
        return False

    def close(self):
        self.stop_event.set()
        for server in self.servers:
            server.shutdown()
        with self.lock:
            connections = tuple(self.sockets)
        for connection in connections:
            self.close_socket(connection)
        for server in self.servers:
            server.server_close()
        for thread in self.threads:
            thread.join(timeout=3)
            if thread.is_alive():
                raise RuntimeError("Proxy fixture listener did not stop")
        self.origins.close()
        with self.lock:
            if self.sockets:
                raise RuntimeError("Proxy fixture retained live sockets")
