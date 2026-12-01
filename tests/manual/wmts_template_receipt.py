"""以各次真实窗口读色时的 HTTP 账本边界核对绑定，不把同时重绘的原有图层误作回退。"""
from collections import Counter
from pathlib import Path

ROOT = "/wmts-template-fixture/"


def verify_native(rows,work):
    directory=Path(work)
    def read(name):
        return [line.split("=",1) for line in (directory/name).read_text(encoding="utf-8-sig").splitlines()]
    bounds=read("wmts-template-boundaries.txt")
    if [stage for stage,_ in bounds]!=["automatic","explicit-rest","info-a","ambiguity","only-rest"]:
        raise AssertionError("WMTS 模板原生阶段不完整")
    def classify(row):
        route=row["route"]
        if not route.startswith(ROOT):
            raise AssertionError("WMTS 选择器不应试探额外服务："+route)
        tail=route[len(ROOT):]
        if tail=="kvp":
            request={k.upper():v for k,v in row["query"]}.get("REQUEST")
            if request not in ("GetTile","GetFeatureInfo"):
                raise AssertionError("未预期的 KVP 操作")
            return "kvp-"+request
        for key in ("a/map/","b/map/","a/info/","b/info/"):
            if tail.startswith(key):
                return key.rstrip("/")
        if tail in ("both.xml","rest.xml"):
            return tail
        raise AssertionError("未声明的模板选择触发了网络读取："+tail)
    classes=[classify(row) for row in rows]
    marks=dict((stage,int(value)) for stage,value in bounds)
    if list(marks.values())!=sorted(marks.values()) or marks["only-rest"]>len(rows):
        raise AssertionError("WMTS 窗口与物理记录顺序不一致")
    pre=Counter(classes[:marks["automatic"]])
    if pre!=Counter({"both.xml":1,"kvp-GetTile":1}):
        raise AssertionError("有 KVP 的普通添加不应先试探 REST："+str(pre))
    advanced=Counter(classes[marks["automatic"]:marks["explicit-rest"]])
    if advanced["b/map"]<1 or set(advanced)-{"b/map","kvp-GetTile"}:
        raise AssertionError("指定模板 B 后还尝试了其它模板")
    point=Counter(classes[marks["explicit-rest"]:marks["info-a"]])
    if point["a/info"]!=1 or set(point)-{"b/map","kvp-GetTile","a/info"}:
        raise AssertionError("地图模板 B 的点查未独立选择 A")
    pending=Counter(classes[marks["info-a"]:marks["ambiguity"]])
    if pending["rest.xml"]!=1 or set(pending)-{"rest.xml","b/map","kvp-GetTile"}:
        raise AssertionError("未处理模板歧义前已经取图")
    chosen=Counter(classes[marks["ambiguity"]:])
    if chosen["a/map"]<1 or set(chosen)-{"a/map","b/map","kvp-GetTile"}:
        raise AssertionError("无 KVP 的多模板选择没有读取人工选定 A")
    colors=dict(read("wmts-template-screen.txt"))
    if colors!={"automatic":"20,110,55","explicit-rest":"35,80,195","only-rest":"190,40,70"}:
        raise AssertionError("WMTS 原生实际窗口色与各次选择不一致")
    return {"wmtsTemplateScreenRgb":colors,"wmtsPhysicalRoutes":dict(Counter(classes)),"wmtsTemplateIdentify":"info-a","wmtsRequestBoundaries":marks}
