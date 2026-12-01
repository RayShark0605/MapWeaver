"""独立构造 PNG 原色、gamma 与原精度样本；不使用产品 CMM，不读取系统色彩配置。"""
from collections import Counter
import hashlib
from pathlib import Path
from struct import pack
from urllib.parse import parse_qsl, urlsplit
import uuid

from generate_png import png


ROOT = "/png-sdr-fixture/"
WHITE = (31270,32900)
SRGB = WHITE+(64000,33000,30000,60000,15000,6000)
SCENARIOS = ("gamma16","d50","linear709","linear2020","gray-gamma","untagged16","srgb-priority","palette-p3",
             "incomplete-gamma","incomplete-chrm","degenerate","hdr-primary","limited","zero-gamma")


def sample(name):
    gamma = (b"gAMA",pack(">I",50000))
    chroma = (b"cHRM",pack(">8I",*SRGB))
    cicp = lambda p,t,r=1: (b"cICP",bytes([p,t,0,r]))
    rgba = bytes((255,0,0,128))*8
    if name in ("p3","p3-refresh"):
        # 同色样但改变编码强度，低优先级 sRGB 不能覆盖主声明。
        return png(4,2,bytes((255 if name=="p3" else 128,0,0,128))*8,before=[cicp(12,13),(b"sRGB",b"\0")])
    if name in ("gamma16","untagged16","gray-gamma"):
        gray = name=="gray-gamma"
        data=b"".join(pack(">HH",32768+(i%2),32768) if gray else pack(">HHHH",*([32768+(i%2)]*3+[32768])) for i in range(8))
        chunks=[] if name=="untagged16" else [gamma] if gray else [chroma,gamma]
        return png(4,2,data,color_type=4 if gray else 6,depth=16,before=chunks)
    if name=="palette-p3":
        return png(4,2,bytes(8),color_type=3,before=[cicp(12,13),(b"PLTE",bytes((128,0,0))),(b"tRNS",bytes([128]))])
    if name=="d50":
        return png(4,2,rgba,before=[(b"cHRM",pack(">8I",34570,35850,*SRGB[2:])),(b"gAMA",pack(">I",100000))])
    declarations={"linear709":[cicp(1,8)],"linear2020":[cicp(9,8)],"srgb-priority":[(b"sRGB",b"\0"),chroma,(b"gAMA",pack(">I",45455))],
                  "incomplete-gamma":[gamma],"incomplete-chrm":[chroma],"degenerate":[(b"cHRM",pack(">8I",*WHITE,64000,33000,64000,33000,15000,6000)),gamma],
                  "hdr-primary":[cicp(9,16),(b"sRGB",b"\0")],"limited":[cicp(12,13,0)],"zero-gamma":[chroma,(b"gAMA",bytes(4))]}
    if name in ("linear709","srgb-priority"):
        rgba=bytes((128,0,0,128))*8
    return png(4,2,rgba,before=declarations[name])


def respond(handler, route, count):
    pairs=parse_qsl(urlsplit(handler.path).query,keep_blank_values=True)
    query={key.upper():value for key,value in pairs}
    if not pairs and route==ROOT+"native/0/0/0.png" and count in (1,2):
        handler.respond(200, native_tile(count==1), {"Content-Type":"image/png"})
        return
    if route==ROOT+"wms" and query.get("REQUEST","").lower()=="getcapabilities":
        document=f'''<WMS_Capabilities xmlns="http://www.opengis.net/wms" xmlns:xlink="http://www.w3.org/1999/xlink" version="1.3.0">
          <Service><Name>WMS</Name><Title>Declared SDR</Title></Service><Capability><Request><GetMap><Format>image/png</Format><DCPType><HTTP><Get><OnlineResource xlink:href="{ROOT}map"/></Get></HTTP></DCPType></GetMap></Request>
          <Layer><Title>SDR</Title><CRS>EPSG:3857</CRS><BoundingBox CRS="EPSG:3857" minx="0" miny="0" maxx="4" maxy="2"/>
          <Layer><Name>p3</Name><Title>Declared P3</Title></Layer></Layer></Capability></WMS_Capabilities>'''
        handler.respond(200,document.encode(),{"Content-Type":"text/xml"})
        return
    if route==ROOT+"map" and query.get("REQUEST")=="GetMap" and query.get("LAYERS")=="p3" and query.get("FORMAT")=="image/png" and (query.get("WIDTH"),query.get("HEIGHT"))==("4","2") and tuple(map(float,query.get("BBOX","0").split(",")))==(0,0,4,2):
        name="p3-refresh" if count==2 else "p3"
    elif not pairs and route.startswith(ROOT+"xyz/0/0/0/") and route.rsplit("/",1)[1] in SCENARIOS:
        name=route.rsplit("/",1)[1]
    else:
        handler.respond(400,b"unexpected PNG SDR request")
        return
    handler.respond(200,sample(name),{"Content-Type":"image/png"})


