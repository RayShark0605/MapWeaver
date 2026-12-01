# GTiff 独立候选的来源与分发文件

私有构建使用既有锁定的 [GDAL 3.13.3](https://github.com/OSGeo/gdal/tree/v3.13.3)，不是从系统搜寻图像库。开启的是 MEM、GTiff；内部只读图像的依赖与先前普通 JPEG 后端分开，不把两份 GDAL 链入同一程序。

- 内置 **LibTIFF 4.7.2**：版本见固定源的 `frmts/gtiff/libtiff/tiffvers.h`；随附 [上游许可原文](https://gitlab.com/libtiff/libtiff/-/raw/v4.7.2/LICENSE.md)。GDAL 内部分支参与模块另保留实际许可注释，包含 Pixar、Leffler、Silicon Graphics 等适用声明及非背书条件。
- 内置 **libgeotiff 1.7.4**：固定 `geotiff.h` 的版本为 1740；[上游汇总声明](https://github.com/OSGeo/libgeotiff/blob/1.7.4/libgeotiff/LICENSE)说明公版及 MIT 来源。固定副本还保留 Niles D. Ritter 等逐模块权利人原文。其坐标解释继续使用原项目的 PROJ 和 SQLite，并非引入另一套坐标数据库。
- TIFF 内 JPEG 为 GDAL 自带的 **IJG 6b**（`frmts/jpeg/libjpeg/jversion.h`），按其[随附 README 的 LEGAL ISSUES](https://github.com/OSGeo/gdal/blob/v3.13.3/frmts/jpeg/libjpeg/README)在产品文档中明确：**this software is based in part on the work of the Independent JPEG Group**。普通地图 JPEG 继续使用已锁定的 libjpeg-turbo 3.2.1，不能用后者的文件取代本副本的 README。
- 内置 Deflate 使用 GDAL 自带的 **zlib 1.3.1**，与旧 warp 候选相同，保留 `frmts/zlib/zlib.h` 等源中的 zlib 声明；另有由 GDAL 或 LibTIFF 自身提供的 PackBits 和 LZW 操作，不因此增添外部编码器。

完整执行部署时将 `notices` 中的原文、`IJG-ACKNOWLEDGEMENT.txt` 及本项目原有 GDAL/PROJ/SQLite 通知随应用和 SDK 一并分发。手工保存的两个上游 LICENSE 对应以上发布标签；`MakeBundledNotices.py` 可从未修改的 GDAL 锁定源码重建其余汇总及 IJG README。通知集合可多于实际启用的编译选项；它不证明其中列出的每个可选编码器都可以使用。

### 固定源码上的私有改动

原始归档保持原样，补丁只施于独立派生树，逐文件核对固定输入哈希并在构建收据中写入派生文件哈希。IJG 6b 修改了 **`frmts/jpeg/libjpeg/jmemnobs.c`**：小/大池分配和对应释放改经 MapWeaver 带字节计数的桥；非此读取作用域依然调用系统 `malloc/free`。未改变 JPEG 颜色转换或压缩算法。LibTIFF 的 `tif_open.c/tif_close.c` 与 GDAL 的 `tifvsi.cpp` 增加句柄、数据及元数据分配限额；GTiff 的波段/数据集读实现仅在本作用域禁预热、限制工作块、停止构造虚拟白为零色表、标记未支持的栅格属性表。OGR 的 `ogr_proj_p.cpp` 支持在一次同步回调中借用 Runtime 自己的 PROJ 上下文和临时 EPSG/WKT 缓存。这些是本项目适配，不是上游发布版本的默认行为。执行和计账边界见 [读取合同](README.md)。
