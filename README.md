# MapWeaver

MapWeaver 是一个面向 GIS 地图服务接入、加载、刷新与显示的项目。“MapWeaver”表达地图瓦片交织穿插的意象，也体现多种地图内容在统一视图中组合的目标。

产品目标是**可直接使用的跨平台桌面软件 + 可独立复用的 C++ 非 GUI 核心库**。二次开发者既可以使用官方 GUI，也可以仅调用核心库并自行制作界面。

## 成熟度与能力边界

本仓库已开始首个产品批次，当前核心提供基础结果/运行时/通知/关闭、受控二维CRS解释/直通网格判断、匿名WMS能力发现与不可变来源，以及场景驱动GetMap、静态PNG线性合成、只读双输出帧与刷新，并有安装后C++14接入验证。正式Qt Widgets窗口、应用层JSON连接目录、QGIS式服务浏览与自动参数、白底地图呈现、图层管理和完整旧帧导航预览已有实现及受控自动化证据，**已有安装后Windows正式进程及原生交互证据，但尚未完成全部设备与双平台验收，不是完整首版地图程序或全范围地图业务SDK**。下列内容是已确认目标，不是全范围已有功能：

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
| [构建与安装](docs/BUILDING.md) | 显式依赖准备、隔离构建、组件安装与测试证据分层 |
| [SDK接入](docs/SDK.md) | 公开C++14示例、场景/帧/通知/关闭及能力边界 |
| [参考研究](docs/RESEARCH.md) | 来源、版本、证据边界与待开展研究 |
| [AI 协作规则](AGENTS.md) | 各类 AI 工具开始工作时必须读取的统一规则 |

基线工作的[设计方案](docs/superpowers/specs/2026-10-20-project-foundation-design.md)与[执行计划](docs/superpowers/plans/2026-10-20-project-foundation.md)保留在仓库中；它们不替代正式需求或当前状态。

首个产品闭环的总目标见[M01方案](docs/superpowers/specs/2026-10-21-first-product-milestone-outline.md)，第一批边界见已批准的[M01-A技术设计](docs/superpowers/specs/2026-10-21-first-direct-product-loop-design.md)及[最小实施计划](docs/superpowers/plans/2026-10-21-first-direct-product-loop.md)。A完成也不等于重投影批次或完整M01完成。

本次客户端重投影按所有者确认的[复用三方库接入设计](docs/superpowers/specs/2026-10-29-product-reprojection-library-reuse-design.md)与[执行计划](docs/superpowers/plans/2026-10-29-product-reprojection-library-reuse.md)推进；三方内部完整资源改造与严格数学证明不再作为本次接入硬前置。此前源网格、目标面积、GDAL派生及核心/GUI衔接研究见[已认可的M01-B具体设计](docs/superpowers/specs/2026-10-24-first-reprojected-product-loop-design.md)及[实施计划](docs/superpowers/plans/2026-10-24-first-reprojected-product-loop.md)，独立核的显式命令和责任表见[验证说明](tests/warp_kernel/README.md)。研究认可、独立核或部分场景成功都不等于完整产品完成；准确执行边界与进度仍以项目状态为准。

所有者提供的WMS材料按[真实能力样本说明](tests/fixtures/wms/real-world/README.md)保存为脱敏离线夹具，链接与摘要一一对应，不进入产品安装。[已批准的能力容错与诊断设计](docs/superpowers/specs/2026-10-22-wms-capabilities-tolerance-design.md)区分可恢复偏差、安全边界与需要保持不可用的选择；不以样本存在或设计稿代替兼容性验证。

