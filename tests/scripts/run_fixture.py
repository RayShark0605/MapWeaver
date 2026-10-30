"""Bounded fixture lifetime; secrets and generated private keys remain disposable."""

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--openssl", type=Path, required=True)
    parser.add_argument("--program", type=Path, required=True)
    parser.add_argument("--work-root", type=Path, required=True)
    parser.add_argument("--case", required=True)
    parser.add_argument("--crs-resources", type=Path)
    parser.add_argument("--sdk-consumer", action="store_true")
    parser.add_argument("--sdk-scene", action="store_true")
    parser.add_argument("--qt-test", action="store_true")
    arguments = parser.parse_args()
    fixture_source = Path(__file__).resolve().parent.parent / "fixtures"
    sys.path.insert(0, str(fixture_source))
    from generate_tls import generate_tls
    from server import FixtureServers

    root = arguments.work_root.resolve()
    root.mkdir(parents=True, exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix="HTTP 空间-", dir=root)).resolve()
    if not directory.is_relative_to(root):
        raise RuntimeError("Fixture escaped its explicit workspace")
    tls_directory = directory / "tls"
    resources = generate_tls(tls_directory, arguments.openssl.resolve())
    if arguments.crs_resources:
        for name in ("proj.db", "crs-resources.txt"):
            shutil.copyfile(arguments.crs_resources / name, Path(resources["trusted"]) / name)
    servers = FixtureServers(directory, tls_directory)
    try:
        metadata = directory / "fixture.json"
        metadata.write_text(json.dumps({"urls": servers.urls, "resources": resources, "requestLog": str(directory / "requests.jsonl")}), encoding="utf-8")
        environment = os.environ.copy()
        environment["MAPWEAVER_HTTP_FIXTURE"] = str(metadata)
        environment["HTTP_PROXY"] = servers.urls["http"]
        environment["HTTPS_PROXY"] = environment["HTTP_PROXY"]
        environment["ALL_PROXY"] = environment["HTTP_PROXY"]
        for variable in ("http_proxy", "https_proxy", "all_proxy"):
            environment[variable] = environment["HTTP_PROXY"]
        environment["NO_PROXY"] = ""
        environment["no_proxy"] = ""
        environment["SSLKEYLOGFILE"] = str(directory / "forbidden-keylog")
        environment["SSL_CERT_FILE"] = str(tls_directory / "trusted/ca.pem")
        environment["SSL_CERT_DIR"] = str(directory / "forbidden-ca-search")
        program_arguments = [resources["trusted"], servers.urls["valid"] + "/wms/warnings-http"] if arguments.sdk_consumer else [resources["trusted"], servers.urls["valid"] + "/scene/red/capabilities", "scene"] if arguments.sdk_scene else [arguments.case]
        if arguments.qt_test:
            qt_log = directory / "qt-test.txt"
            program_arguments += ["-o", str(qt_log) + ",txt"]
        result = subprocess.run([str(arguments.program.resolve()), *program_arguments], env=environment, timeout=35)
        if arguments.qt_test:
            if not qt_log.is_file():
                raise RuntimeError("QtTest did not produce its required result log")
            # Windows主题警告可能含本地编码字节；保留转义原文，不让日志打印改写用例结果。
            sys.stdout.reconfigure(errors="backslashreplace")
            print(qt_log.read_text(encoding="utf-8", errors="backslashreplace"), flush=True)
        (directory / "program-result.json").write_text(json.dumps({"exitCode": result.returncode, "case": arguments.case}), encoding="utf-8")
        if result.returncode:
            print(f"Native fixture program exit: {result.returncode}", flush=True)
        if (directory / "forbidden-keylog").exists():
            raise RuntimeError("Backend wrote environment-driven TLS secrets")
        if servers.counts.get("/forbidden-proxy", 0):
            raise RuntimeError("Backend used environment-driven proxy")
        if arguments.sdk_consumer and result.returncode == 0:
            if servers.counts.get("/wms/warnings-http", 0) != 1 or servers.counts.get("/wms/http-map", 0):
                raise RuntimeError("Installed consumer did not perform exactly the expected discovery")
        if arguments.sdk_scene and result.returncode == 0:
            if servers.counts.get("/scene/red/capabilities", 0) != 1 or servers.counts.get("/scene/red/map", 0) != 2:
                raise RuntimeError("Installed consumer did not perform exactly the scene and refresh reads")
    finally:
        servers.close()
    if result.returncode == 0:
        if not directory.resolve().is_relative_to(root):
            raise RuntimeError("Fixture cleanup escaped its workspace")
        shutil.rmtree(directory)
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
