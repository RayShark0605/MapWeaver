"""分数 XYZ 的复核入口；通用原生栅格观察器另支持 ArcGIS 动态时间。"""
import sys

sys.dont_write_bytecode = True
from verify_native_raster import main

if __name__ == "__main__":
    main("xyz-fractional")
