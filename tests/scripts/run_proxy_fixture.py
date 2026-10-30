"""Run one isolated proxy case without changing host proxy or trust settings."""

import argparse
import base64
import http.client
import json
import os
from pathlib import Path
import shutil
import socket
import ssl
import subprocess
import sys
import tempfile
import time
from urllib.parse import urlsplit

sys.dont_write_bytecode = True


def self_test(servers, resources):
    """Check the test infrastructure with standard-library clients only."""
    from proxy_server import FIXTURE_PASSWORD, FIXTURE_USERNAME, SYNTHETIC_HOST

    authorization = "Basic " + base64.b64encode(f"{FIXTURE_USERNAME}:{FIXTURE_PASSWORD}".encode()).decode()

    def http_request(name, https=False, authenticated=False, route="/wms/capabilities130"):
        endpoint = servers.proxies[name]
        headers = {"Proxy-Authorization": authorization} if authenticated else {}
        if https:
            context = ssl.create_default_context(cafile=str(Path(resources["trusted"]) / "ca.pem"))
            connection = http.client.HTTPSConnection(endpoint["host"], endpoint["port"], context=context, timeout=3)
            connection.set_tunnel("localhost", urlsplit(servers.urls["valid"]).port, headers=headers)
            target = route
            headers = {}
        else:
            connection = http.client.HTTPConnection(endpoint["host"], endpoint["port"], timeout=3)
            target = servers.urls["http"] + route
        try:
            connection.request("GET", target, headers=headers)
            response = connection.getresponse()
            content = response.read()
            if name == "httpAuth" and not authenticated:
                assert response.status == 407
            elif name in ("httpReject", "environmentTrap"):
                assert response.status == 502
            else:
                assert response.status == 200 and b"WMS_Capabilities" in content
        finally:
            connection.close()

    def receive(connection, count):
        content = bytearray()
        while len(content) < count:
            part = connection.recv(count - len(content))
            if not part:
                raise RuntimeError("SOCKS fixture closed during self-test")
            content.extend(part)
        return bytes(content)

    def socks_request(name):
        endpoint = servers.proxies[name]
        with socket.create_connection((endpoint["host"], endpoint["port"]), timeout=3) as connection:
            authenticated = name == "socks5Auth"
            method = 2 if authenticated else 0
            connection.sendall(bytes((5, 1, method)))
            assert receive(connection, 2) == bytes((5, method))
            if authenticated:
                username, password = FIXTURE_USERNAME.encode(), FIXTURE_PASSWORD.encode()
                connection.sendall(bytes((1, len(username))) + username + bytes((len(password),)) + password)
                assert receive(connection, 2) == b"\x01\x00"
            hostname = SYNTHETIC_HOST.encode()
            port = urlsplit(servers.urls["http"]).port
            connection.sendall(bytes((5, 1, 0, 3, len(hostname))) + hostname + port.to_bytes(2, "big"))
            assert receive(connection, 10)[:2] == b"\x05\x00"
            connection.sendall(f"GET /wms/capabilities130 HTTP/1.1\r\nHost: {SYNTHETIC_HOST}:{port}\r\nConnection: close\r\n\r\n".encode())
            response = http.client.HTTPResponse(connection)
            response.begin()
            assert response.status == 200 and b"WMS_Capabilities" in response.read()
            response.close()

    def wait_event(event, route):
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            with servers.lock:
                log_text = servers.log.read_text(encoding="utf-8")
            entries = [json.loads(line) for line in log_text.splitlines() if line]
            if any(entry["event"] == event and entry.get("route") == route for entry in entries):
                return
            time.sleep(0.01)
        raise RuntimeError("Held proxy did not reach the self-test barrier")

    http_request("http")
    http_request("httpAuth")
    http_request("httpAuth", authenticated=True)
    http_request("http", https=True)
    http_request("httpAuth", https=True, authenticated=True)
    http_request("httpReject")
    http_request("environmentTrap")
    socks_request("socks5")
    socks_request("socks5Auth")
    endpoint = servers.proxies["httpHeld"]
    route = "/proxy/hold/self-test"
    with socket.create_connection((endpoint["host"], endpoint["port"]), timeout=3) as connection:
        connection.sendall(f"GET {servers.urls['http']}{route} HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n".encode())
        wait_event("held", route)
    wait_event("peer-closed", route)

    def held_response(route, release, expected_status):
        with socket.create_connection((endpoint["host"], endpoint["port"]), timeout=3) as connection:
            connection.sendall(f"GET {servers.urls['http']}{route} HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n".encode())
            wait_event("held", route)
            (servers.control_directory / f"{release}.release").write_text("release\n", encoding="ascii")
            response = http.client.HTTPResponse(connection)
            response.begin()
            assert response.status == expected_status and response.read() == b""
            response.close()

    held_response("/proxy/held-redirect", "redirect", 302)
    held_response("/proxy/held-retry", "retry", 503)
    http_request("httpHeld", route="/proxy/held-retry")
    http_request("httpSecond")
    with servers.lock:
        log_text = servers.log.read_text(encoding="utf-8")
    entries = [json.loads(line) for line in log_text.splitlines() if line]
    assert sum(entry["event"] == "remote-dns" for entry in entries) == 2
    assert sum(entry["event"] == "connect" for entry in entries) == 2
    assert not any(entry.get("proxyAuthorizationPresent") or entry.get("credentialSentinelPresent") for entry in entries)
    print("Proxy infrastructure self-test: HTTP, CONNECT/TLS, SOCKS5 remote DNS, authentication, rejection, held redirect/retry and peer-close passed", flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--openssl", type=Path, required=True)
    program = parser.add_mutually_exclusive_group(required=True)
    program.add_argument("--program", type=Path)
    program.add_argument("--self-test", action="store_true")
    parser.add_argument("--work-root", type=Path, required=True)
    parser.add_argument("--case", default="fixture-self-test")
    parser.add_argument("--crs-resources", type=Path)
    parser.add_argument("--keep", action="store_true")
    arguments = parser.parse_args()
    if sys.version_info < (3, 12):
        raise RuntimeError("Proxy fixture requires Python 3.12 or later")
    fixture_source = Path(__file__).resolve().parent.parent / "fixtures"
    sys.path.insert(0, str(fixture_source))
    from generate_tls import generate_tls
    from proxy_server import FIXTURE_PASSWORD, FIXTURE_USERNAME, ProxyServers

    root = arguments.work_root.resolve()
    root.mkdir(parents=True, exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix="proxy-case-", dir=root)).resolve()
    if not directory.is_relative_to(root):
        raise RuntimeError("Proxy fixture escaped its explicit workspace")
    tls_directory = directory / "tls"
    resources = generate_tls(tls_directory, arguments.openssl.resolve())
    if arguments.crs_resources:
        for name in ("proj.db", "crs-resources.txt"):
            shutil.copyfile(arguments.crs_resources / name, Path(resources["trusted"]) / name)
    servers = ProxyServers(directory, tls_directory)
    return_code = 1
    try:
        metadata = directory / "fixture.json"
        metadata.write_text(json.dumps({"urls": servers.urls, "resources": resources, "proxies": servers.proxies, "proxyLog": str(servers.log), "requestLog": str(directory / "requests.jsonl"), "controlDirectory": str(servers.control_directory)}), encoding="utf-8")
        if arguments.self_test:
            self_test(servers, resources)
            return_code = 0
        else:
            environment = os.environ.copy()
            environment["MAPWEAVER_PROXY_FIXTURE"] = str(metadata)
            trap = servers.proxies["environmentTrap"]
            trap_url = f"http://{trap['host']}:{trap['port']}"
            for variable in ("HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "http_proxy", "https_proxy", "all_proxy"):
                environment[variable] = trap_url
            for variable in ("NO_PROXY", "no_proxy"):
                environment[variable] = ""
            environment["SSLKEYLOGFILE"] = str(directory / "forbidden-keylog")
            environment["SSL_CERT_FILE"] = str(tls_directory / "trusted/ca.pem")
            environment["SSL_CERT_DIR"] = str(directory / "forbidden-ca-search")
            result = subprocess.run([str(arguments.program.resolve()), arguments.case], env=environment, timeout=45)
            return_code = result.returncode
        (directory / "program-result.json").write_text(json.dumps({"exitCode": return_code, "case": arguments.case}), encoding="utf-8")
        if (directory / "forbidden-keylog").exists():
            raise RuntimeError("Backend wrote environment-driven TLS secrets")
    finally:
        servers.close()
    log_text = servers.log.read_text(encoding="utf-8")
    for sentinel in (FIXTURE_USERNAME, FIXTURE_PASSWORD, "wrong-proxy-password", base64.b64encode(f"{FIXTURE_USERNAME}:{FIXTURE_PASSWORD}".encode()).decode()):
        if sentinel in log_text:
            raise RuntimeError("Proxy fixture log contains a credential sentinel")
    entries = [json.loads(line) for line in log_text.splitlines() if line]
    if any(entry["event"] == "handler-error" for entry in entries):
        raise RuntimeError("Proxy fixture encountered an unexpected handler error")
    if any(entry.get("proxyAuthorizationPresent") or entry.get("credentialSentinelPresent") for entry in entries):
        raise RuntimeError("Proxy credentials reached the controlled origin")
    if not arguments.self_test and any(entry["proxy"] == "environmentTrap" for entry in entries):
        raise RuntimeError("Backend inherited an environment-driven proxy")
    if return_code == 0 and not arguments.keep:
        if not directory.resolve().is_relative_to(root):
            raise RuntimeError("Proxy fixture cleanup escaped its workspace")
        shutil.rmtree(directory)
    else:
        print(f"Proxy fixture artifacts: {directory}", flush=True)
    return return_code


if __name__ == "__main__":
    raise SystemExit(main())
