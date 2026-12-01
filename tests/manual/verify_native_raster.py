"""在专用配置上核验真实栅格安装版；默认非输入桌面，人工点击仅限显式的前台场景。"""

import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import uuid


def main(default_case=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--application", type=Path, required=True)
    parser.add_argument("--openssl", type=Path, required=True)
    parser.add_argument("--work-root", type=Path, required=True)
    parser.add_argument("--case", choices=("xyz-fractional", "arcgis-time", "wms-dpi", "arcgis-dpi", "image-quality", "webp-preview", "apng-default", "gif-bmp", "icc-map", "png-icc", "jpeg-icc", "mixed-four", "wms-vendor", "signed-image", "gtiff-grid", "tiff-quality", "png-sdr", "mixed-crs", "wmts-templates", "oauth-preflight", "arcgis-oauth", "oauth-manual", "oauth-stored"), default=default_case, required=default_case is None)
    parser.add_argument("--allow-default-browser", action="store_true", help="仅供 arcgis-oauth：允许正式程序向本机模拟授权页发出一次系统浏览器请求")
    parser.add_argument("--human-click", action="store_true", help="仅供 oauth-manual：显示专用应用窗口，登录按钮只由使用者点击")
    parser.add_argument("--seed-helper", type=Path, help="oauth-stored 使用的离屏 DesktopOAuthTests 可执行文件，不安装到产品")
    parser.add_argument("--qt-product-prefix", type=Path)
    parser.add_argument("--qt-test-prefix", type=Path)
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("此检查需要原生 Windows、桌面访问和 .NET Framework 4.x")
    if args.allow_default_browser != (args.case == "arcgis-oauth"):
        parser.error("真实浏览器核验需要显式 --allow-default-browser；其他场景不能使用此选项")
    if args.human_click != (args.case == "oauth-manual"):
        parser.error("可见人工测试窗口需要单独的 --case oauth-manual --human-click")
    if (args.case == "oauth-stored") != all((args.seed_helper, args.qt_product_prefix, args.qt_test_prefix)):
        parser.error("oauth-stored 必须提供测试办理程序以及产品和测试 Qt 前缀")
    program = args.application.resolve(strict=True)
    scripts = Path(__file__).resolve().parent.parent / "scripts"
    sys.path.insert(0, str(scripts))
    sys.dont_write_bytecode = True
    from verify_product import fixture

    args.work_root.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix=args.case + "-", dir=args.work_root.resolve()))
    print(f"本次隔离核验：{work}", flush=True)
    framework = Path(os.environ["SystemRoot"]) / "Microsoft.NET/Framework64/v4.0.30319"
    worker = work / "NativeRasterObserver.exe"
    references = [framework / "WPF" / name for name in ("UIAutomationClient.dll", "UIAutomationTypes.dll", "WindowsBase.dll")]
    source = Path(__file__).with_name("NativeRasterObserver.cs").resolve()
    subprocess.run([str(framework / "csc.exe"), "/nologo", "/codepage:65001", "/target:exe", "/r:System.Drawing.dll",
                    *[f"/r:{reference}" for reference in references], f"/out:{worker}", str(source), str(source.with_name("NativeArcGisTime.cs")), str(source.with_name("NativeOAuthObserver.cs")), str(source.with_name("NativeServiceDpi.cs")), str(source.with_name("NativeWebp.cs")), str(source.with_name("NativeGifBmp.cs")), str(source.with_name("NativeMixedServices.cs")), str(source.with_name("NativeWmsVendor.cs")), str(source.with_name("NativeSignedImage.cs")), str(source.with_name("NativePngSdr.cs")), str(source.with_name("NativeWmtsTemplates.cs"))], cwd=work, check=True)
    bundles, servers = fixture(work, program.parent.parent / "share/mapweaver", args.openssl, signed_images=args.case == "signed-image")
    try:
        profile = {"kind": "regional", "crs": {"dialect": 0, "text": "EPSG:32650"},
                   "origin": [500000, 4200000], "tileSize": [256, 128], "pixelRatio": 1.5, "format": "image/png",
                   "subdomains": [], "constants": [], "attribution": "© 区域影像 <档案>", "attributionUrl": "https://example.invalid/map-terms",
                   "levels": [{"z": 3, "resolution": 10, "columns": 3, "rows": 2, "limits": [0, 0, 0, 0]}],
                   "displayBounds": [500000, 4198720, 502560, 4200000]}
        connection = {"id": str(uuid.uuid4()), "name": "分数倍率区域地图", "protocol": "xyz", "preferredVersion": "1.3.0", "allowHttp": False,
                      "url": servers.urls["valid"] + "/xyz-regional/live-fractional/{z}/{x}/{-y}.png", "crsAliases": [], "xyzProfile": profile}
        service = "/arcgis/rest/services/Raster/Study/ImageServer"
        if args.case == "image-quality":
            connection.update(name="渲染影像质量", protocol="arcgis-rest", url=servers.urls["valid"] + service + "?case=quality")
            del connection["xyzProfile"]
        if args.case == "tiff-quality":
            from gtiff_service import IMAGE
            service = IMAGE
            connection.update(name="TIFF 压缩影像", protocol="arcgis-rest", url=servers.urls["valid"] + service + "?case=desktop-jpeg")
            del connection["xyzProfile"]
        if args.case == "arcgis-time":
            connection.update(name="分时影像", protocol="arcgis-rest", url=servers.urls["valid"] + service + "?case=temporal")
            del connection["xyzProfile"]
        if args.case in ("wms-dpi", "arcgis-dpi"):
            arc = args.case == "arcgis-dpi"
            service = "/arcgis/rest/services/City/MapServer" if arc else "/scene/identify-dpi"
            connection.update(name="制图比例地图", protocol="arcgis-rest" if arc else "wms",
                              url=servers.urls["valid"] + service + ("?case=dpi" if arc else "/capabilities?SERVICE=WMS"), defaultServiceDpi=144)
            del connection["xyzProfile"]
        connections = [connection]
        if args.case == "wms-vendor":
            connection.update(name="混合格式地图", protocol="wms", url=servers.urls["valid"] + "/wms-format-fixture/mixed?SERVICE=WMS")
            del connection["xyzProfile"]
        if args.case == "signed-image":
            connection.update(name="签名图像目录", protocol="arcgis-rest", url=servers.urls["valid"] + "/signed-image-fixture/native-start")
            del connection["xyzProfile"]
            signed_target = servers.urls["signed-cdn"] + "/signed-image-fixture/native/allowed"
            (work / "signed-target.txt").write_text(signed_target, encoding="ascii")
        if args.case == "png-sdr":
            from png_sdr_service import make_native_connections
            connections = make_native_connections(servers.urls["valid"])
        if args.case == "mixed-crs":
            from mixed_services import make_crs_connections
            connections = make_crs_connections(servers.urls["valid"], native=True)
        if args.case == "wmts-templates":
            connections = [{key: value for key, value in dict(connection, id=str(uuid.uuid4()), name=label, protocol="wms",
                            url=servers.urls["valid"] + "/wmts-template-fixture/" + file + "?SERVICE=WMTS").items() if key != "xyzProfile"}
                           for label, file in (("模板双绑定", "both.xml"), ("模板仅 REST", "rest.xml"))]
        if args.case == "mixed-four":
            from mixed_services import make_connections
            connections = make_connections(servers.urls["valid"])
        if args.case == "gtiff-grid":
            grid = dict(profile, crs={"dialect":0,"text":"EPSG:3857"}, origin=[0,24], tileSize=[32,24], pixelRatio=1.0,
                        attribution="", attributionUrl="", levels=[{"z":0,"resolution":1,"columns":1,"rows":1}], displayBounds=[0,0,32,24])
            connections = [dict(connection, id=str(uuid.uuid4()), name=name, url=servers.urls["valid"] + "/gtiff-fixture/xyz/{z}/{x}/{y}/" + leaf, xyzProfile=dict(grid, format=mime))
                           for name, leaf, mime in (("TIFF 对照底图","ground.png","image/png"),("地理配准测试","native.tif","image/tiff"))]
        if args.case in ("webp-preview", "apng-default"):
            template = servers.urls["valid"] + ("/webp-fixture" if args.case == "webp-preview" else "/apng-fixture") + "/xyz/{z}/{x}/{y}/"
            grid = {"kind": "regional", "crs": {"dialect": 0, "text": "EPSG:3857"}, "origin": [0, 24], "tileSize": [32, 24],
                    "pixelRatio": 1.0, "subdomains": [], "constants": [], "attribution": "", "attributionUrl": "",
                    "levels": [{"z": 0, "resolution": 1, "columns": 1, "rows": 1, "limits": [0, 0, 0, 0]}], "displayBounds": [0, 0, 32, 24]}
            images = (("WebP 对照底图", "base.png", "image/png"), ("WebP 静态预览", "animation.webp", "image/webp")) if args.case == "webp-preview" else (("APNG 默认图", "default.png", "image/png"),)
            connections = [dict(connection, id=str(uuid.uuid4()), name=name, url=template + leaf, xyzProfile=dict(grid, format=mime)) for name, leaf, mime in images]
        if args.case == "gif-bmp":
            template = servers.urls["valid"] + "/gif-bmp-fixture/xyz/{z}/{x}/{y}/"
            grid = dict(profile, crs={"dialect": 0, "text": "EPSG:3857"}, origin=[0,9], tileSize=[17,9], pixelRatio=1.0,
                        attribution="", attributionUrl="", levels=[{"z":0,"resolution":1,"columns":1,"rows":1}], displayBounds=[0,0,17,9])
            connections = [dict(connection, id=str(uuid.uuid4()), name=name, url=template + leaf, xyzProfile=dict(grid, format=mime))
                           for name, leaf, mime in (("GIF BMP 对照底图", "ground.png", "image/png"), ("GIF 彩色背景", "animated.gif", "image/gif"), ("BMP 保留字节", "reserved.bmp", "image/bmp"))]
        if args.case in ("icc-map", "png-icc", "jpeg-icc"):
            grid = dict(profile, crs={"dialect": 0, "text": "EPSG:3857"}, origin=[0,24], tileSize=[32,24], pixelRatio=1.0,
                        attribution="", attributionUrl="", levels=[{"z":0,"resolution":1,"columns":1,"rows":1}], displayBounds=[0,0,32,24])
            images = (("ICC 对照底图", "/icc-fixture/tiles/plain-only/{z}/{x}/{y}", "image/png"),
                      ("Display P3 半透明红", "/icc-fixture/tiles/" + ("png-red" if args.case == "png-icc" else "warp") + "/{z}/{x}/{y}", "image/png" if args.case == "png-icc" else "image/webp"))
            if args.case == "jpeg-icc":
                images = (("JPEG 灰度配置", "/jpeg-icc-fixture/xyz/{z}/{x}/{y}/native.jpg", "image/jpeg"),)
            connections = [dict(connection, id=str(uuid.uuid4()), name=name, url=servers.urls["valid"] + path, xyzProfile=dict(grid, format=mime)) for name, path, mime in images]
        oauth = args.case in ("oauth-preflight", "arcgis-oauth", "oauth-manual", "oauth-stored")
        if oauth:
            service = "/arcgis/rest/services/City/MapServer"
            audience = servers.urls["valid"] + service
            issuer = servers.urls["valid"] + "/oauth-fixture"
            # 不给系统浏览器安装夹具 CA。只有本机发起授权的临时页面用 HTTP，换码与地图始终验证 HTTPS。
            authorization = servers.urls["http"].replace("localhost", "127.0.0.1") + "/oauth-fixture/authorize?tenant=Arc%2BGIS"
            connection.update(name="浏览器授权地图", protocol="arcgis-rest", url=audience)
            del connection["xyzProfile"]
            if args.case == "oauth-preflight":
                connections.append(dict(connection, id=str(uuid.uuid4()), name="匿名渲染预检"))
            else:
                servers.oauth_renewal = "desktop-native"
            connection["serviceAccess"] = {"method": "arcgis-oauth", "revision": str(uuid.uuid4()), "header": "", "remembered": True,
                "scopes": [{"url": audience, "role": role, "subpaths": True, "allowHttp": False} for role in ("catalog", "map", "tile", "identify")],
                "oauth": {"issuer": issuer, "authorize": authorization, "tokenEndpoint": issuer + "/token?tenant=Arc%2BGIS",
                          "clientId": "installed-public-client", "scope": "map.read", "host": "127.0.0.1", "port": 0, "ephemeral": True,
                          "path": "/map/callback", "resourceRoot": audience, "placement": 0, "allowHttpIssuer": True}}
        config = work / "connections.json"
        Path(str(config) + ".proxy.json").write_text(json.dumps({"schemaVersion": 1, "mode": "direct", "type": "http",
                                                "host": "", "port": 0, "username": "", "bypassHosts": []}), encoding="utf-8")
        if args.case == "oauth-stored":
            # 办理进程走正常对话框、真实回环和 DPAPI；安装版从文件恢复，不能用测试监听器伪造产品登录。
            metadata = work / "fixture.json"
            metadata.write_text(json.dumps({"urls": servers.urls, "resources": bundles, "requestLog": str(work / "requests.jsonl")}), encoding="utf-8")
            (work / "native-seed.intent").write_bytes(b"prepare synthetic OAuth connection")
            env = os.environ.copy()
            env.update(MAPWEAVER_HTTP_FIXTURE=str(metadata.resolve()), MAPWEAVER_TEST_BROWSER_PYTHON=sys.executable,
                       MAPWEAVER_TEST_BROWSER_SCRIPT=str(scripts / "oauth_test_browser.py"), QT_QPA_PLATFORM="offscreen",
                       QT_QPA_PLATFORM_PLUGIN_PATH=str(args.qt_product_prefix.resolve(strict=True) / "plugins/platforms"),
                       PATH=os.pathsep.join((str(args.qt_product_prefix.resolve() / "bin"), str(args.qt_test_prefix.resolve(strict=True) / "bin"), env["PATH"])))
            subprocess.run([str(args.seed_helper.resolve(strict=True)), "PrepareNativeLoginFixture"], cwd=work, env=env, timeout=45, check=True,
                           creationflags=subprocess.CREATE_NO_WINDOW)
        else:
            config.write_text(json.dumps({"schemaVersion": 1, "connections": connections}, ensure_ascii=False), encoding="utf-8")
        subprocess.run([str(worker), str(program), str(config), bundles["trusted"], str(work), args.case], cwd=work,
                       timeout=(1060 if args.human_click else 205 if args.case == "mixed-four" else 135), check=True, creationflags=subprocess.CREATE_NO_WINDOW)
        if args.case in ("arcgis-oauth", "oauth-manual", "oauth-stored"):
            time.sleep(3.2)  # 首次续期的短授权过期后，重启独立进程；此分支不调用系统浏览器。
            subprocess.run([str(worker), str(program), str(config), bundles["trusted"], str(work), "oauth-reopen"], cwd=work,
                           timeout=120, check=True, creationflags=subprocess.CREATE_NO_WINDOW)
        rows = [json.loads(line) for line in (work / "requests.jsonl").read_text(encoding="utf-8").splitlines()]
        observed = Counter(row["route"] for row in rows)
        receipt = {"applicationSha256": hashlib.sha256(program.read_bytes()).hexdigest(), "nativeApplicationExit": 0,
                   "input": "targeted messages on a non-input desktop", "requests": dict(observed), "case": args.case}
        if args.case == "xyz-fractional":
            if observed != {"/xyz-regional/live-fractional/3/0/1.png": 2, "/xyz-observed/localhost": 2}:
                raise RuntimeError(f"实际请求与两代的唯一有效瓦片不符：{observed}")
            receipt.update(sourceCrs="EPSG:32650", logicalTile=[256, 128], observedFixtureEncoding=[384, 192], servicePixelRatio=1.5,
                           screenBlueChannels=[91, 92], attribution="bottom-right, disappears on removal")
        elif args.case == "arcgis-time":
            exports = [item for item in rows if item["route"] == service + "/exportImage"]
            queries = [item for item in rows if item["route"] == service + "/identify"]
            images = [item for item in rows if item["route"].startswith("/arcgis-output/")]
            if (len(exports) < 2 or len(queries) != 1 or len(images) < 2 or any("/tile/" in item["route"] for item in rows)
                    or any([v for k, v in item["query"] if k.casefold() == "time"] != ["1577923200000"] for item in exports + queries)
                    or any("/image/day2/" not in item["route"] or item["query"] for item in images)):
                raise RuntimeError("安装版的出图、点查或当次图像地址与明确时刻不一致")
            receipt.update(sourceCrs="EPSG:3857", timeUtcMilliseconds=1577923200000, identifiedValue="day2",
                           screenGreenChannel=95, screenBlueChannels=[91, 92], dynamicExports=len(exports))
        elif args.case in ("wms-dpi", "arcgis-dpi"):
            arc = args.case == "arcgis-dpi"
            outputs = [dict(item["query"]) for item in rows if item["route"] == service + ("/export" if arc else "/map")]
            clicks = [dict(item["query"]) for item in rows if item["route"] == service + ("/identify" if arc else "/info")]
            key = "dpi" if arc else "FORMAT_OPTIONS"
            actual = [item.get(key) for item in outputs]
            expected = ["144", "192"] if arc else ["dpi:144", "dpi:192"]
            identified = [item.get("imageDisplay", "").split(",")[-1] if arc else item.get(key) for item in clicks]
            if (not actual or actual[0] != expected[0] or expected[1] not in actual or not set(actual) <= set(expected)
                    or expected[1] not in identified or any("/tile/" in item["route"] for item in rows)):
                raise RuntimeError("安装版实际出图、地图参数或点查 DPI 不匹配")
            receipt.update(connectionDefault=144, layerOverride=192, screenGreenChannels=[144, 192], exportedSettings=actual, identifiedSettings=identified)
        elif args.case in ("icc-map", "png-icc"):
            plain, wide = "/icc-fixture/tiles/plain-only/0/0/0", "/icc-fixture/tiles/" + ("png-red" if args.case == "png-icc" else "warp") + "/0/0/0"
            if set(observed) != {plain, wide} or observed[plain] < 3 or observed[wide] != 2:
                raise RuntimeError("原生颜色样本的两层加载和刷新未取得预期资源")
            receipt.update(sourceProfile="synthetic linear Display-P3 RGB", alpha="128/255", plainRgb=[32,64,96], compositeRgb=[207,14,62], channelTolerance=2)
        elif args.case == "jpeg-icc":
            if observed != {"/jpeg-icc-fixture/xyz/0/0/0/native.jpg": 2}:
                raise RuntimeError("原生 JPEG ICC 两代的实际地址或数量不符")
            receipt.update(unchangedEncodedGrayValue=119, embeddedLinearGrayDisplayed=182, untaggedDisplayed=119, channelTolerance=2)
        elif args.case == "gif-bmp":
            prefix = "/gif-bmp-fixture/xyz/0/0/0/"
            if (set(observed) != {prefix + suffix for suffix in ("ground.png", "animated.gif", "reserved.bmp")}
                    or observed[prefix + "animated.gif"] != 1 or observed[prefix + "reserved.bmp"] != 1 or observed[prefix + "ground.png"] < 3):
                raise RuntimeError("原生 GIF/BMP 路由、底图或图层切换不匹配")
            receipt.update(grid=[17,9], gifBackgroundRgb=[230,181,65], gifSolidRgb=[198,48,83], gifTransparentShowsBase=[33,71,107],
                           bmpOpaqueSamples=[[30,75,142],[183,108,50],[71,157,88],[156,61,135]])
        elif args.case == "png-sdr":
            from png_sdr_service import verify_native
            receipt.update(verify_native(rows, work))
        elif args.case == "mixed-crs":
            from mixed_services import verify_crs_native
            receipt.update(mixedCrs=verify_crs_native(rows, work))
        elif args.case == "wmts-templates":
            from wmts_template_receipt import verify_native
            receipt.update(verify_native(rows, work))
        elif args.case == "mixed-four":
            from mixed_services import verify_native
            receipt.update(verify_native(rows, work))
        elif args.case == "wms-vendor":
            from wms_vendor_formats import verify_native
            receipt.update(verify_native(rows, work))
        elif args.case == "gtiff-grid":
            ground, image = "/gtiff-fixture/xyz/0/0/0/ground.png", "/gtiff-fixture/xyz/0/0/0/native.tif"
            if set(observed) != {ground,image} or observed[image] != 3 or observed[ground] < 4:
                raise RuntimeError("GeoTIFF 安装版未经历匹配、错位拒绝与恢复三次真实取片")
            receipt.update(grid=[32,24], fileModels=["Area","Point-shifted","Point"], accepted=[True,False,True],
                           colorSequence=[[33,71,107],[42,113,168],[33,71,107],[186,72,101]], primaryPagePreview=True)
        elif args.case == "signed-image":
            from signed_image_service import verify_desktop
            verify_desktop(observed)
            config_bytes = config.read_text(encoding="utf-8")
            persisted = json.loads(config_bytes)["connections"]
            if len(persisted) != 1 or persisted[0].get("signedImageTargets") != [signed_target] or persisted[0].get("url") != connection["url"]:
                raise RuntimeError("正式连接编辑器未把路径范围写回原来保存的连接")
            if any(marker in config_bytes for marker in ("disposable", "?sig=", "generation=")) or any(row.get("query") for row in rows):
                raise RuntimeError("签名数据意外进入连接目录或请求观察日志")
            lines = (work / "signed-screen.txt").read_text(encoding="utf-8-sig").splitlines()
            if lines != ["denied=1,0", "allowed=63,157,93", "refreshed=34,113,167"]:
                raise RuntimeError("已安装程序的状态、刷新或屏幕像元未达到预期")
            receipt.update(savedOriginRemainsAnchor=True, explicitCdnPath=True, sourceImageSize=[32,24], exports=3,
                           signedImageGets=2, imageGetsBeforeConsent=0, screenGreen=[63,157,93], screenBlue=[34,113,167],
                           screenshots=["signed-denied.png", "signed-allowed.png", "signed-refreshed.png"], browserDispatches=0)
        elif args.case == "apng-default":
            if observed != {"/apng-fixture/xyz/0/0/0/default.png": 3}:
                raise RuntimeError("原生三代默认图的请求数量或路径不符")
            receipt.update(requestsMade=3, pixelColors=[[203, 39, 62], [22, 88, 194], [49, 170, 51]], staticPreview=[True, True, False])
        elif args.case == "webp-preview":
            base_path = "/webp-fixture/xyz/0/0/0/base.png"
            animation = "/webp-fixture/xyz/0/0/0/animation.webp"
            if set(observed) != {base_path, animation} or observed[animation] < 2 or observed[base_path] < 3:
                raise RuntimeError("WebP 底图、首展示叠加或刷新没有执行预期物理请求")
            receipt.update(canvas=[32, 24], firstFrameRect=[8, 6, 16, 12], ignoredOptionalAnimationBackground=True,
                           visibleBaseRgb=[33, 71, 107], solidRgb=[198, 48, 83], linearBlendedRgb=[37, 145, 102],
                           previewBadge="visible while overlay is present and removed with the layer")
        elif args.case == "tiff-quality":
            exports = [dict(item["query"]) for item in rows if item["route"] == service + "/exportImage"]
            expected = {service: 1, service + "/exportImage": 2, "/gtiff-fixture/ref/1/export-jpeg0.tif": 1, "/gtiff-fixture/ref/2/export-jpeg0.tif": 1}
            if (observed != expected or any(q.get("format", "").lower() != "tiff" or q.get("compression", "").upper() != "JPEG" or q.get("compressionQuality") != "0" for q in exports)
                    or any(key.lower() in ("compression", "compressionquality") for item in rows if item["route"] != service + "/exportImage" for key, _ in item["query"])):
                raise RuntimeError("正式 TIFF 导出的压缩、质量或当次图像引用不符")
            receipt.update(format="tiff", compression="JPEG", compressionQuality=0, sourceSize=[64,32], sampleRgb=[[186,61,39],[38,174,128]], channelTolerance=5)
        elif args.case == "image-quality":
            exports = [dict(item["query"]) for item in rows if item["route"] == service + "/exportImage"]
            if (len(exports) != 2 or any(q.get("format") != "jpg" or q.get("compressionQuality") != "0" for q in exports)
                    or observed["/arcgis-output/quality/0.jpg"] != 2 or any("/tile/" in r["route"] for r in rows)
                    or any(k.casefold() == "compressionquality" for r in rows if r["route"] != service + "/exportImage" for k, v in r["query"])):
                raise RuntimeError("原生 ImageServer 导出质量、刷新或附带字段不一致")
            receipt.update(format="jpg", compressionQuality=0, receivedJpegs=2, sampleRgb=[[186, 61, 39], [38, 174, 128]], channelTolerance=5)
        elif args.case == "oauth-preflight":
            if any(path.startswith("/oauth-") for path in observed) or (work / "default-browser-requested.once").exists() or observed[service + "/export"] != 1:
                raise RuntimeError("预检不应分派浏览器或向发行方发请求；匿名出图必须单独完成")
            receipt.update(browserDispatches=0, loginDialog="checked then canceled", anonymousScreenGreen=70)
        else:
            expected = {"/oauth-fixture/authorize": 1, "/oauth-observed/validated-proof": 1, "/oauth-fixture/token": 3,
                        "/oauth-observed/refresh-post": 2, "/oauth-observed/reused-or-wrong-refresh": 0}
            automatic = (work / "default-browser-requested.once").exists()
            manual = (work / "manual-ready.txt").exists()
            if (automatic != (args.case == "arcgis-oauth") or manual != args.human_click or any(observed[key] != count for key, count in expected.items())
                    or any(not any(key.startswith("/arcgis-output/map/auth" + str(number) + "/") for key in observed) for number in range(3))
                    or len(list(Path(str(config) + ".credentials").glob("*.bin"))) != 1):
                raise RuntimeError("原生应用的默认浏览器、PKCE、续期、重启或受保护导出证据不匹配")
            receipt.update(browserDispatches=1, systemDefault=True, issuer="loopback fixture", initialPkceExchanges=1,
                           refreshPosts=2, nativeProcesses=2, screenGreenChannels=[60, 85, 110], screenBlueChannels=[91, 92, 93])
            if args.human_click:
                receipt.update(input="user click on visible installed application; other actions targeted to the dedicated instance", automaticLoginInputs=0)
            if args.case == "oauth-stored":
                receipt.update(browserDispatches=0, systemDefault=False, initialGrant="separate Qt fixture browser and real DPAPI", automaticLoginInputs=0)
        (work / "native-result.json").write_text(json.dumps(receipt, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"通过：{args.case} 安装版窗口的实际像元、业务请求与正常退出。")
    finally:
        servers.close()


if __name__ == "__main__":
    main()
