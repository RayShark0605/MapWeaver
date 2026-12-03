# MapWeaver

**把散落各处的在线地图服务，织成同一张图。**

[English](README.en.md) · 简体中文

![License](https://img.shields.io/badge/license-MIT-2ea44f)
![C++](https://img.shields.io/badge/C%2B%2B-14-00599C)
![Qt](https://img.shields.io/badge/Qt-6.12-41CD52)
![CMake](https://img.shields.io/badge/CMake-3.28%2B-064F8C)
![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%28pending%29-9aa0a6)
![Status](https://img.shields.io/badge/status-0.1.0%20pre--release-f97316)

MapWeaver 是一套跨平台桌面地图客户端，也是一个可复用的 C++14 核心库。它接入 WMS、WMTS、XYZ、ArcGIS REST 四类服务，把它们叠在同一张画布上，重投影到你指定的坐标系，并如实说明这一帧到底画出了什么。

它不是演示程序：官方工作台和可嵌入的 SDK 走的是同一条地图管线，共用同一份资源账本和取消语义。

---

## 为什么是 MapWeaver

**失败不会被当成成功。** MapWeaver 把结果分成 `Complete`、`Partial`、`Empty`、`Failed`、`Canceled`，而不是统统压成"没有图像"。刷新时失败的图层不会继承上一帧；部分成功的一帧会说明哪些来源真的贡献了像素；服务返回 `HTTP 200` 却给零字节正文时，报告的是"服务空响应"，而不是伪造一张透明图当作成功。

**每一处近似都被标注。** 重投影无法证明精确时，帧上会写明；精度未知就保持"未知"，不会打印成 `0 米`。首选操作不可用而改用其他可用操作时，图层上同样有标记。Ballpark 是显示层的取舍，从不悄悄顶替真实变换。

**核心是真的可以独立接入。** `MapWeaver::Core` 是 C++14、不链接 Qt、公开头文件只用标准库类型，并且是从**搬移过的安装目录**用一份完全看不到 Qt、Catch2、Python 的调用者验证过的。你已经有自己的渲染器也没关系：只把服务接入、坐标系和像素交给 MapWeaver 即可。

**四类协议，一张画布。** WMS 1.1.1/1.3.0、WMTS 1.0.0（KVP 与 REST）、XYZ（全球预设与任意区域网格）、ArcGIS REST（MapServer/ImageServer，缓存与动态）可以一起排序、显隐、平移缩放、重投影和刷新——画布坐标系可以是你能写出定义的任意二维 CRS。

**用证据说话，不用形容词。** 文档里的每条结论都按证据层次标注：源码审查、受控构建、自动化测试、仪器化运行、原生窗口、平台验收。构建通过不会写成产品通过。

---

## 现已具备的能力

以下每一项都已实现，并且在 **Windows 11 x64 / MSVC 2022 / Release** 上有受控测试支撑。边界和功能同样重要，所以每行都写明限制。

| 领域 | 已实现并验证 | 边界 |
| --- | --- | --- |
| **WMS** | 1.1.1 与 1.3.0 能力读取、GetMap、GetFeatureInfo，时间／高程／厂商维度的显式单值，服务端制图 DPI，厂商图像格式（PNG8、GeoServer 的 PNG/JPEG 混合格式） | 轴序以实际响应为准，不靠版本开关猜测 |
| **WMTS** | 1.0.0 的 KVP 与 REST 取片、矩阵集原点／轴序／限界、维度、片内点选、同一格式的多条 REST 模板 | 单一格式采样；不覆盖所有行业瓦片配置档 |
| **XYZ** | 全球 Web Mercator 预设、显式区域网格（来源 CRS、左上原点、逐级矩阵尺寸）、`{-y}` 反行编号、分数服务像素倍率（1.5×、1.1×）、可见来源署名合并 | 按设计不提供服务端属性查询 |
| **ArcGIS REST** | 目录／文件夹／直接填 `MapServer`、`ImageServer`，缓存瓦片、动态导出、两类 Identify、显式 UTC 单时刻、ImageServer JPEG 质量、签名图像与显式跨源授权、Server/Portal 令牌签发与联邦交换 | 地图／影像之外的资源类别属于长期目标，不在本版 |
| **图像** | PNG/APNG（按 IDAT 取默认图）、JPEG、WebP（动画只取第一张完整画布）、GIF、BMP、TIFF/GeoTIFF 服务栅格、嵌入 ICC（相对色度）、Exif 方向记录但不旋转服务网格 | 仅常见 SDR 配置档——不含 HDR、CMYK/YCCK 或任意 ICC |
| **坐标系** | 任意二维定义（WKT1/WKT2/PROJJSON/Esri/权威编号）、保留原轴序与单位、画布坐标系选择器、命名自定义坐标库、精确直通、经受控 PROJ/GDAL 核的客户端重投影 | 不做几何近似器；缺格网或历元就如实报告，不补造 |
| **重投影策略** | SDK 默认仍为 `Strict`；正式桌面采用 `BestAvailable`，标注近似结果，绝不悄悄提升精度 | 三维／时变操作属设计层，不在本版渲染 |
| **认证** | Bearer、API Key（请求头或查询参数）、按 realm 限定挑战的 HTTP Basic、ArcGIS 令牌签发／Portal 联邦、经系统浏览器的 OAuth 2.0 授权码 + PKCE、Windows 上的 DPAPI 受保护保存 | 秘密默认仅本次会话，不回退明文 |
| **网络** | 静态 curl/OpenSSL 加固定 CA 包、严格验证链／有效期／主机名、已声明操作地址的 HTTP↔HTTPS 兼容、跟随系统／自定义 HTTP／SOCKS5 代理并可即时切换 | 网络安全加固不是独立产品目标；对真实但不规范的服务以兼容为先 |
| **桌面** | QGIS 式图标工具栏、可停靠的浏览器与图层面板、带插入线的拖动排序、视野历史、指针锚点缩放、四种识别模式、图层信息、布局持久化、代理设置 | 工作台是产品，不是验证工具 |
| **运行时** | 带期限的异步任务、最多一次安全自动重试、有界排队、实时资源记账、关闭后仍可读取已冻结的帧、逐帧代次身份 | 预算按真实分配计量；不承诺进程 RSS 上限 |

---

## 架构

```mermaid
flowchart TB
    UI["官方工作台<br/>C++17 · Qt 6 Widgets"]
    SDK["你的应用<br/>C++14 · 不依赖 Qt"]
    subgraph CORE["MapWeaver::Core — C++14，无 Qt，标准库类型"]
        RT["Runtime / MapSession<br/>任务 · 预算 · 取消 · 关闭"]
        SRC["来源<br/>WMS · WMTS · XYZ · ArcGIS REST"]
        NET["HTTP / TLS / 代理<br/>按连接绑定的身份"]
        IMG["图像管线<br/>解码 · ICC · 合成"]
        CRS["坐标系引擎<br/>精确直通 + 重投影"]
        FRAME["场景到帧<br/>Complete · Partial · Empty · Failed"]
    end
    subgraph EXT["固定版本第三方，私有符号隔离"]
        PROJ["PROJ 9.9 与固定 proj.db"]
        GDAL["GDAL 3.13 warp / GTiff 核"]
        TLS["curl 8.23 + OpenSSL 3.5 + CA"]
        CODECS["libpng · libjpeg-turbo · libwebp · Wuffs · LCMS · Expat"]
    end
    UI --> RT
    SDK --> RT
    RT --> SRC
    SRC --> NET
    SRC --> IMG
    IMG --> FRAME
    CRS --> FRAME
    FRAME --> UI
    FRAME --> SDK
    NET --> TLS
    CRS --> PROJ
    CRS --> GDAL
    IMG --> CODECS
```

核心拥有整条业务管线，GUI 只负责适配：对话框、模型、绘制，以及在新帧还没到的时候决定屏幕上该显示什么。

---

## 快速开始

### 使用桌面应用

构建并安装 `Application` 组件，运行 `bin/MapWeaver`（Windows 上是 `MapWeaver.exe`），点一下空画布，填入服务地址，双击图层即可出图。连接配置、代理配置和自定义坐标库是配置文件旁的独立文件；`.layout.json` 只保存面板布局，不保存地图、图层或视野历史。

从带令牌的服务、ArcGIS OAuth，到 XYZ 区域网格、WMTS 模板、识别模式和画布坐标系，完整走查见[使用指南](docs/USER_GUIDE.md)。

### 嵌入核心库

```cmake
find_package(MapWeaver CONFIG REQUIRED)
target_link_libraries(your_app PRIVATE MapWeaver::Core)
```

```cpp
#include <mapweaver/Runtime.h>
#include <mapweaver/FrameSnapshot.h>

// 显式给出绝对资源目录——核心从不猜测 PROJ 数据库的位置。
mapweaver::RuntimeOptions options;
options.resourceLocations.resourceDirectory = resourceDirectory;
const auto runtime = mapweaver::Runtime::Create(options);
const auto session = (*runtime.GetValue())->CreateMapSession();

// 发现是异步任务；能力快照要自己保留。
mapweaver::WmsConnectionSpec connection;
connection.url = "https://example.org/geoserver/wms";
const auto discovery = (*session.GetValue())->DiscoverWms(connection);

// ……轮询 TaskHandle::GetOutcome()，从终态取出 WmsSourceSnapshot。

mapweaver::WmsLayerSelection selection;
selection.source = wmsSource;              // 用快照，不用显示名称
selection.layerId = chosenLayerId;
selection.format = "image/png";
selection.crsIdentifier = "EPSG:3857";
const auto layer = (*runtime.GetValue())->CreateLayerSource(selection);

// 视图目标坐标系与各来源请求坐标系相互独立。
mapweaver::SceneSpec scene;
scene.view.crs = (*layer.GetValue())->GetCrs();
scene.view.grid.numColumns = 1024;
scene.view.grid.numRows = 768;
scene.view.grid.transform = {minX, stepX, 0.0, maxY, 0.0, stepY};
scene.layers.push_back({*layer.GetValue(), true});   // 由底到顶
const auto applied = (*session.GetValue())->ApplyScene(scene);

// ……等待任务完成，再读取 FrameMetadata（代次、完整性）和像素。
```

这段是骨架：错误处理、任务等待、部分帧处理和异步关闭都省略了。完整可编译的程序见[WMS 示例](examples/wms_view/main.cpp)与[ArcGIS 示例](examples/arcgis_view/main.cpp)，接入说明见 [SDK 指南](docs/SDK.md)。

### 从源码构建

> **MapWeaver 不会背着你下载依赖。** 普通构建只消费你明确准备的依赖前缀，从不借用系统里的 GIS 安装。`dependencies/Prepare.cmake` 负责把每个固定版本的源码拉取、打补丁、构建进那个前缀，并在每一步核对 SHA-256。第一次准备是一次长构建，慢是有意为之，不是哪里出了问题。

```powershell
# Windows：在原生 x64 MSVC 开发终端里，从仓库根目录执行。
$productPrefix = Join-Path $PWD '.local/deps/full-release'
$common = @('-DMAPWEAVER_CONFIGURATION=Release', "-DMAPWEAVER_DEPENDENCY_INSTALL_PREFIX=$productPrefix")

# 各组准备进同一个前缀；network/pixels/warp 可能需要显式给出 Perl、nm 与 NASM。
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=crs     -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=network -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=wms     -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=pixels  -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=warp    -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=gtiff   -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=gui     -P dependencies/Prepare.cmake

# 构建并安装桌面应用（C++17 + 动态 Qt 6）。
cmake -S . -B build/gui-release -G Ninja -DCMAKE_BUILD_TYPE=Release `
      "-DMAPWEAVER_DEPENDENCY_PREFIX=$productPrefix" -DMAPWEAVER_BUILD_GUI=ON
cmake --build build/gui-release
cmake --install build/gui-release --prefix out/application-release --component Application
```

工具链要求、Linux 路径、测试依赖组和全部验证入口见[构建与安装](docs/BUILDING.md)。只构建核心时跳过 `gui` 组，配置过程完全不会查找 Qt。

---

## 成熟度与边界

| | 状态 |
| --- | --- |
| **Windows 11 x64 / MSVC 2022 / Release** | 四类栅格协议与桌面工作台已通过验收。最近一次完整受控套件 **529/529 通过**，包含搬移后的 C++14 SDK 调用者；原生桌面流程另有独立仪器化的证据。准确候选、耗时与证据分层见[项目状态](docs/STATUS.md)。 |
| **Linux / Ubuntu 24.04 / GCC 13** | 构建入口和可移植代码路径存在，**尚未验收**。不要假设两边等价。 |
| **预编译产物** | 没有。目前只能从源码构建，也没有打包安装器和签名流水线。 |
| **覆盖声明** | 就是上面那张表。不是"所有 WMS 服务"，不是全部图像变体，不是所有 CRS 与投影格网，也不是所有设备 DPI。 |

项目版本 `0.1.0`，处于预发布阶段。请把它当作一套严肃的工程基础：能做什么写得很克制，但每一条都写清楚了。

---

## 文档

项目文档以中文为主，两版 README 是双语入口。

| 文档 | 内容 |
| --- | --- |
| [使用指南](docs/USER_GUIDE.md) | 桌面应用操作：连接、图层、识别、坐标系、代理、构建与安装 |
| [SDK 指南](docs/SDK.md) | C++ 接入：来源、帧、重投影策略、认证、关闭语义 |
| [构建与安装](docs/BUILDING.md) | 显式依赖准备、构建、安装、测试与验证入口 |
| [项目章程](docs/PROJECT_CHARTER.md) | 愿景、产品形态、首版范围、硬约束与非目标 |
| [需求基线](docs/REQUIREMENTS.md) | B01—B20 及其确认、实现、验收状态 |
| [开发规范](docs/DEVELOPMENT.md) | C++ 风格、中文 Doxygen 注释、测试证据分层、提交隐私规则 |
| [路线图](docs/ROADMAP.md) | 阶段划分、交付物与进入下一阶段的条件 |
| [项目状态](docs/STATUS.md) | **当前阶段、任务与下一步的唯一入口** |
| [参考研究](docs/RESEARCH.md) | 来源、版本、证据边界与待开展研究 |
| [第三方声明](THIRD_PARTY_NOTICES.md) | 实际接入的每个依赖、许可与交付边界 |
| [AI 协作规则](AGENTS.md) | 各类 AI 工具开始工作前必须读取的统一规则 |

---

## 这个项目怎么开发

MapWeaver 是**所有者主导**的项目：所有者定义需求、做取舍、批准设计；实现主要由 AI 编码工具在同一套仓库规则、设计文档和证据标准下完成。这是有意为之，也决定了贡献方式：

- 设计先于代码。功能要带着书面设计、执行计划和可验证的通过条件进来。
- 证据分层。构建通过、测试通过、程序跑通、平台组合验收，是四件不同的事。
- 文档直接维护正文，不追加修订记录。历史交给 Git。

提交流程、Commit 规则与隐私约束见[贡献指南](CONTRIBUTING.md)；安全问题请走[安全政策](SECURITY.md)；社区标准见[行为准则](CODE_OF_CONDUCT.md)。

---

## 许可

MapWeaver 自有代码采用 [MIT 许可](LICENSE)。这**不**覆盖第三方库或地图数据：

- Qt 6 只被桌面应用使用，按 LGPLv3 动态链接。
- PROJ、SQLite、curl、OpenSSL、zlib、Expat、libpng、libjpeg-turbo、libwebp、Wuffs、Little CMS 以及固定的 GDAL 核各自保留原许可与声明。
- 桌面应用与 SDK 分别安装各自的许可与归属材料。

再分发之前请先读[第三方声明](THIRD_PARTY_NOTICES.md)。地图服务的数据带着它自己的提供方条款——在 MapWeaver 里打开一个图层，并不代表你获得了那份数据的任何权利。
