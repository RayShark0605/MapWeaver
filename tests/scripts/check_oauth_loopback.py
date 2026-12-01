"""用标准库浏览器请求实际 SDK 回环组件；合成 code/state 仅在受控内存与管道中往返，不写入回执。"""
import argparse
import http.client
from pathlib import Path
from queue import Queue
import socket
import subprocess
import threading
from urllib.parse import urlencode, urlsplit


def check_transaction(program, host, scenario, port=0):
    process = subprocess.Popen([str(program), host, str(port), scenario], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    ready = Queue()
    def read_ready():
        ready.put((process.stdout.readline().strip(), process.stdout.readline().strip()))
    threading.Thread(target=read_ready, daemon=True).start()
    try:
        address, state = ready.get(timeout=8)
        target = urlsplit(address)
        if not state or not target.port or (port and port != target.port):
            raise RuntimeError("Listener did not bind the declared loopback address")

        def request(path, fields, authority=None):
            client = http.client.HTTPConnection(target.hostname, target.port, timeout=3)
            try:
                client.request("GET", path + "?" + urlencode(fields), headers={"Host": authority or target.netloc})
                answer = client.getresponse()
                body = answer.read()
                assert answer.headers["Cache-Control"] == "no-store" and state.encode() not in body
                return answer.status
            finally:
                client.close()

        if scenario == "cancel":
            process.stdin.write("cancel\n")
            process.stdin.flush()
        else:
            fields = [("state", state), ("code", "synthetic +/ret"), ("iss", "https://issuer.example.invalid")]
            with socket.create_connection((target.hostname, target.port), timeout=3):
                # 空的预连接不能挡住第二个浏览器连接上的真正回调。
                assert request("/other", fields) == 400
                assert request(target.path, fields, "unrelated.example.invalid") == 400
                assert request(target.path, [("state", "other"), *fields[1:]]) == 400
                assert request(target.path, [*fields, ("code", "second")]) == 400
                assert request(target.path, [*fields[:2], ("iss", "https://other.example.invalid")]) == 400
                accepted = [("state", state), ("error", "access_denied")] if scenario == "denied" else fields
                assert request(target.path, accepted) == 200
        if process.wait(timeout=6) != 0:
            raise RuntimeError("Unexpected callback outcome")
        try:
            replay = socket.create_connection((target.hostname, target.port), timeout=1)
        except OSError:
            pass
        else:
            replay.close()
            raise RuntimeError("Listener remained open after completion")
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=3)
        process.stdin.close()
        process.stdout.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--program", type=Path, required=True)
    args = parser.parse_args()
    program = args.program.resolve(strict=True)
    with socket.socket() as held:
        held.bind(("127.0.0.1", 0))
        held.listen(1)
        fixed = held.getsockname()[1]
        subprocess.run([str(program), "127.0.0.1", str(fixed), "occupied"], check=True, timeout=5)
    # 对同一明确端口正向复核；未取得该端口不可改选其它端口。
    check_transaction(program, "127.0.0.1", "success", fixed)
    for case in ("denied", "cancel"):
        check_transaction(program, "127.0.0.1", case)
    check_transaction(program, "localhost", "success")
    if socket.has_ipv6:
        with socket.socket(socket.AF_INET6) as probe:
            try:
                probe.bind(("::1", 0))
            except OSError:
                print("IPv6 loopback unavailable: not run")
            else:
                check_transaction(program, "::1", "success")
    subprocess.run([str(program), "127.0.0.1", "0", "unregistered-port"], check=True, timeout=5)
    subprocess.run([str(program), "example.invalid", "0", "not-loopback"], check=True, timeout=5)
    print("PASS OAuth RFC vector, actual loopback binding, correlation, cancellation and single callback; no token exchange asserted")


if __name__ == "__main__":
    main()
