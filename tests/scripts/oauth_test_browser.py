"""隔离的协议测试浏览器：只允许该夹具的授权端与 SDK 已绑定的回环地址，不读浏览器账户。"""
import http.client
from pathlib import Path
from queue import Queue
import ssl
import subprocess
import threading
import time
from urllib.parse import parse_qs, urlsplit


def follow(address_url, base, resources):
    address = urlsplit(address_url)
    allowed = urlsplit(base)
    if address.scheme != "https" or address.netloc != allowed.netloc or address.path != "/oauth-fixture/authorize":
        raise RuntimeError("SDK did not expose a URL for the configured fixture issuer")
    fields = parse_qs(address.query)
    if any(key in fields for key in ("code_verifier", "client_secret", "access_token", "refresh_token")):
        raise RuntimeError("A secret was included in the browser authorization request")
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    tls.load_verify_locations(cafile=str(Path(resources) / "ca.pem"))
    issuer = http.client.HTTPSConnection(allowed.hostname, allowed.port, context=tls, timeout=5)
    try:
        issuer.request("GET", address.path + "?" + address.query)
        reply = issuer.getresponse()
        location = reply.headers.get("Location", "")
        reply.read()
        if reply.status != 302:
            raise RuntimeError("Controlled authorization server rejected the request")
    finally:
        issuer.close()
    target = urlsplit(location)
    actual = urlsplit(fields["redirect_uri"][0])
    if (target.scheme, target.netloc, target.path) != (actual.scheme, actual.netloc, actual.path) or target.hostname != "127.0.0.1" or target.scheme != "http":
        raise RuntimeError("Issuer did not return to the current SDK listener")
    browser = http.client.HTTPConnection(target.hostname, target.port, timeout=5)
    try:
        browser.request("GET", target.path + "?" + target.query)
        page = browser.getresponse()
        page.read()
        if page.status != 200:
            raise RuntimeError("Registered callback did not accept this state and code")
    finally:
        browser.close()


def run(program, args, environment, base, resources, servers):
    proc = subprocess.Popen([str(program), *args], env=environment, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding="utf-8")
    pending = Queue()
    threading.Thread(target=lambda: pending.put(proc.stdout.readline().strip()), daemon=True).start()
    try:
        follow(pending.get(timeout=12), base, resources)
        if servers.oauth_renewal in ("cancel", "revoke"):
            limit = time.monotonic() + 12
            while not servers.counts.get("/oauth-observed/refresh-post") and time.monotonic() < limit and proc.poll() is None:
                time.sleep(0.01)
            if not servers.counts.get("/oauth-observed/refresh-post"):
                raise RuntimeError("No refresh POST was observed before cancellation")
            proc.stdin.write("invalidate\n")
            proc.stdin.flush()
            threading.Thread(target=lambda: pending.put(proc.stdout.readline().strip()), daemon=True).start()
            if pending.get(timeout=3) != "invalidated":
                raise RuntimeError("The consumer did not invalidate the in-flight refresh")
            servers.oauth_release.set()
        return subprocess.CompletedProcess([str(program)], proc.wait(timeout=23))
    finally:
        servers.oauth_release.set()
        if proc.poll() is None:
            proc.kill()
            proc.wait(timeout=4)
        proc.stdout.close()
        proc.stdin.close()


if __name__ == "__main__":
    import json
    import os
    import sys
    # 测试进程的 URL handler 通过匿名管道交接，不在命令行、日志或系统关联中保存 state。
    metadata = json.loads(Path(os.environ["MAPWEAVER_HTTP_FIXTURE"]).read_text(encoding="utf-8"))
    follow(sys.stdin.readline().strip(), metadata["urls"]["valid"], metadata["resources"]["trusted"])