def verify(rows):
    expected={ROOT+"wms":1,ROOT+"map":3,**{ROOT+"xyz/0/0/0/"+name:1 for name in SCENARIOS}}
    if Counter(r["route"] for r in rows if r["route"].startswith(ROOT))!=expected:
        raise AssertionError("PNG SDR map and tile physical counts differ from the public consumer")
    return {"physicalRequests":sum(expected.values()),"physicalRoutes":len(expected)}


def make_native_connections(origin):
    return [{"id":str(uuid.uuid4()),"protocol":"xyz","name":"PNG 声明色彩","url":origin+ROOT+"native/{z}/{x}/{y}.png",
             "allowHttp":False,"preferredVersion":"1.3.0","crsAliases":[],
             "xyzProfile":{"kind":"regional","crs":{"dialect":0,"text":"EPSG:3857"},"origin":[0,24],"tileSize":[32,24],
                           "pixelRatio":1,"format":"image/png","subdomains":[],"constants":[],"attribution":"","attributionUrl":"",
                           "levels":[{"z":0,"resolution":1,"columns":1,"rows":1,"limits":[0,0,0,0]}],"displayBounds":[0,0,32,24]}}]


def native_tile(tagged):
    # 两图同尺寸、同调色样和 alpha，完全相同的 IDAT；唯一变量是标准 cICP 的 P3 声明。
    row=bytes((128,0,0,255))*16+bytes((80,160,60,255))*16
    return png(32,24,row*24,before=[(b"cICP",bytes([12,13,0,1]))] if tagged else [])


def verify_native(rows, work):
    if [row["route"] for row in rows]!=[ROOT+"native/0/0/0.png"]*2 or any(row["query"] for row in rows):
        raise AssertionError("PNG 原生窗口没有按同一地址完成两代读取")
    def chunks(body):
        result=[]; position=8
        while position<len(body):
            length=int.from_bytes(body[position:position+4],"big")
            result.append((body[position+4:position+8],body[position+8:position+8+length]))
            position+=12+length
        return result
    declared,plain=map(chunks,(native_tile(True),native_tile(False)))
    if [chunk for chunk in declared if chunk[0]!=b"cICP"]!=plain or [chunk for chunk in declared if chunk[0]==b"cICP"]!=[(b"cICP",bytes([12,13,0,1]))]:
        raise AssertionError("两代受控 PNG 的差异不只是 cICP")
    lines=(Path(work)/"png-sdr-screen.txt").read_text(encoding="utf-8-sig").splitlines()
    if len(lines)!=2 or not lines[0].startswith("p3=") or not lines[1].startswith("untagged="):
        raise AssertionError("缺少两代独立窗口像元")
    values=[[list(map(int,color.split(","))) for color in line.split("=",1)[1].split("|")] for line in lines]
    truth=(((141,0,0),(38,162,39)),((128,0,0),(80,160,60)))
    for actual,expected in zip(values,truth):
        if len(actual)!=2 or any(len(rgb)!=3 or any(abs(a-b)>1 for a,b in zip(rgb,target)) for rgb,target in zip(actual,expected)):
            raise AssertionError("相同编码样本在窗口未产生预期的两组色值")
    return {"physicalRequests":2,"identicalIdatSha256":hashlib.sha256(b"".join(payload for kind,payload in plain if kind==b"IDAT")).hexdigest(),
            "displayP3Window":values[0],"untaggedSrgbWindow":values[1]}
