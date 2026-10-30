"""受控夹具验证离屏正式控件、清单全项报告和插件加载，不访问外网。"""

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.stdout.reconfigure(encoding="utf-8")
sys.stderr.reconfigure(encoding="utf-8")
SOURCE = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--program", type=Path, required=True)
    parser.add_argument("--resources", type=Path, required=True)
    parser.add_argument("--qt-prefix", type=Path, required=True)
    parser.add_argument("--qt-test-prefix", type=Path, required=True)
    parser.add_argument("--work-root", type=Path, required=True)
    parser.add_argument("--application-bin", type=Path)
    parser.add_argument("--canvas-crs", default="")
    arguments = parser.parse_args()
    arguments.work_root.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="headless-", dir=arguments.work_root)).resolve()
    if arguments.application_bin:
        environment = os.environ.copy()
        environment["PATH"] = os.pathsep.join([str(arguments.application_bin), str(arguments.qt_test_prefix / "bin"), environment.get("PATH", "")])
        environment["QT_QPA_PLATFORM_PLUGIN_PATH"] = str(arguments.qt_prefix / "plugins/platforms")
        result = subprocess.run([str(arguments.program.resolve()), "--inspect-styles", "--style-root", str(arguments.application_bin),
                                 "--output", str(work / "styles.json"), "-platform", "windows"], env=environment, capture_output=True, timeout=20)
        (work / "styles.log").write_bytes(result.stdout + result.stderr)
        if result.returncode:
            raise RuntimeError(f"Style probe failed: {work}")
        report = json.loads((work / "styles.json").read_text(encoding="utf-8"))
        if report["platform"] != "offscreen" or not report["nativeDialogsDisabled"] or not report["nativeStylesCreatable"]:
            raise RuntimeError(f"Installed styles are not actually creatable: {report}")
        print("Installed Windows styles created under isolated offscreen platform")
        return 0
    # HTTP-only fixture: no certificate generation or trust changes needed by this workflow.
    from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
    import threading

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_GET(self):
            from urllib.parse import urlsplit
            route = urlsplit(self.path).path
            if route == "/blocked":
                body, status = b"remote access denied", 403
            elif route == "/invalid":
                body, status = b"<WMS_Capabilities>", 200
            elif route == "/cgcs2000":
                body = (SOURCE / "tests/fixtures/wms/cgcs2000-111.xml").read_bytes()
                body = body.replace(b'xlink:href="map"', f'xlink:href="http://localhost:{self.server.server_port}/map"'.encode())
                status = 200
            elif route == "/map":
                import struct
                import zlib
                from urllib.parse import parse_qs
                query = parse_qs(urlsplit(self.path).query)
                width, height = int(query["WIDTH"][0]), int(query["HEIGHT"][0])
                def chunk(kind, value):
                    return struct.pack(">I", len(value)) + kind + value + struct.pack(">I", zlib.crc32(kind + value))
                body = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
                body += chunk(b"IDAT", zlib.compress((b"\0" + b"\xff\0\0\xff" * width) * height)) + chunk(b"IEND", b"")
                status = 200
            else:
                body = f'''<WMS_Capabilities version="1.3.0" xmlns="http://www.opengis.net/wms" xmlns:xlink="http://www.w3.org/1999/xlink">
<Service><Name>WMS</Name><Title>Controlled workflow</Title></Service><Capability><Request><GetMap><Format>image/png</Format>
<DCPType><HTTP><Get><OnlineResource xlink:href="http://localhost:{self.server.server_port}/map"/></Get></HTTP></DCPType></GetMap></Request>
<Layer><Title>Group</Title><CRS>CRS:84</CRS><EX_GeographicBoundingBox><westBoundLongitude>10</westBoundLongitude><eastBoundLongitude>20</eastBoundLongitude>
<southBoundLatitude>30</southBoundLatitude><northBoundLatitude>40</northBoundLatitude></EX_GeographicBoundingBox><Layer><Name>controlled</Name><Title>Controlled map</Title></Layer></Layer></Capability></WMS_Capabilities>'''.encode()
                if route == "/lowercase":
                    body = body.replace(b"CRS:84", b"epsg:4326")
                if route == "/parameterized":
                    body = body.replace(b"<Format>image/png</Format>", b"<Format>image/png; mode=24bit</Format>")
                if route == "/missing-time":
                    body = body.replace(b"<CRS>CRS:84</CRS>", b'<CRS>CRS:84</CRS><Dimension name="time" units="ISO8601">2026-01-01</Dimension>')
                if route in ("/projected-first", "/projected-only"):
                    body = body.replace(b"<CRS>CRS:84</CRS>", b"")
                    projected = b"<Layer><Name>projected</Name><Title>Needs projected extent</Title><CRS>EPSG:3857</CRS></Layer>"
                    ordinary = b"<Layer><Name>controlled</Name><Title>Controlled map</Title><CRS>CRS:84</CRS></Layer>" if route == "/projected-first" else b""
                    body = body.replace(b"<Layer><Name>controlled</Name><Title>Controlled map</Title></Layer>", projected + ordinary)
                status = 200
            self.send_response(status)
            self.send_header("Content-Type", "image/png" if route == "/map" else "text/xml")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    server = ThreadingHTTPServer(("localhost", 0), Handler)
    thread = threading.Thread(target=server.serve_forever)
    thread.start()
    try:
        listing = work / "urls.txt"
        routes = ("cgcs2000",) if arguments.canvas_crs else ("capabilities", "blocked", "invalid", "lowercase", "parameterized", "projected-first", "projected-only", "missing-time")
        listing.write_text("\ufeff\n" + "\n".join(f"http://localhost:{server.server_port}/{route}" for route in routes) + "\n", encoding="utf-8")
        output = work / "report"
        command = [sys.executable, SOURCE / "tests/scripts/run_wms_probe.py", "--program", arguments.program.resolve(), "--resources", arguments.resources.resolve(),
                   "--qt-prefix", arguments.qt_prefix.resolve(), "--qt-test-prefix", arguments.qt_test_prefix.resolve(), "--urls", listing, "--output", output, "--pause", "0", "--proxy-mode", "direct"]
        if arguments.canvas_crs:
            command.extend(["--canvas-crs", arguments.canvas_crs])
        result = subprocess.run([str(value) for value in command], capture_output=True, timeout=90)
        (work / "driver.log").write_bytes(result.stdout + result.stderr)
        expected_exit = 0 if arguments.canvas_crs else 1  # 混合服务失败仍须完整报告；重投影单例必须真正出图。
        if result.returncode != expected_exit:
            raise RuntimeError(f"Expected workflow exit {expected_exit}, received {result.returncode}: {work}")
        summary = json.loads((output / "summary.json").read_text(encoding="utf-8"))
        records = summary["services"]
        if arguments.canvas_crs:
            if len(records) != 1 or records[0]["result"] != "frame_complete":
                raise RuntimeError(f"Reprojection did not reach a complete frame: {records}")
            record = records[0]
            if record.get("initialCanvasCrs") != "EPSG:4490" or record.get("canvasCrs") != arguments.canvas_crs or record.get("crs") != "EPSG:4490" or not record.get("canvasCrsAccepted"):
                raise RuntimeError(f"The real CRS selector/source identity path was not preserved: {record}")
            operations = record.get("operations", [])
            if not operations or not operations[0]["isBallpark"] or operations[0]["hasAccuracy"] or not record.get("frameCurrent") or record.get("numNonTransparentPixels", 0) <= 0:
                raise RuntimeError(f"Actual approximate-frame quality is missing: {record}")
            if not record.get("closed") or record.get("platform") != "offscreen" or not record.get("nativeDialogsDisabled"):
                raise RuntimeError(f"Invalid offscreen lifecycle: {record}")
            print("PASS: real connection, initial CGCS2000 frame, CRS selector, 4326 frame and honest approximation quality")
            return 0
        if len(records) != 8 or [item["result"] for item in records] != ["frame_complete", "discovery_failed", "discovery_failed", "frame_complete", "frame_complete", "frame_complete", "needs_extent", "layer_admission_failed"]:
            raise RuntimeError(f"Unexpected workflow outcomes: {records}")
        if records[5].get("layerName") != "controlled":
            raise RuntimeError("The first layer with an unusable projected extent masked an automatically usable sibling")
        if records[7].get("selectionStatus", {}).get("code") != "UnsupportedInput":
            raise RuntimeError("Layer admission failure was mistaken for missing extent")
        for record in records:
            if record["platform"] != "offscreen" or not record["nativeDialogsDisabled"] or not record["closed"] or not record["dialogAccepted"]:
                raise RuntimeError(f"Not a complete headless production workflow: {record}")
        if records[0]["numSelectableLayers"] != 1 or records[0]["numSucceededLayers"] != 1 or records[0]["numNonTransparentPixels"] <= 0:
            raise RuntimeError("Successful discovery did not reach real pixels")
        if records[1]["discoveryStatus"]["code"] != "HttpError" or records[1]["numBrowserChildren"] != 1 or "403" not in records[1]["browserSummary"]:
            raise RuntimeError("HTTP refusal is not observable in the actual browser")
        if not (output / "001/frame.png").is_file() or not (output / "001/connection.png").is_file():
            raise RuntimeError("Offscreen screenshot artifacts are missing")
        print("PASS: real dialog, connection, browser, default layer, pixels, HTTP/XML failures and full mixed-service report")
    finally:
        server.shutdown()
        server.server_close()
        thread.join(timeout=10)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
