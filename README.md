# MapWeaver

MapWeaver 是一个面向 GIS 地图服务接入、加载、刷新与显示的项目。“MapWeaver”表达地图瓦片交织穿插的意象，也体现多种地图内容在统一视图中组合的目标。

产品目标是**可直接使用的跨平台桌面软件 + 可独立复用的 C++ 非 GUI 核心库**。二次开发者既可以使用官方 GUI，也可以仅调用核心库并自行制作界面。

## 成熟度与能力边界

本仓库已开始首个产品批次，当前核心提供`Status`/`Result<T>`、基础运行时/会话、类型化任务结果、可撤销通知、异步关闭及受控二维CRS解释/直通网格判断，并有安装后C++14接入验证，**尚未提供可运行地图程序或完整地图业务SDK**。下列内容是已确认目标，不是已有功能：

- 首版在线地图浏览，覆盖服务接入、地图加载与显示、平移缩放、图层管理和刷新。
- WMS、WMTS、XYZ、ArcGIS REST 四类服务均达到约定范围。
- 标准坐标系、用户自定义坐标系及重投影。
- Windows 和 Linux 同时达到约定验收门槛。
- 核心 C++14、无 Qt 依赖；官方 GUI 可独立采用 C++17 或更高标准。

支持矩阵及主要技术/许可方向已分项确认，M01-A具体设计/计划已审阅并选择当前会话顺序实施，其他子批次保留门槛；准确确认范围与实际证据见项目状态。不把基础SDK、历史Demo、文档或设计草图当作地图产品已经完成。

**当前阶段、实际进展、限制和下一步，请以[项目状态](docs/STATUS.md)为准。**

## 文档阅读入口

| 文档 | 用途 |
| --- | --- |
| [项目章程](docs/PROJECT_CHARTER.md) | 愿景、产品形态、首版范围、核心约束与非目标 |
| [需求基线](docs/REQUIREMENTS.md) | B01—B20、确认与实现状态、待细化主题和验收门槛 |
| [开发规范](docs/DEVELOPMENT.md) | C++ 风格、中文 Doxygen 注释、测试、文档维护与提交隐私规则 |
| [路线图](docs/ROADMAP.md) | 阶段定义、交付物及进入下一阶段的条件 |
| [项目状态](docs/STATUS.md) | 唯一的当前阶段与任务入口 |
| [参考研究](docs/RESEARCH.md) | 来源、版本、证据边界与待开展研究 |
| [AI 协作规则](AGENTS.md) | 各类 AI 工具开始工作时必须读取的统一规则 |

基线工作的[设计方案](docs/superpowers/specs/2026-10-20-project-foundation-design.md)与[执行计划](docs/superpowers/plans/2026-10-20-project-foundation.md)保留在仓库中；它们不替代正式需求或当前状态。

首个产品闭环的总目标见[M01方案](docs/superpowers/specs/2026-10-21-first-product-milestone-outline.md)，第一批边界见已批准的[M01-A技术设计](docs/superpowers/specs/2026-10-21-first-direct-product-loop-design.md)及[最小实施计划](docs/superpowers/plans/2026-10-21-first-direct-product-loop.md)。A完成也不等于重投影批次或完整M01完成。

## 基础核心构建入口

以下入口构建核心与CRS后端，不是地图程序启动方式。需要CMake 3.28及以上、Ninja及约定C++工具链；Windows在已加载MSVC 2022 x64开发环境的终端运行。首次显式准备锁定PROJ/SQLite；源包、原始/派生源码、构建和安装留在忽略目录。普通配置/构建不下载依赖，关闭GUI/测试/示例后不需要Qt、Catch2或Python：

```text
cmake -DMAPWEAVER_DEPENDENCY_GROUP=crs -DMAPWEAVER_CONFIGURATION=Release -P dependencies/Prepare.cmake
cmake -S . -B build/core -G Ninja -DCMAKE_BUILD_TYPE=Release -DMAPWEAVER_DEPENDENCY_PREFIX="$PWD/.local/deps/product/Release" -DMAPWEAVER_BUILD_GUI=OFF -DMAPWEAVER_BUILD_TESTS=OFF -DMAPWEAVER_BUILD_EXAMPLES=OFF
cmake --build build/core
cmake --install build/core --prefix out/sdk --component CoreSdk
```

安装后的调用者以`find_package(MapWeaver CONFIG REQUIRED)`和`MapWeaver::Core`接入，显式配置安装前缀；线程、PROJ/SQLite静态链接闭包随包导出。向`RuntimeOptions`提供`share/mapweaver/`的显式绝对UTF-8资源目录后，可在[MapSession](include/mapweaver/MapSession.h)调用`ResolveCrs()`，通过类型化结果取得可保留的[CrsSnapshot](include/mapweaver/CrsSnapshot.h)；不搜索其他GIS、用户目录或环境资源，不自动补高度/历元。未知局部参考不凭名称自动关联，不能证明直通与确定需要warp分别失败；当前没有客户端warp。

空会话仍可异步关闭；没有场景时`Refresh()`明确返回`NoScene`，不伪造成功任务。通知接入及寿命前置条件见公开头文件；核心不拥有宿主事件循环，不宣称地图、HTTP或GUI已经可用。测试入口与隔离依赖准备见上述实施计划；测试明确选Python3.12及以上，不依赖系统默认解释器版本。本文命令中的`$PWD`由当前shell展开，不是提交的本机路径；Linux组合维护入口但未据此宣称已验。

实际接入证据仅覆盖当前固定依赖/工具链/配置组合，不代表可以与宿主任意其他版本依赖混用或已经具备稳定ABI。

## 参考资料、许可与 Git

`prototypes` 是可选的本地历史参考，`.local` 保存本地核验资料，两者均不纳入本仓库，也不作为构建前提。ArcGISRestService 的旧 Git 与根解决方案不完整，已明确接受该限制；具体边界见参考研究，不把它描述为可运行样例。

项目保留闭源和商业集成空间，**自有代码采用[MIT](LICENSE)**；第三方与资源按[实际依赖声明](THIRD_PARTY_NOTICES.md)分别处理，不默认采用旧Demo许可证。参考开源项目和类似产品时，研究经验与代码复用分别审查。

AI 可按规则自主创建中文本地提交，不附带 AI 署名，提交前后均检查隐私和实际内容；push 由项目所有者亲自操作。不要把原始本机路径、身份、凭据或诊断输出加入提交。
