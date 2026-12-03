"""Installed artifacts, production controls and native observations stay separate."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time
import uuid
from urllib.parse import unquote, urlsplit

sys.dont_write_bytecode = True
sys.stdout.reconfigure(encoding="utf-8")
sys.stderr.reconfigure(encoding="utf-8")
SOURCE = Path(__file__).resolve().parents[2]


def check_installed_document_links(destination):
    """Distributed guides and notices must be usable without the source checkout."""
    documents = ("share/doc/MapWeaver/BUILDING.md", "share/doc/MapWeaver/SDK.md",
                 "share/licenses/MapWeaver/THIRD_PARTY_NOTICES.md")
    for name in documents:
        document = destination / name
        for link in re.findall(r"\[[^\]\n]+\]\(([^)\n]+)\)", document.read_text(encoding="utf-8")):
            target = urlsplit(link)
            if target.scheme or target.netloc or not target.path:
                continue
            local = (document.parent / unquote(target.path)).resolve()
            if not local.is_relative_to(destination.resolve()) or not local.exists():
                raise RuntimeError(f"Unresolved installed link in {name}: {link}")


def run(command, log, environment=None, expected_success=True, timeout=90):
    result = subprocess.run([str(value) for value in command], env=environment, capture_output=True, timeout=timeout)
    log.write_bytes(result.stdout + result.stderr)
    if expected_success != (result.returncode == 0):
        raise RuntimeError(f"Unexpected exit {result.returncode}; see {log}")
    return (result.stdout + result.stderr).decode("utf-8", errors="replace")


def manifest(directory):
    return [{"path": str(file.relative_to(directory)).replace("\\", "/"), "bytes": file.stat().st_size,
             "sha256": hashlib.sha256(file.read_bytes()).hexdigest()}
            for file in sorted(directory.rglob("*")) if file.is_file()]


def install(arguments, work, component):
    destination = work / component
    run([arguments.cmake, "--install", arguments.build_root, "--prefix", destination,
         "--config", arguments.configuration, "--component", component], work / f"install-{component}.log")
    check_installed_document_links(destination)
    payload = manifest(destination)
    locked = json.loads((SOURCE / "dependencies/sources.lock.json").read_text(encoding="utf-8"))
    required_resources = {"proj.db": locked["generatedResources"]["projDatabase"],
                          "ca.pem": next(item for item in locked["artifacts"] if item["name"].startswith("cacert-"))}
    for name, identity in required_resources.items():
        resource = destination / "share/mapweaver" / name
        if resource.stat().st_size != identity["bytes"] or hashlib.sha256(resource.read_bytes()).hexdigest() != identity["sha256"]:
            raise RuntimeError(f"Installed resource differs from locked identity: {name}")
    for item in payload:
        name = item["path"].lower()
        if any(part in name for part in ("qt6test", "catch2", "/tests/", "/fixtures/", "openssl.exe", "private-key")):
            raise RuntimeError(f"Test payload escaped into {component}: {name}")
    (work / f"manifest-{component}.json").write_text(json.dumps(payload, indent=2), encoding="utf-8")
    return destination


def fixture(work, resources, openssl, *, signed_images=False):
    sys.path.insert(0, str(SOURCE / "tests/fixtures"))
    from generate_tls import generate_tls
    from server import FixtureServers
    tls = work / "tls"
    bundles = generate_tls(tls, openssl.resolve())
    for name in ("proj.db", "crs-resources.txt"):
        shutil.copyfile(resources / name, Path(bundles["trusted"]) / name)
    servers = FixtureServers(work, tls, signed_images=signed_images)
    return bundles, servers


def verify_sdk(arguments, work):
    original = install(arguments, work, "CoreSdk")
    relocated = work / "SDK 移位 空间"
    # Windows 安装刚写完时，目录可能仍被短暂打开。只在两端状态明确且是共享/拒绝访问时重试；
    # 不以复制代替移动，也不绕过权限，原前缀仍必须真正消失。
    deadline = time.monotonic() + 4
    while True:
        try:
            original.rename(relocated)
            break
        except PermissionError as error:
            if (os.name != "nt" or getattr(error, "winerror", None) not in (5, 32, 33) or not original.is_dir()
                    or relocated.exists() or time.monotonic() >= deadline):
                raise
            time.sleep(0.10)
    examples = relocated / "share/doc/MapWeaver/examples"
    if not (examples / "CMakeLists.txt").is_file() or not (examples / "wms_view/main.cpp").is_file():
        raise RuntimeError("Installed public C++14 example is missing")
    build = work / "example-build"
    trace = work / "example-configure.jsonl"
    run([arguments.cmake, "-S", examples, "-B", build, "-G", "Ninja", f"-DCMAKE_BUILD_TYPE={arguments.configuration}",
         f"-DCMAKE_PREFIX_PATH={relocated}", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", "--trace-expand", "--trace-format=json-v1",
         f"--trace-redirect={trace}"], work / "example-configure.log")
    for line in trace.read_text(encoding="utf-8").splitlines():
        command = json.loads(line)
        if command.get("cmd") == "find_package" and command["args"][0].lower() in {"qt6", "qt6test", "catch2", "python", "python3", "perl"}:
            raise RuntimeError("Public SDK example attempted GUI/test package discovery")
    run([arguments.cmake, "--build", build], work / "example-build.log")
    compilation = json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
    if not compilation or any(not any(flag in item["command"] for flag in ("/std:c++14", "-std:c++14", "-std=c++14")) for item in compilation):
        raise RuntimeError("Example did not actually compile as C++14")
    incompatible_configuration = "NOT_RUN"
    if os.name == "nt" and arguments.configuration == "Release":
        debug_build = work / "incompatible-debug-consumer"
        run([arguments.cmake, "-S", examples, "-B", debug_build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Debug",
             f"-DCMAKE_PREFIX_PATH={relocated}"], work / "incompatible-debug-configure.log")
        rejected = run([arguments.cmake, "--build", debug_build], work / "incompatible-debug-build.log", expected_success=False)
        if "LNK2038" not in rejected or "RuntimeLibrary" not in rejected:
            raise RuntimeError("Debug/Release rejection did not prove the dynamic CRT boundary")
        incompatible_configuration = "Debug consumer plus Release SDK rejected by native RuntimeLibrary mismatch"
    program = build / ("mapweaver_wms_view.exe" if os.name == "nt" else "mapweaver_wms_view")
    arcgis_example = build / ("mapweaver_arcgis_view.exe" if os.name == "nt" else "mapweaver_arcgis_view")
    # 缺少协议和主机的输入在受理前被拒绝，不产生网络请求或伪造的异步终态。
    rejected = run([arcgis_example, relocated / "share/mapweaver", "not-an-absolute-service-url"],
                   work / "arcgis-admission.log", expected_success=False)
    if len(rejected.strip().splitlines()) != 1 or not rejected.startswith("status=1 "):  # StatusCode::InvalidArgument
        raise RuntimeError("ArcGIS example did not report the original admission error exactly once")
    bundles, servers = fixture(work, relocated / "share/mapweaver", arguments.openssl)
    try:
        url = servers.urls["valid"] + "/scene/red/capabilities"
        output = run([program, bundles["trusted"], url, "parent", "", "image/png", "EPSG:4326", "10", "20", "70", "50", "3", "2"], work / "example-run.log")
        for expected in ("RGBA8 first pixel: 255 0 0 128", "White first pixel: 255 187 187 255", "Close: quiescent"):
            if expected not in output:
                raise RuntimeError(f"Installed example did not report expected real result: {expected}")
        if servers.counts.get("/scene/red/capabilities") != 1 or servers.counts.get("/scene/red/map") != 2:
            raise RuntimeError("Installed example did not perform discovery plus independent scene/refresh reads")
        directory = "/arcgis/rest/services"
        listed = run([arcgis_example, bundles["trusted"], servers.urls["valid"] + directory], work / "arcgis-directory.log")
        if "MapServer\tCity" not in listed or servers.counts.get(directory) != 1:
            raise RuntimeError("Installed ArcGIS example did not list the actual service directory")
        requests = [json.loads(line) for line in (work / "requests.jsonl").read_text(encoding="utf-8").splitlines()]
        for request in requests:
            if request["route"].endswith("/map"):
                parameters = dict(request["query"])
                if parameters.get("BBOX") != "20,10,50,70" or parameters.get("WIDTH") != "3" or parameters.get("HEIGHT") != "2":
                    raise RuntimeError("Installed example changed the requested axes or dimensions")
        run([program, work / "missing-resources", url], work / "missing-resources.log", expected_success=False)
        corrupted = work / "corrupt-resources"
        shutil.copytree(bundles["trusted"], corrupted)
        with (corrupted / "proj.db").open("r+b") as database:
            database.write(b"invalid resource")
        run([program, corrupted, url], work / "corrupt-resources.log", expected_success=False)
    finally:
        servers.close()
    return {"status": "PASS", "level": "installed public C++14 example", "relocated": True,
            "realSceneAndRefresh": True, "arcgisDirectoryAndAdmission": True, "missingAndCorruptResourcesRejected": True,
            "configuration": arguments.configuration, "otherConfigurations": "NOT_RUN", "incompatibleConfiguration": incompatible_configuration,
            "nativeInput": "NOT_RUN"}


def verify_controls(arguments, work):
    application = install(arguments, work, "Application")
    if not arguments.control_program or not arguments.qt_test_prefix or not arguments.qt_platform_prefix:
        raise RuntimeError("Production-control tests need explicit test program, QtTest and offscreen plugin locations")
    environment = os.environ.copy()
    environment["PATH"] = os.pathsep.join([str(application / "bin"), str(arguments.qt_test_prefix / "bin"), environment.get("PATH", "")])
    environment["PYTHONIOENCODING"] = "utf-8"
    environment["QT_QPA_PLATFORM"] = "offscreen"
    environment["QT_SCALE_FACTOR"] = "1"
    environment["QT_QPA_PLATFORM_PLUGIN_PATH"] = str(arguments.qt_platform_prefix / "plugins/platforms")
    evidence = work / "controls.json"
    environment["MAPWEAVER_PRODUCT_RECEIPT"] = str(evidence)
    run([sys.executable, SOURCE / "tests/scripts/run_fixture.py", "--openssl", arguments.openssl,
         "--program", arguments.control_program, "--work-root", work / "fixture", "--case", arguments.control_case,
         "--crs-resources", application / "share/mapweaver", "--qt-test"], work / "controls.log", environment)
    result = json.loads(evidence.read_text(encoding="utf-8"))
    result.update(status="PASS", nativeInput="NOT_RUN", standaloneApplication="NOT_RUN",
                  testOnlyPlugin="explicit offscreen plugin, not shipped in Application")
    return result


def verify_runtime(arguments, work):
    application = install(arguments, work, "Application")
    if os.name != "nt":
        return {"status": "NOT_RUN", "diagnostic": "Windows loader check does not certify another platform"}
    environment = os.environ.copy()
    environment["PYTHONIOENCODING"] = "utf-8"
    environment["PATH"] = os.pathsep.join([str(application / "bin"), str(Path(os.environ["SystemRoot"]) / "System32"), os.environ["SystemRoot"]])
    code = "import ctypes,os,sys; from pathlib import Path; root=Path(sys.argv[1]); suffix=sys.argv[2]; scope=os.add_dll_directory(str(root)); names=[f'Qt6{module}{suffix}.dll' for module in ('Core','Gui','Widgets')]+[f'platforms/qwindows{suffix}.dll',f'styles/qmodernwindowsstyle{suffix}.dll']; libraries=[ctypes.WinDLL(str(root/name)) for name in names]; print('Installed Qt, platform and native style dependency closure loaded')"
    run([sys.executable, "-I", "-c", code, application / "bin", "d" if arguments.configuration == "Debug" else ""], work / "runtime-load.log", environment)
    return {"status": "PASS", "level": "fresh-process Windows dependency loader", "nativeInput": "NOT_RUN"}


def verify_styles(arguments, work):
    application = install(arguments, work, "Application")
    environment = os.environ.copy()
    environment["PATH"] = os.pathsep.join([str(application / "bin"), str(arguments.qt_test_prefix / "bin"), environment.get("PATH", "")])
    environment["QT_QPA_PLATFORM_PLUGIN_PATH"] = str(arguments.qt_platform_prefix / "plugins/platforms")
    report = work / "styles.json"
    run([arguments.control_program, "--inspect-styles", "--style-root", application / "bin", "--output", report, "-platform", "windows"], work / "styles.log", environment, timeout=20)
    result = json.loads(report.read_text(encoding="utf-8"))
    if result.get("platform") != "offscreen" or not result.get("nativeDialogsDisabled") or not result.get("nativeStylesCreatable"):
        raise RuntimeError("Installed native styles could not be created in isolated headless process")
    missing = work / "empty-plugin-root"
    missing.mkdir()
    negative = work / "missing-styles.json"
    run([arguments.control_program, "--inspect-styles", "--style-root", missing, "--output", negative], work / "missing-styles.log", environment, expected_success=False, timeout=20)
    if json.loads(negative.read_text(encoding="utf-8")).get("nativeStylesCreatable"):
        raise RuntimeError("Missing installed plugin was masked by a developer style fallback")
    result.update(status="PASS", nativeInput="NOT_RUN", desktopAppearance="NOT_RUN")
    return result


def run_native(arguments, work):
    original = install(arguments, work, "Application")
    application = work / "Application 移位 空间"
    if not original.resolve().is_relative_to(work) or not application.resolve().is_relative_to(work):
        raise RuntimeError("Application relocation escaped the test workspace")
    original.rename(application)
    program = application / "bin/MapWeaver.exe"
    if os.name != "nt" or not program.is_file():
        raise RuntimeError("This native procedure requires the installed Windows application")
    bundles, servers = fixture(work, application / "share/mapweaver", arguments.openssl)
    config = work / "native-connections.json"
    # Synthetic, disposable bootstrap only. Native edit/save/reopen is separately observed.
    records = [{"id": str(uuid.uuid4()), "name": name, "protocol": "wms", "url": servers.urls["valid"] + f"/gui/{kind}/capabilities",
                "preferredVersion": "1.3.0", "allowHttp": False, "crsAliases": []}
               for kind, name in (("black", "黑色底图"), ("red", "半透明红色"), ("display-pattern", "像素图案"), ("held", "延迟取消"))]
    config.write_text(json.dumps({"schemaVersion": 1, "connections": records}, ensure_ascii=False, indent=2), encoding="utf-8")
    environment = os.environ.copy()
    for key in list(environment):
        if key.startswith("QT_"):
            environment.pop(key)
    environment["PATH"] = os.pathsep.join([str(application / "bin"), str(Path(os.environ["SystemRoot"]) / "System32"), os.environ["SystemRoot"]])
    log = (work / "native-application.log").open("wb")
    try:
        launches = []
        for launch in range(arguments.native_launches):
            process = subprocess.Popen([str(program), "--config", str(config), "--resources", bundles["trusted"]], env=environment, stdout=log, stderr=log)
            ready = {"pid": process.pid, "launch": launch + 1, "application": str(program), "configuration": str(config), "resources": bundles["trusted"],
                     "requests": str(work / "requests.jsonl"), "connectionUrls": [item["url"] for item in records],
                     "evidenceLevel": "installed standalone process; UI assertions require separate observations"}
            encoded = json.dumps(ready, ensure_ascii=False, indent=2)
            (work / "native-ready.json").write_text(encoded, encoding="utf-8")
            (work / f"native-launch-{launch + 1}.json").write_text(encoded, encoding="utf-8")
            print(encoded, flush=True)
            try:
                code = process.wait(timeout=arguments.native_seconds)
            except subprocess.TimeoutExpired:
                return {"status": "NEEDS_USER_CLOSE", "pid": process.pid, "nativeInput": "NOT_AUTOMATICALLY_ASSESSED"}
            launches.append({"pid": process.pid, "exitCode": code})
            if code != 0:
                break
        return {"status": "PROCESS_EXITED" if code == 0 else "FAIL", "exitCode": code,
                "launches": launches, "requestCounts": servers.counts, "nativeInput": "NOT_AUTOMATICALLY_ASSESSED"}
    finally:
        log.close()
        servers.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-root", type=Path, required=True)
    parser.add_argument("--work-root", type=Path, required=True)
    parser.add_argument("--cmake", type=Path, required=True)
    parser.add_argument("--openssl", type=Path, required=True)
    parser.add_argument("--configuration", choices=("Release", "Debug"), required=True)
    parser.add_argument("--mode", choices=("sdk", "controls", "runtime", "styles", "native"), required=True)
    parser.add_argument("--control-case", default="InstalledProductEndToEnd")
    parser.add_argument("--control-program", type=Path)
    parser.add_argument("--qt-test-prefix", type=Path)
    parser.add_argument("--qt-platform-prefix", type=Path)
    parser.add_argument("--native-seconds", type=int, default=900)
    parser.add_argument("--native-launches", type=int, choices=(1, 2), default=1)
    arguments = parser.parse_args()
    root = arguments.work_root.resolve()
    root.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="product 空间-", dir=root)).resolve()
    if not work.is_relative_to(root):
        raise RuntimeError("Product evidence escaped its workspace")
    result = {"status": "FAIL", "mode": arguments.mode}
    try:
        result = {"sdk": verify_sdk, "controls": verify_controls, "runtime": verify_runtime, "styles": verify_styles, "native": run_native}[arguments.mode](arguments, work)
    except Exception as error:
        result["diagnostic"] = str(error)
        raise
    finally:
        (work / "receipt.json").write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"Product receipt: {work / 'receipt.json'}", flush=True)
    return 0 if result["status"] in {"PASS", "PROCESS_EXITED"} else 1


if __name__ == "__main__":
    raise SystemExit(main())