离屏自动化与外部WMS清单验证见[构建与测试](docs/BUILDING.md#无桌面干扰的-gui-自动化与-wms-清单)。测试专用探针复用正式窗口和核心，不使用Computer Use、不弹桌面窗口；实际外网观测不替代受控回归或全服务组合验收。

正式桌面可在“设置 → 代理设置…”选择跟随系统（默认）、HTTP/SOCKS5自定义或不代理；新请求立即生效，在途请求和地图保持。普通参数保存，密码仅会话；详见[SDK代理接口](docs/SDK.md#代理配置与更新)与[构建和验证](docs/BUILDING.md#代理后端与设置)。

## 桌面连接与画布坐标系

- 服务浏览器的**服务类型根**右键“新建连接”固定所属类型；WMS/WMTS共用一类。工具栏、主菜单和浏览器工具栏的全局“新建连接”允许选择类型，不能因为当前选中了某个节点就偷偷锁定。
- 服务地址按控件宽度逐字符软换行，不要求单词完整，编码原文保持不变；真实内部换行会就地提示，不静默拼接成另一地址。新建和改名均禁止与全部类别的已有连接重名，重复时弹框且保留输入；旧配置不自动删除或改名。新连接保存后自动读取能力并显示结果，不自动添加第一层。连接改名不重新读取，改地址后重新读取；失败可重试、读取可独立停止，不影响地图。保存失败时状态栏持续显示“连接配置未保存”，原因与重试入口在提示中，后台读取或地图刷新不会抹掉它。
- 来源请求CRS与画布CRS不同，正式桌面自动使用最佳可用操作重投影实际影像，不改来源请求。优先使用可执行的有定义转换，必要时采用近似并持续显示“近似重投影／精度未知”；首选不可用而使用其它可用操作也明确标识。已知参考、必要分量、资源与取消边界保持，不能变换时不伪造成功。SDK保留Strict默认并提供同样的BestAvailable能力，详见[坐标操作策略](docs/SDK.md#坐标操作策略)。
- 放大、缩小和平移工具的左键单击均以点击地理位置居中；滚轮继续使用指针锚点，中键只临时拖动平移。切换画布坐标系后，已展开图层的后续默认加入与未展开图层一致；已有来源和已开始拖放的选择保持原快照。
- 服务返回HTTP成功但地图正文为0字节时，准确提示服务空响应并允许刷新重试，不再误报PNG调用参数错误，也不生成透明图假装成功。合法全透明PNG仍是有效结果；服务端持续不给图像时，客户端不能将其恢复为地图。
- 浏览器搜索已读取能力中的名称和后代，不为筛选遍历外网。连接、分组、图层、错误等节点具有各自菜单；删除连接需要确认，只删除目录，不移除已加载的来源实例。图层面板菜单按实际实例操作，信息面板跟随被查看实例的状态变化；移除后提示已移除，不跳到其他图层。
- 右下角按钮和“画布坐标系”动作打开可筛选的大表格，右侧展示完整WKT、原轴／单位和离线适用域。目录加载完成后保留当前所选条目，CRS表格采用连续整行高亮。范围图支持滚轮缩放、左键拖动、双击恢复原始视图；下方完整说明可滚动、选择和复制。应用保留当前地理区域，不改变已加载图层的服务请求CRS；空画布可先选择CRS，无需编造范围。预选不改地图，“确定”在真实准入后才关闭。
- “管理自定义坐标系”支持命名、新增、复制、编辑、校验、保存和删除；与连接配置隔离的同名`.crs.json`文件保留条目与定义修订。条目切换／新增临时保留各条目的未保存草稿，关闭管理器才丢弃。显式保存独立生效，之后取消选择器不会撤销保存。修改或删除库条目不修改正在使用的旧快照；未知局部参考不按同文本自动关联。
- “高级显示范围”保留明确范围输入，供确实没有可靠范围或需要精确输入时使用；不再要求日常切换CRS时手填。目录存在或详情可看不代表所有变换可用，缺资源、历元或二维资格仍报告真实原因。

准确实现和验证状态见[项目状态](docs/STATUS.md)，SDK新增只读查询见[SDK说明](docs/SDK.md)。完整首版和双平台门槛不因此改变。

## 基础核心构建入口

以下入口构建核心、CRS、HTTP/TLS、WMS及PNG后端，不是地图程序启动方式。需要CMake 3.28及以上、Ninja及约定C++工具链；Windows在已加载MSVC 2022 x64开发环境的终端运行。首次显式准备锁定PROJ/SQLite、网络闭包、Expat和libpng；源包、原始/派生源码、构建和安装留在忽略目录。网络准备额外要求显式提供原生Perl、GNU nm及NASM的绝对工具路径，不自动安装工具、不改系统PATH。下例尖括号是须由调用者填写的工具位置，不是隐含默认值：

```text
cmake -DMAPWEAVER_DEPENDENCY_GROUP=crs -DMAPWEAVER_CONFIGURATION=Release -P dependencies/Prepare.cmake
cmake -DMAPWEAVER_DEPENDENCY_GROUP=network -DMAPWEAVER_CONFIGURATION=Release "-DMAPWEAVER_PERL_EXECUTABLE=<native-perl-absolute-path>" "-DMAPWEAVER_NM_EXECUTABLE=<gnu-nm-absolute-path>" "-DMAPWEAVER_NASM_EXECUTABLE=<nasm-absolute-path>" -P dependencies/Prepare.cmake
cmake -DMAPWEAVER_DEPENDENCY_GROUP=wms -DMAPWEAVER_CONFIGURATION=Release -P dependencies/Prepare.cmake
cmake -DMAPWEAVER_DEPENDENCY_GROUP=pixels -DMAPWEAVER_CONFIGURATION=Release -P dependencies/Prepare.cmake
cmake -DMAPWEAVER_DEPENDENCY_GROUP=warp -DMAPWEAVER_CONFIGURATION=Release -P dependencies/Prepare.cmake
cmake -S . -B build/core -G Ninja -DCMAKE_BUILD_TYPE=Release -DMAPWEAVER_DEPENDENCY_PREFIX="$PWD/.local/deps/product/Release" -DMAPWEAVER_BUILD_GUI=OFF -DMAPWEAVER_BUILD_TESTS=OFF -DMAPWEAVER_BUILD_EXAMPLES=OFF
cmake --build build/core
cmake --install build/core --prefix out/sdk --component CoreSdk
```

普通配置/构建不下载依赖；关闭GUI/测试/示例后不需要Qt、Catch2、Python或Perl。Linux网络准备改为显式提供`MAPWEAVER_OPENSSL_TARGET`和`MAPWEAVER_OBJCOPY_EXECUTABLE`，不用Windows NASM参数；该入口保留但尚未实际验收，不据此声称Linux已可构建。

安装后的调用者以`find_package(MapWeaver CONFIG REQUIRED)`和`MapWeaver::Core`接入，显式配置安装前缀；线程、PROJ/SQLite、私有curl/OpenSSL/zlib、Expat、libpng及GDAL私有后端静态链接闭包随包导出；后端内部C++17不提升核心调用者要求。向`RuntimeOptions`提供`share/mapweaver/`的显式绝对UTF-8资源目录后，可在[MapSession](include/mapweaver/MapSession.h)调用`ResolveCrs()`，通过类型化结果取得可保留的[CrsSnapshot](include/mapweaver/CrsSnapshot.h)；不搜索其他GIS、用户目录或环境资源，不自动补高度/历元。未知局部参考不凭名称自动关联；场景分别处理无损Direct与需要客户端warp的输入，不提供公开裸点转换API。已实现路径、自动采样与GUI等剩余边界见项目状态。

同一会话可调用`DiscoverWms()`获取[WmsSourceSnapshot](include/mapweaver/WmsSourceSnapshot.h)，由[WmsLayerSelection](include/mapweaver/WmsLayerSelection.h)明确选择真实图层、缺省或命名样式、格式和请求CRS，再通过`Runtime::CreateLayerSource()`建立独立[LayerSource](include/mapweaver/LayerSource.h)。发现不改地图代，不自动发GetMap；同组合可建不同实例，新发现不改旧来源。保留全部真实格式候选，但A当前只接纳PNG来源。`GetDiagnostics()`提供有界类型化处理记录，`WmsLayerInfo::GetCrsIdentifiers()`读取有效继承的共享有序列表；任务成功不表示所有图层/样式/CRS组合可用，创建来源仍检查`metadataStatus`及必要维度/范围。地图服务兼容性优先：按服务实际声明使用HTTP/HTTPS操作地址，普通跳转允许两种协议互转，不因HTTPS转HTTP拒绝来源、不静默改写为另一协议或额外弹窗。`allowHttp`仅控制调用者直接提供的HTTP入口，不限制后续操作地址和跳转。缺必要维度缺省、矛盾地址及无法解释的CRS仍明确失败。已知但未实现的`xml:base`语义明确拒绝，不忽略后请求错误地址；场景已接无损Direct和客户端Warp；当前图像后端仍限匿名WMS与静态PNG。

在[SceneSpec](include/mapweaver/SceneSpec.h)提交完整目标及底到顶实例后，`ApplyScene()`逐可见实例真实GetMap；同步拒绝不换代或修改旧配置，隐藏项不发请求。核心通过libpng/zlib解释静态8位RGB/RGBA及可解释sRGB，在线性预乘域合成；[FrameSnapshot](include/mapweaver/FrameSnapshot.h)按需提供非预乘sRGB RGBA8、线性预乘Float32和独立白底，未生成格式明确失败。合法透明、空可见场景、独立失败的Partial及全失败分别表达，不用旧图填新缺口。`Refresh()`重新获取最后已接收场景，旧读取不能满足新代；帧及其网格/来源可在关闭后继续只读并持续归属原账本。空会话仍可异步关闭；没有场景时`Refresh()`明确返回`NoScene`，不伪造成功任务。通知接入及寿命前置条件见公开头文件；核心不拥有宿主事件循环。公共WMS发现已有受控HTTPS及移位SDK证据，但它不是地图、GUI或公开服务全范围兼容的证明。

测试仍独立准备Catch2；网络测试还需显式选择正式网络准备留下的bootstrap，准备**未做产品适配的宿主参考库**与固定OpenSSL证书生成工具，它们不安装到CoreSdk。PowerShell示例：

```text
cmake -DMAPWEAVER_CONFIGURATION=Release -P tests/dependencies/Prepare.cmake
$bootstrap = (Get-Content .local/deps/network-Release-bootstrap.txt -Raw).Trim()
cmake -DMAPWEAVER_TEST_DEPENDENCY_GROUP=network -DMAPWEAVER_CONFIGURATION=Release "-DMAPWEAVER_NETWORK_BOOTSTRAP=$bootstrap" -P tests/dependencies/Prepare.cmake
cmake --preset win-core "-DPython3_EXECUTABLE=<python-3.12-or-later-absolute-path>" "-DMAPWEAVER_TEST_PERL=<native-perl-absolute-path>"
cmake --build --preset win-core
ctest --preset win-core
```

测试临时生成独立信任根/密钥和动态本地端口，经同一正式资源接口验证，不安装系统CA。固定便携工具的实际来源及校验方式见[参考研究](docs/RESEARCH.md)，不要求把某个本机安装位置写入预设。本文`$PWD`/`$bootstrap`由当前shell展开，不是提交的本机路径。

实际接入证据仅覆盖当前固定依赖/工具链/配置组合，不代表可以与宿主任意其他版本依赖混用或已经具备稳定ABI。

## 正式应用构建入口

GUI单独采用C++17和动态Qt6.12.0 Core/Gui/Widgets；不向CoreSdk传播Qt或更高语言要求。显式准备保留固定源包与独立暂存，QtTest从同一次构建、同一Core库身份发布到测试前缀，不进入应用运行时；普通应用配置/构建在关闭测试后不查找QtTest/Catch2/Python。显式Qt源码准备仍需上游构建工具，包括Python3。以下在已加载约定开发环境且已完成前述核心依赖准备的终端运行：

```powershell
cmake -DMAPWEAVER_DEPENDENCY_GROUP=gui -DMAPWEAVER_CONFIGURATION=Release -P dependencies/Prepare.cmake
cmake -DMAPWEAVER_TEST_DEPENDENCY_GROUP=gui -DMAPWEAVER_CONFIGURATION=Release -P tests/dependencies/Prepare.cmake
cmake --preset win-gui
cmake --build --preset win-gui
ctest --preset win-gui --output-on-failure --no-tests=error
cmake --install .local/build/win-gui --prefix out/application --component Application
```

安装目标为`bin/MapWeaver`（Windows带`.exe`），正常参数`--config <file>`指定连接目录文件，`--resources <directory>`覆盖安装布局中的固定资源位置。缺配置不在启动时自动创建；确认新建/编辑连接即保存，也可通过文件菜单明确保存。损坏/未知结构、写锁冲突和外部变更不能自动覆盖，保存失败时保留“仅当前会话”状态。目录只保存连接值，不改已创建的核心来源，也不保存图像或能力缓存。

窗口采用QGIS式图标工具栏、可停靠的浏览器/图层面板和状态栏。新建连接只需名称、服务类型和地址，HTTP/HTTPS默认支持，普通服务入口与完整GetCapabilities链接都可输入，WMS版本由程序适配，不再显示版本开关或CRS映射表。存量显式映射继续保留，不在编辑时清空。

双击WMS连接读取能力，普通树只展示真实图层/分组，不再要求逐级选择Style→Format→CRS。双击图层、添加按钮或拖入地图都自动确定可用参数；Format优先选择服务声明且当前可解码的PNG。主动“选择参数并添加”仍可查看/调整真实样式、格式和请求CRS，只有单值时不要求额外选择。固定数据库中可确定的EPSG/ESRI命名偏差自动兼容并保留原请求标识；不是任意未知CRS的猜测替换。同组合可创建独立实例，WMTS、XYZ、ArcGIS REST仍准确标明后端尚未实现。

首层在地图尚无目标时采用所选请求CRS及可解释范围；缺范围须明确输入，不猜全球范围。视图菜单/工具栏提供目标CRS与范围、平移、指针锚点缩放、图层范围、全图、刷新和取消。放大/缩小按钮先切换工具，再在地图单击或拉框；中键可临时平移，图层可拖动排序，状态栏显示地图状态、指针坐标和地图CRS入口。全图联合全部已加入图层（包括隐藏项），隐藏项仍不请求；任一范围无法可靠解释则明确失败，不静默漏项。滚轮只合并最新目标并在75ms后提交，拖动释放提交；临时预览只变换原完整旧帧，保留旧图/更新中及Partial、Empty、Failed、Canceled真实状态，不让浏览提示遮住地图状态。关闭窗口保留事件循环至核心异步静止。

离屏Qt事件与实际离屏像素测试已覆盖上述受控流程；安装后的Windows正式程序另有受控原生操作、当前显示文字、保存恢复、图像显示和退出证据；跨屏DPI、设备色准及其他平台仍未验，不能以局部运行外推全部设备。Application具名安装Qt动态库/原生平台插件、核心资源及许可材料；Qt完整对应源码归许可材料，和可执行测试依赖分别统计，不安装本项目测试、QtTest运行库或准备工具。Linux入口保留但未实测。

## 参考资料、许可与 Git

`prototypes` 是可选的本地历史参考，`.local` 保存本地核验与显式依赖准备输出，两者均不纳入本仓库。研究资料不是产品的隐含依赖，正式构建只使用调用者明确选择的已准备前缀。ArcGISRestService 的旧 Git 与根解决方案不完整，已明确接受该限制；具体边界见参考研究，不把它描述为可运行样例。

项目保留闭源和商业集成空间，**自有代码采用[MIT](LICENSE)**；第三方与资源按[实际依赖声明](THIRD_PARTY_NOTICES.md)分别处理，不默认采用旧Demo许可证。参考开源项目和类似产品时，研究经验与代码复用分别审查。

AI 可按规则自主创建中文本地提交，不附带 AI 署名，提交前后均检查隐私和实际内容；push 由项目所有者亲自操作。不要把原始本机路径、身份、凭据或诊断输出加入提交。
