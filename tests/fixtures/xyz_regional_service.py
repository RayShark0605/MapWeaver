"""F05/F19 区域 XYZ：路由和颜色由夹具独立计算，不复用客户端格网或模板展开器。"""
import re
from urllib.parse import parse_qsl, urlsplit
from generate_png import png


def respond(handler, owner, route, generation):
    cache_directives = ",".join(handler.headers.get_all("Cache-Control", []) + handler.headers.get_all("Pragma", [])).lower()
    if "no-cache" in cache_directives:
        owner.record("/xyz-observed/forced-no-cache")
    edge_tile = re.fullmatch(r"/xyz-regional/edges/7/([0-3])/([0-3])\.png", route)
    if edge_tile:
        column, row = map(int, edge_tile.groups())
        if column not in (1, 2) or row not in (1, 2):
            handler.respond(404, b"missing neighboring tile")
        else:
            pixels = bytes((40 * column, 50 * row, 71, 255)) * (16 * 16)
            handler.respond(200, png(16, 16, pixels), {"Content-Type": "image/png"})
        return
    matched = re.fullmatch(r"/xyz-regional/(forward|reverse|hi|single|square|square-hi|fractional|live-fractional|decimal)/(\d+)/(\d+)/(\d+)\.png", route)
    if not matched:
        handler.respond(404, b"unknown tile")
        return
    mode = matched[1]
    zoom, column, row = map(int, matched.groups()[1:])
    columns, rows = (3, 2) if zoom == 3 else (7, 5) if zoom == 11 else (0, 0)
    if not 0 <= column < columns or not 0 <= row < rows:
        handler.respond(404, b"outside actual matrix")
        return
    host = handler.headers.get("Host", "").split(":")[0]
    if host in ("localhost", "127.0.0.1"):
        owner.record("/xyz-observed/" + host)
    if mode in ("forward", "reverse"):
        query = parse_qsl(urlsplit(handler.path).query, keep_blank_values=True)
        if query != [("season", "summer +/东")]:
            handler.respond(400, b"unbound or misencoded season")
            return
        actual_row = rows - 1 - row if mode == "reverse" else row
        width, height = 512, 256
        color = bytes((20 + 35*column, 40 + 50*actual_row, 60 + zoom, 255))
        pixels = color * (width * height)
    else:
        width, height = {"single": (256, 128), "hi": (512, 256), "square": (256, 256),
                         "square-hi": (512, 512), "fractional": (384, 192), "live-fractional": (384, 192), "decimal": (110, 220)}[mode]
        # 每一格地面距离中的编码样本数不同，四个象限的地面边界始终不变。
        blue = 90 + ((generation - 1) % 100) + 1 if mode == "live-fractional" else 91
        top = bytes((28, 65, blue, 255))*(width//2) + bytes((130, 65, blue, 255))*(width//2)
        lower = bytes((28, 165, blue, 255))*(width//2) + bytes((130, 165, blue, 255))*(width//2)
        pixels = top*(height//2) + lower*(height//2)
    handler.respond(200, png(width, height, pixels), {"Content-Type": "image/png"})
