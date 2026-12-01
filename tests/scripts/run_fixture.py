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
    parser.add_argument("--sdk-xyz", action="store_true")
    parser.add_argument("--sdk-xyz-regional", action="store_true")
    parser.add_argument("--sdk-xyz-fractional", action="store_true")
    parser.add_argument("--sdk-jpeg", action="store_true")
    parser.add_argument("--sdk-wmts", action="store_true")
    parser.add_argument("--sdk-arcgis", action="store_true")
    parser.add_argument("--sdk-arcgis-time", action="store_true")
    parser.add_argument("--sdk-service-dpi", action="store_true")
    parser.add_argument("--sdk-arcgis-quality", action="store_true")
    parser.add_argument("--sdk-wms-format", action="store_true")
    parser.add_argument("--sdk-png-sdr", action="store_true")
    parser.add_argument("--sdk-wmts-dimensions", action="store_true")
    parser.add_argument("--sdk-wmts-templates", action="store_true")
    parser.add_argument("--sdk-mixed-crs", action="store_true")
    parser.add_argument("--sdk-icc", action="store_true")
    parser.add_argument("--sdk-webp", action="store_true")
    parser.add_argument("--sdk-apng", action="store_true")
    parser.add_argument("--sdk-gif-bmp", action="store_true")
    parser.add_argument("--sdk-jpeg-icc", action="store_true")
    parser.add_argument("--sdk-gtiff", action="store_true")
    parser.add_argument("--sdk-signed-image", action="store_true")
    parser.add_argument("--sdk-oauth", action="store_true")
    parser.add_argument("--oauth-error", choices=("refused", "redirect"))
    parser.add_argument("--oauth-renew", choices=("rotate", "none", "refused", "redirect", "cancel", "revoke"))
    parser.add_argument("--sdk-dimensions", action="store_true")
    parser.add_argument("--sdk-auth", action="store_true")
    parser.add_argument("--sdk-basic", action="store_true")
    parser.add_argument("--sdk-query-key", action="store_true")
    parser.add_argument("--sdk-arcgis-token", action="store_true")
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
    servers = FixtureServers(directory, tls_directory, signed_images=arguments.sdk_signed_image or arguments.case == "SignedImageDirectoryAnchorAndStoredTargets")
    desktops = {"BrowserLoginAndProtectedReopen": "desktop-remember", "SessionLoginDoesNotSurviveReopen": "desktop-session",
                "ForgetWhileIssuerReplies": "desktop-forget", "RejectedRefreshIsNotReplayedOnReopen": "desktop-refused",
                "NoRefreshAuthorityRequiresNewLogin": "desktop-none"}
    servers.oauth_renewal = arguments.oauth_renew or desktops.get(arguments.case)
    servers.require_resource_credentials = arguments.case == "ScopedWmtsXyzAndArcGisKeepExportReferencesIndependent"
    servers.require_arcgis_token = arguments.sdk_arcgis_token or arguments.case in ("ArcGisIssuedAndFederatedTokensReadActualMapAndNeverReplayPosts", "ArcGisDesktopExpiresWithoutStoredPassword", "ArcGisDesktopCoalescesExplicitlyRememberedIssuerRenewal")
    try:
        metadata = directory / "fixture.json"
        metadata.write_text(json.dumps({"urls": servers.urls, "resources": resources, "requestLog": str(directory / "requests.jsonl")}), encoding="utf-8")
        environment = os.environ.copy()
        environment["MAPWEAVER_HTTP_FIXTURE"] = str(metadata)
        if arguments.case in desktops:
            environment["MAPWEAVER_TEST_BROWSER_PYTHON"] = sys.executable
            environment["MAPWEAVER_TEST_BROWSER_SCRIPT"] = str(Path(__file__).with_name("oauth_test_browser.py").resolve())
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
        program_arguments = [resources["trusted"], servers.urls["valid"] + "/wms/warnings-http"] if arguments.sdk_consumer else [resources["trusted"], servers.urls["valid"] + "/scene/identify/capabilities", "scene"] if arguments.sdk_scene else [arguments.case]
        if arguments.sdk_xyz:
            program_arguments = [resources["trusted"], servers.urls["valid"] + "/tiles/{z}/{x}/{y}.png", "xyz"]
        if arguments.sdk_xyz_regional or arguments.sdk_xyz_fractional:
            tile_variant = "fractional" if arguments.sdk_xyz_fractional else "hi"
            program_arguments = [resources["trusted"], servers.urls["valid"] + "/xyz-regional/" + tile_variant + "/{z}/{x}/{-y}.png", "xyz-fractional" if arguments.sdk_xyz_fractional else "xyz-regional"]
        if arguments.sdk_jpeg:
            program_arguments = [resources["trusted"], servers.urls["valid"] + "/jpeg-live/{z}/{x}/{y}.jpg", "jpeg"]
        if arguments.sdk_wmts:
            program_arguments = [resources["trusted"], servers.urls["valid"] + "/wmts/grid.xml", "wmts"]
        if arguments.sdk_arcgis:
            program_arguments = [resources["trusted"], servers.urls["valid"] + "/arcgis/rest/services", "arcgis"]
        if arguments.sdk_arcgis_time:
            program_arguments = [resources["trusted"], servers.urls["valid"] + "/arcgis/rest/services", "arcgis-time"]
        if arguments.sdk_service_dpi:
            program_arguments = [resources["trusted"], servers.urls["valid"], "service-dpi"]
        if arguments.sdk_arcgis_quality:
            program_arguments = [resources["trusted"], servers.urls["valid"], "arcgis-quality"]
        if arguments.sdk_wms_format:
            program_arguments = [resources["trusted"], servers.urls["valid"], "wms-format"]
        if arguments.sdk_wmts_templates:
            program_arguments = [resources["trusted"], servers.urls["valid"], "wmts-templates"]
        if arguments.sdk_mixed_crs:
            program_arguments = [resources["trusted"], servers.urls["valid"], "mixed-crs"]
        if arguments.sdk_wmts_dimensions:
            program_arguments = [resources["trusted"], servers.urls["valid"], "wmts-dimensions"]
        if arguments.sdk_png_sdr:
            program_arguments = [resources["trusted"], servers.urls["valid"], "png-sdr"]
        if arguments.sdk_icc:
            program_arguments = [resources["trusted"], servers.urls["valid"], "icc"]
        if arguments.sdk_webp:
            program_arguments = [resources["trusted"], servers.urls["valid"], "webp"]
        if arguments.sdk_apng:
            program_arguments = [resources["trusted"], servers.urls["valid"], "apng"]
        if arguments.sdk_gif_bmp:
            program_arguments = [resources["trusted"], servers.urls["valid"], "gif-bmp"]
        if arguments.sdk_jpeg_icc:
            program_arguments = [resources["trusted"], servers.urls["valid"], "jpeg-icc"]
        if arguments.sdk_gtiff:
            program_arguments = [resources["trusted"], servers.urls["valid"], "gtiff"]
        if arguments.sdk_signed_image:
            program_arguments = [resources["trusted"], servers.urls["valid"], "signed-image", servers.urls["http"], servers.urls["signed-cdn"]]
        if arguments.sdk_oauth:
            program_arguments = [resources["trusted"], servers.urls["valid"], "oauth-" + arguments.oauth_error if arguments.oauth_error else "oauth"]
            if arguments.oauth_renew:
                program_arguments[2] = "oauth-renew-" + arguments.oauth_renew
        if arguments.sdk_dimensions:
            program_arguments = [resources["trusted"], servers.urls["valid"] + "/scene/identify-dimensions-111/capabilities", "dimensions"]
        if arguments.sdk_auth:
            program_arguments = [resources["trusted"], servers.urls["valid"] + "/auth/service/capabilities", "auth"]
        if arguments.sdk_basic:
            program_arguments = [resources["trusted"], servers.urls["valid"] + "/auth/basic-legacy/capabilities", "basic"]
        if arguments.sdk_query_key:
            program_arguments = [resources["trusted"], servers.urls["valid"] + "/auth/query/capabilities", "query-key"]
        if arguments.sdk_arcgis_token:
            program_arguments = [resources["trusted"], servers.urls["valid"], "arcgis-token"]
        if arguments.qt_test:
            qt_log = directory / "qt-test.txt"
            program_arguments += ["-o", str(qt_log) + ",txt"]
        if arguments.sdk_oauth:
            from oauth_test_browser import run
            result = run(arguments.program.resolve(), program_arguments, environment, servers.urls["valid"], resources["trusted"], servers)
        else:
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
        if arguments.sdk_signed_image and result.returncode == 0:
            from signed_image_service import verify
            verify(servers.counts, directory / "requests.jsonl")
        if arguments.case == "SignedImageDirectoryAnchorAndStoredTargets" and result.returncode == 0:
            from signed_image_service import verify_desktop
            verify_desktop(servers.counts)
        if arguments.sdk_consumer and result.returncode == 0:
            if servers.counts.get("/wms/warnings-http", 0) != 1 or servers.counts.get("/wms/http-map", 0):
                raise RuntimeError("Installed consumer did not perform exactly the expected discovery")
        if (arguments.sdk_xyz or arguments.sdk_jpeg) and result.returncode == 0:
            path, extension = ("/jpeg-live/", "jpg") if arguments.sdk_jpeg else ("/tiles/", "png")
            reads = {route: count for route, count in servers.counts.items() if route.startswith(path)}
            if reads != {f"{path}1/{column}/{row}.{extension}": 2 for column in range(2) for row in range(2)}:
                raise RuntimeError("Installed XYZ consumer did not request precisely four tiles twice")
        if (arguments.sdk_xyz_regional or arguments.sdk_xyz_fractional) and result.returncode == 0:
            reads = {route: count for route, count in servers.counts.items() if route.startswith("/xyz-regional/")}
            if reads != {"/xyz-regional/" + tile_variant + "/3/0/1.png": 3} or servers.counts.get("/xyz-observed/forced-no-cache"):
                raise RuntimeError("Regional SDK expected top row encoded as 1 in a two-row matrix, without forced no-cache")
        if arguments.sdk_wmts and result.returncode == 0:
            from urllib.parse import unquote
            observed = {unquote(route): count for route, count in servers.counts.items() if route.startswith("/wmts/")}
            expected = {f"/wmts/rest/2020-09-05/level:A/{row}/{col}.png": 2 for col in range(2) for row in range(2)}
            expected.update({"/wmts/grid.xml": 1, "/wmts/pick/2020-09-05/level:A/1/1/2/1": 1})
            if observed != expected:
                raise RuntimeError("Installed WMTS consumer did not use the selected matrix, dimension and tile pixel")
        if arguments.sdk_arcgis and result.returncode == 0:
            base = "/arcgis/rest/services"
            expected = {base: 1, base+"/Raster": 1, base+"/City/MapServer": 1, base+"/Raster/Study/ImageServer": 1,
                        base+"/City/MapServer/export": 2, base+"/City/MapServer/identify": 1, base+"/Raster/Study/ImageServer/identify": 1,
                        "/arcgis-output/map/1/10/6.png": 1, "/arcgis-output/map/2/10/6.png": 1}
            expected.update({base+f"/Raster/Study/ImageServer/tile/7/{row}/{column}": 2 for row in range(2) for column in range(2)})
            if {path: count for path, count in servers.counts.items() if path.startswith("/arcgis")} != expected:
                raise RuntimeError("Installed consumer used the wrong ArcGIS resource, layer, LOD or image generation")
        if arguments.sdk_arcgis_time and result.returncode == 0:
            history = [json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()]
            for service, operation in (("City/MapServer", "export"), ("Raster/Study/ImageServer", "exportImage")):
                service_root = "/arcgis/rest/services/" + service
                operations = [item for item in history if item["route"] in (service_root + "/" + operation, service_root + "/identify")]
                if len(operations) != 4 or servers.counts.get(service_root + "/" + operation) != 2 or servers.counts.get(service_root + "/identify") != 2:
                    raise RuntimeError("Expected two dynamic exports and two identifies from each time-aware service")
                if any([value for key, value in item["query"] if key.casefold() == "time"] != ["1577923200000"] for item in operations):
                    raise RuntimeError("Installed consumer did not send the selected UTC millisecond identically")
            if any("/tile/" in item["route"] or ("/arcgis-output/" in item["route"] and ("/day2/" not in item["route"] or item.get("query"))) for item in history):
                raise RuntimeError("Temporal export used a cache tile or incorrectly rewrote its one-time output reference")
        if arguments.sdk_arcgis_token and result.returncode == 0:
            counts = servers.counts
            text = (directory / "requests.jsonl").read_text(encoding="utf-8")
            if counts.get("/token-fixture/portal/generateToken") != 2 or counts.get("/token-observed/exchange") != 1 or counts.get("/token-observed/anonymous-image") != 4 or counts.get("/arcgis/rest/services/City/MapServer/identify") != 2 or any(value in text for value in ("manual.resource", "server.exchanged", "portal.only", "sample +/")):
                raise RuntimeError("Installed ArcGIS issuer/resource requests or credential redaction differ")
        if arguments.sdk_gtiff and result.returncode == 0:
            from collections import Counter
            from urllib.parse import unquote
            source_path = "/gtiff-fixture"
            arc = source_path + "/arcgis/rest/services/Geo/Calibrated/ImageServer"
            xyz = source_path + "/xyz/0/0/0/"
            expected = Counter({xyz + "ground.png": 11, xyz + "native.tif": 3, xyz + "mask.tif": 2, xyz + "associated.tif": 2, source_path + "/wms": 1, source_path + "/wms-map": 2,
                                source_path + "/wms-info": 1, source_path + "/wmts.xml": 1, source_path + "/wmts-kvp": 1,
                                source_path + "/wmts-rest/metre:A/0/0.tif": 1, arc: 2, arc + "/exportImage": 6})
            for bad_or_good in ("plain", "near", "west-half", "over", "wrong-crs"):
                expected[xyz + bad_or_good + ".tif"] = 1
            for number, name in enumerate(("export-match", "export-none", "export-lz77", "export-jpeg0", "export-jpeg100", "export-wrong"), 1):
                expected[f"{source_path}/ref/{number}/{name}.tif"] = 1
            rows = [json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()]
            paths = Counter(unquote(item["route"]) for item in rows)
            exports = [dict(item["query"]) for item in rows if item["route"] == arc + "/exportImage"]
            codecs = [(q.get("compression", "").upper(), q.get("compressionQuality")) for q in exports]
            if paths != expected or codecs != [("", None), ("NONE", None), ("LZ77", None), ("JPEG", "0"), ("JPEG", "100"), ("", None)]:
                raise RuntimeError(f"TIFF source, retry, returned href or ImageServer compression changed: {dict(paths)} {codecs}")
            if any(q.get("format") != "tiff" or q.get("size") != "32,24" for q in exports) or any(item["query"] for item in rows if item["route"].startswith(source_path + "/ref/")):
                raise RuntimeError("Invalid TIFF export or leaked operation fields in subsequent image reference")
            print(f"PASS: {sum(paths.values())} physical TIFF requests; WMS and WMTS formats, AREA/POINT and tolerance, real ArcGIS grids/references and explicit TIFF compression", flush=True)
        if arguments.sdk_jpeg_icc and result.returncode == 0:
            tile = "/jpeg-icc-fixture/xyz/0/0/0/"
            expected = {tile + name + ".jpg": count for name, count in (("color", 3), ("gray", 1), ("native", 2), ("reference", 2), ("invalid", 1), ("twelve-bit", 1))}
            rows = [json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()]
            if dict(servers.counts) != expected or any(row.get("query") for row in rows):
                raise RuntimeError("JPEG ICC source, refresh and rejection traffic did not match the verified observations")
            print("PASS: 10 real XYZ tiles; genuine RGB/YCbCr/grayscale ICC, unchanged EXIF grid, 12-bit/late duplicate rejected, same encoded gray with and without profile", flush=True)
        if arguments.sdk_gif_bmp and result.returncode == 0:
            from collections import Counter
            from urllib.parse import unquote
            rows = [json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()]
            source_path = "/gif-bmp-fixture"
            xyz = source_path + "/xyz/0/0/0/"
            arc = source_path + "/arcgis/rest/services/"
            expected = Counter({source_path + "/wms": 1, source_path + "/wms-map": 3, source_path + "/wmts.xml": 1,
                                source_path + "/wmts-kvp": 1, source_path + "/wmts-rest/odd:A/0/0.gif": 1,
                                source_path + "/published/animated.gif": 2, source_path + "/published/reserved.bmp": 2,
                                xyz + "ground.png": 13})
            for sample in ("static87.gif", "animated.gif", "single-loop.gif", "local-only.gif", "core.bmp", "index1.bmp", "index2.bmp", "index4.bmp",
                           "index8.bmp", "rgb16.bmp", "rgb24.bmp", "top-down.bmp", "reserved.bmp", "masks16.bmp", "alpha32.bmp", "rle4.bmp", "rle8.bmp",
                           "holes4.bmp", "holes8.bmp", "late-outside.gif", "no-trailer.gif", "linked.bmp", "overlap.bmp", "overrun.bmp"):
                expected[xyz + sample] = 3 if sample == "animated.gif" else 2 if sample in ("local-only.gif", "alpha32.bmp", "holes4.bmp", "holes8.bmp") else 1
            for service_name, operation in (("MapServer", "export"), ("ImageServer", "exportImage")):
                service = arc + "Palettes/" + service_name
                expected[service], expected[service + "/" + operation] = 1, 2
                requests = [dict(row["query"]) for row in rows if row["route"] == service + "/" + operation]
                if [request.get("format") for request in requests] != ["bmp", "gif"] or any(request.get("size") != "17,9" or "compressionQuality" in request for request in requests):
                    raise RuntimeError("ArcGIS did not use each declared palette format and original request grid")
            for name in ("MixedGif", "MixedBmp"):
                service = arc + name + "/MapServer"
                expected[service], expected[service + "/tile/0/0/0"] = 1, 1
            paths = Counter(unquote(item["route"]) for item in rows)
            maps = [dict(row["query"]) for row in rows if row["route"] == source_path + "/wms-map"]
            if paths != expected or [q.get("FORMAT") for q in maps] != ["image/gif", "image/gif", "image/bmp"]:
                raise RuntimeError(f"GIF/BMP map, tile or body request paths disagree: {dict(paths)}")
            print(f"PASS: {sum(paths.values())} physical requests, real GIF/BMP palettes, sparse RLE, masks, previews and four declared protocol paths", flush=True)
        if arguments.sdk_apng and result.returncode == 0:
            from collections import Counter
            rows = [json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()]
            source_path = "/apng-fixture"
            xyz = source_path + "/xyz/0/0/0/"
            arc = source_path + "/arcgis/rest/services/StrictMixed/MapServer"
            expected = {xyz + "default.png": 3, xyz + "explicit.apng": 1, xyz + "wrapped.png": 1, xyz + "png-accepts-apng.apng": 1,
                        xyz + "ground.png": 4, xyz + "claimed.apng": 1, xyz + "plain.png": 1, xyz + "bad.apng": 1,
                        source_path + "/wms": 1, source_path + "/wms-map": 2, source_path + "/wms-info": 1, arc: 1, arc + "/tile/0/0/0": 1}
            paths = Counter(item["route"] for item in rows)
            if paths != expected:
                raise RuntimeError(f"APNG map, refresh, Identify or rejection request count disagrees: {dict(paths)}")
            for item in rows:
                if item["route"] in (source_path + "/wms-map", source_path + "/wms-info"):
                    fields = dict(item["query"])
                    if fields.get("FORMAT") != "image/apng" or fields.get("TIME") != "2025-01-02":
                        raise RuntimeError("Selected WMS APNG media or explicit time was lost")
            print("PASS: actual XYZ included -> separate poster -> static PNG; explicit APNG and PNG wrapping; WMS APNG maps+Identify; invalid and MIXED paths rejected", flush=True)
        if arguments.sdk_webp and result.returncode == 0:
            from collections import Counter
            from urllib.parse import unquote
            rows = [json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()]
            paths = Counter(unquote(item["route"]) for item in rows)
            source_path = "/webp-fixture"
            xyz = source_path + "/xyz/0/0/0/"
            arc = source_path + "/arcgis/rest/services/StrictMixed/MapServer"
            expected = {source_path + "/wms": 1, source_path + "/wms-map": 4, source_path + "/wmts.xml": 1,
                        source_path + "/wmts-kvp": 1, source_path + "/wmts-rest/local:A/0/0.webp": 1,
                        xyz + "animation.webp": 3, xyz + "base.png": 11, arc: 1, arc + "/tile/0/0/0": 1}
            for sample in ("small", "truncated", "not-webp", "wrong-mime", "damaged-icc", "oriented",
                           "exif-animation", "exif-no-tag", "exif-icc", "exif-broken", "exif-conflict", "exif-uncalibrated"):
                expected[xyz + sample + ".webp"] = 1
            for column in (0, 1):
                for name in ("partial-ground.png", "partial.webp"):
                    expected[f"{source_path}/xyz/0/{column}/0/{name}"] = 2
            if paths != expected:
                raise RuntimeError(f"WebP requests differ from the asserted map, tile, refresh or rejection paths: {dict(paths)}")
            maps = [dict(item["query"]) for item in rows if item["route"] == source_path + "/wms-map"]
            if [q.get("LAYERS") for q in maps] != ["lossless", "lossless", "lossy", "lossy-alpha"] or any(q.get("FORMAT") != "image/webp" or (q.get("WIDTH"), q.get("HEIGHT")) != ("32", "24") for q in maps):
                raise RuntimeError("Declared WebP WMS selection or physical request dimensions were lost")
            print(f"PASS: {sum(paths.values())} physical WebP requests; WMS 4 maps; WMTS KVP and REST; proper XYZ EXIF, ICC and animation grid; eight rejected images; partial mosaics and strict ArcGIS MIXED", flush=True)
        if arguments.sdk_icc and result.returncode == 0:
            counts = dict(servers.counts)
            base_path = "/icc-fixture"
            wanted = {"/wms": 1, "/wms-map": 3, "/tiles/warp/0/0/0": 1, "/tiles/plain-only/0/0/0": 2,
                      "/tiles/animation/0/0/0": 1, "/tiles/gray-profile/0/0/0": 1}
            wanted.update({"/png-wms": 1, "/png-wms-map": 2})
            for variant in ("png-gray-16", "png-rgb-16", "png-preview", "png-priority", "png-bad-primary"):
                wanted["/tiles/" + variant + "/0/0/0"] = 1
            for scheme in ("plain-first", "icc-first"):
                for column in (0, 1):
                    wanted[f"/tiles/{scheme}/0/{column}/0"] = 1
            if counts != {base_path + path: count for path, count in wanted.items()}:
                raise RuntimeError("Unexpected ICC physical requests: " + str(counts))
        if arguments.sdk_arcgis_quality and result.returncode == 0:
            rows = [json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()]
            service_path = "/arcgis/rest/services/Raster/Study/ImageServer"
            exports = [dict(item["query"]) for item in rows if item["route"] == service_path + "/exportImage"]
            verified = [(q["format"], q.get("compressionQuality"), q.get("mixed")) for q in exports]
            if verified != [("jpg", None, None), ("jpg", "0", None), ("jpg", "100", None), ("jpg", "100", None), ("jpgpng", "0", None), ("jpgpng", "75", "png")]:
                raise RuntimeError("Quality omission, zero, upper limit, refresh or mixed-body option did not round-trip")
            if (sum(r["route"] == service_path + "/identify" for r in rows) != 6 or sum(r["route"].startswith("/arcgis-output/quality/") for r in rows) != 6
                    or any(key.casefold() == "compressionquality" for r in rows if r["route"] != service_path + "/exportImage" for key, value in r["query"])):
                raise RuntimeError("Quality was sent to an ineligible operation or expected map and identify evidence is missing")
        if arguments.sdk_wms_format and result.returncode == 0:
            from wms_vendor_formats import verify
            verify([json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()])
        if arguments.sdk_wmts_templates and result.returncode == 0:
            from wmts_template_service import verify
            verify([json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()])
        if arguments.sdk_mixed_crs and result.returncode == 0:
            from mixed_services import verify_crs_sdk
            verify_crs_sdk([json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()])
        if arguments.sdk_wmts_dimensions and result.returncode == 0:
            from wmts_dimension_service import verify
            verify([json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()])
        if arguments.sdk_png_sdr and result.returncode == 0:
            from png_sdr_service import verify
            verify([json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()])
        if arguments.sdk_service_dpi and result.returncode == 0:
            rows = [json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()]
            def values(path, name):
                return [[v for k, v in row["query"] if k.casefold() == name.casefold()] for row in rows if row["route"] == path]
            for operation in ("map", "info"):
                if values("/scene/identify-dpi/" + operation, "FORMAT_OPTIONS") != [["dpi:144"], ["dpi:192"], [], ["dpi:144"], ["dpi:144"]]:
                    raise RuntimeError("Default, explicit, disabled or retained WMS DPI did not match the actual operation")
                if values("/scene/identify-dpi-fixed/" + operation, "FORMAT_OPTIONS") != [["dpi:144"]]:
                    raise RuntimeError("An equivalent fixed DPI was duplicated or not sent")
            if any(row["route"].endswith("/map") and any(tag in row["route"] for tag in ("dpi-conflict/", "dpi-duplicate/")) for row in rows):
                raise RuntimeError("Conflicting fixed vendor options reached the map server")
            arc = "/arcgis/rest/services/City/MapServer"
            if (values(arc + "/export", "dpi") != [["144"], ["192"], ["96"]]
                    or values(arc + "/identify", "imageDisplay") != [["8,6,144"], ["8,6,192"], ["8,6,96"]]):
                raise RuntimeError("MapServer export and identify used different effective display contexts")
            image = "/arcgis/rest/services/Raster/Study/ImageServer/"
            excluded = [r for r in rows if r["route"].startswith((arc + "/tile/", image, "/wmts/", "/tiles/"))]
            if (not all(any(r["route"].startswith(prefix) for r in excluded) for prefix in (arc + "/tile/", image + "exportImage", image + "identify", "/wmts/", "/tiles/"))
                    or any(k.casefold() in ("dpi", "format_options", "imageDisplay".casefold()) for r in excluded for k, v in r["query"])):
                raise RuntimeError("A tile or ImageServer operation received an inapplicable DPI field or was never exercised")
        if arguments.sdk_oauth and result.returncode == 0:
            expected = {"/oauth-fixture/authorize": 1, "/oauth-fixture/token": 1, "/oauth-observed/validated-proof": 1,
                        "/auth/service/capabilities": 1, "/auth/service/map": 2, "/auth/service/info": 1}
            if arguments.oauth_error:
                expected = {"/oauth-fixture/authorize": 1, "/oauth-fixture/token-" + arguments.oauth_error: 1, "/oauth-observed/validated-proof": 1}
            if arguments.oauth_renew:
                rotations = 3 if arguments.oauth_renew == "rotate" else 0
                posts = 0 if arguments.oauth_renew == "none" else max(rotations, 1)
                service = "/arcgis/rest/services/City/MapServer"
                expected = {"/oauth-fixture/authorize": 1, "/oauth-fixture/token": 1 + posts, "/oauth-observed/validated-proof": 1,
                            service: 1, service + "/export": 1 + rotations, service + "/identify": 1 + rotations,
                            "/oauth-observed/anonymous-output": 1 + rotations}
                if posts:
                    expected["/oauth-observed/refresh-post"] = posts
                for n in range(1 + rotations):
                    expected[f"/oauth-observed/resource-{n}"] = 3 if n == 0 else 2
                    expected[f"/arcgis-output/map/auth{n}/{n+1}/10/6.png"] = 1
            history = (directory / "requests.jsonl").read_text(encoding="utf-8")
            if servers.counts != expected or any(value in history for value in ("fixture.blue", "synthetic-refresh-private", "code_verifier", "code_challenge", "state=")):
                raise RuntimeError("Incorrect PKCE, resource reads, or fixture privacy boundary")
        if (arguments.sdk_basic or arguments.sdk_query_key) and result.returncode == 0:
            base = "/auth/basic-legacy" if arguments.sdk_basic else "/auth/query"
            multiplicity = 2 if arguments.sdk_basic else 1
            expected = {base+"/capabilities": multiplicity, base+"/map": 2*multiplicity, base+"/info": multiplicity}
            history = (directory/"requests.jsonl").read_text(encoding="utf-8")
            if {path: count for path, count in servers.counts.items() if path.startswith(base)} != expected or servers.counts.get("/observed/basic-legacy/wrong-credential", 0) != 0 or "map +/=" in history or "map%20%2B" in history:
                raise RuntimeError("Installed Basic/query-key consumer did not reproduce the expected protected requests")
        if arguments.sdk_auth and result.returncode == 0:
            expected = {"/auth/service/capabilities": 1, "/auth/service/map": 2, "/auth/service/info": 1}
            if {path: count for path, count in servers.counts.items() if path.startswith("/auth/")} != expected or "fixture.blue" in (directory / "requests.jsonl").read_text(encoding="utf-8"):
                raise RuntimeError("Installed identity was sent on an incorrect operation or was written in a URL")
        if arguments.sdk_scene and result.returncode == 0:
            if servers.counts.get("/scene/identify/capabilities", 0) != 1 or servers.counts.get("/scene/identify/map", 0) != 2 or servers.counts.get("/scene/identify/info", 0) != 1:
                raise RuntimeError("Installed consumer did not perform exactly the scene and refresh reads")
        if arguments.sdk_dimensions and result.returncode == 0:
            base = "/scene/identify-dimensions-111/"
            history = [json.loads(line) for line in (directory / "requests.jsonl").read_text(encoding="utf-8").splitlines()]
            queries = [dict(item["query"]) for item in history if item["route"] in (base + "map", base + "info")]
            if servers.counts.get(base + "map") != 2 or servers.counts.get(base + "info") != 1 or any((query.get("TIME"), query.get("ELEVATION"), query.get("DIM_Scenario")) != ("2026-01-02", "100", "Run + A") for query in queries):
                raise RuntimeError("Installed consumer lost WMS dimension values or changed the declared spelling")
    finally:
        servers.close()
    if result.returncode == 0:
        if not directory.resolve().is_relative_to(root):
            raise RuntimeError("Fixture cleanup escaped its workspace")
        shutil.rmtree(directory)
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
