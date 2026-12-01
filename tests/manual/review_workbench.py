"""在临时配置和本机受控 WMS 上手动验收安装版；只有显式 --interactive 才打开真实窗口。"""

import argparse
import json
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import struct
import subprocess
import tempfile
import threading
from urllib.parse import parse_qs, urlsplit
import uuid
import zlib


LAYERS = {
    "base": ("底图（黑）", bytes((0, 0, 0, 255))),
    "roads": ("道路（半透明红）", bytes((255, 0, 0, 128))),
    "water": ("水系（蓝）", bytes((0, 0, 255, 255))),
}


def png(width, height, pixel):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))
    rows = (b"\0" + pixel * width) * height
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 3)) + chunk(b"IEND", b""))


class ReviewService:
    def __init__(self, work):
        self.log = work / "review-requests.jsonl"
        self.lock = threading.Lock()
        owner = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *_):
                pass

            def do_GET(self):
                request = urlsplit(self.path)
                query = {key.upper(): values[0] for key, values in parse_qs(request.query).items()}
                operation = query.get("REQUEST", "").lower()
                if request.path != "/wms":
                    self.send_error(404)
                    return
                if operation == "getcapabilities":
                    data, content_type = owner.capabilities(), "text/xml; charset=utf-8"
                elif operation == "getmap":
                    try:
                        width, height = int(query["WIDTH"]), int(query["HEIGHT"])
                        if not (0 < width <= 4096 and 0 < height <= 4096):
                            raise ValueError("size")
                        data = png(width, height, LAYERS[query["LAYERS"]][1])
                    except (KeyError, ValueError):
                        self.send_error(400)
                        return
                    content_type = "image/png"
                elif operation == "getfeatureinfo":
                    try:
                        layer = query["QUERY_LAYERS"]
                        column, row = int(query["I"]), int(query["J"])
                        if layer != query["LAYERS"] or layer not in LAYERS or not (0 <= column < int(query["WIDTH"]) and 0 <= row < int(query["HEIGHT"])):
                            raise ValueError("source pixel")
                        properties = {"图层": LAYERS[layer][0], "源图列": column, "源图行": row}
                        data = json.dumps({"type": "Feature", "geometry": None, "id": f"{layer}-{column}-{row}", "properties": properties}, ensure_ascii=False).encode()
                    except (KeyError, ValueError):
                        self.send_error(400)
                        return
                    content_type = "application/geo+json; charset=UTF-8"
                else:
                    self.send_error(400)
                    return
                with owner.lock, owner.log.open("a", encoding="utf-8") as output:
                    output.write(json.dumps(query, ensure_ascii=False) + "\n")
                self.send_response(200)
                self.send_header("Content-Type", content_type)
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                try:
                    self.wfile.write(data)
                except (BrokenPipeError, ConnectionResetError):
                    pass

        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.server.daemon_threads = True
        self.url = f"http://127.0.0.1:{self.server.server_port}/wms"
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def capabilities(self):
        layers = "".join(f"<Layer><Name>{key}</Name><Title>{title}</Title></Layer>" for key, (title, _) in LAYERS.items())
        return f'''<?xml version="1.0" encoding="UTF-8"?>
<WMS_Capabilities version="1.3.0" xmlns="http://www.opengis.net/wms" xmlns:xlink="http://www.w3.org/1999/xlink">
<Service><Name>WMS</Name><Title>工作台验收</Title></Service><Capability><Request><GetMap><Format>image/png</Format>
<DCPType><HTTP><Get><OnlineResource xlink:href="{self.url}"/></Get></HTTP></DCPType></GetMap><GetFeatureInfo><Format>application/geo+json</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{self.url}"/></Get></HTTP></DCPType></GetFeatureInfo></Request>
<Layer queryable="1"><Title>示例图层</Title><CRS>CRS:84</CRS><EX_GeographicBoundingBox><westBoundLongitude>10</westBoundLongitude>
<eastBoundLongitude>70</eastBoundLongitude><southBoundLatitude>20</southBoundLatitude><northBoundLatitude>50</northBoundLatitude>
</EX_GeographicBoundingBox>{layers}</Layer></Capability></WMS_Capabilities>'''.encode("utf-8")

    def close(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--application", type=Path, required=True, help="安装后的正式 MapWeaver 可执行文件")
    parser.add_argument("--work-root", type=Path, required=True, help="专用于验收的输出目录")
    parser.add_argument("--interactive", action="store_true", required=True, help="由操作人明确打开安装版窗口")
    args = parser.parse_args()
    application = args.application.resolve(strict=True)
    args.work_root.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="review-", dir=args.work_root)).resolve()
    service = ReviewService(work)
    try:
        config = work / "connections.json"
        records = [{"id": str(uuid.uuid4()), "name": "工作台验收", "protocol": "wms", "url": service.url,
                    "preferredVersion": "1.3.0", "allowHttp": True, "crsAliases": []}]
        config.write_text(json.dumps({"schemaVersion": 1, "connections": records}, ensure_ascii=False), encoding="utf-8")
        direct = {"schemaVersion": 1, "mode": "direct", "type": "http", "host": "", "port": 0, "username": "", "bypassHosts": []}
        Path(str(config) + ".proxy.json").write_text(json.dumps(direct), encoding="utf-8")
        print("展开 WMS/WMTS → 工作台验收 → 示例图层。先双击黑底和红道路，再把蓝色水系拖到两者之间。", flush=True)
        print("应先看到紫色；隐藏道路应看到蓝色。选“识别要素”点击地图可核对属性里的源图列/行；可切换四种识别模式。关闭地图窗口即结束验收。", flush=True)
        result = subprocess.run([str(application), "--config", str(config)], cwd=work)
        print(f"程序退出码：{result.returncode}；本次请求和配置：{work}", flush=True)
        return result.returncode
    finally:
        service.close()


if __name__ == "__main__":
    raise SystemExit(main())
