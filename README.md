# MapWeaver

MapWeaver 是一个面向 GIS 地图服务接入、加载、刷新与显示的项目。“MapWeaver”表达地图瓦片交织穿插的意象，也体现多种地图内容在统一视图中组合的目标。

产品目标是**可直接使用的跨平台桌面软件 + 可独立复用的 C++ 非 GUI 核心库**。二次开发者既可以使用官方 GUI，也可以仅调用核心库并自行制作界面。

## 成熟度与能力边界

正式桌面和无 Qt 核心使用同一条地图管线。WMS 双版本地图与点选、WMTS KVP/REST 栅格及片内点选、全球或自定义网格的 XYZ，以及 ArcGIS MapServer/ImageServer 缓存和动态导出均已能实际出图。四类来源可以一起排序、显隐、平移缩放和刷新。PNG、JPEG、WebP、GIF、BMP、TIFF/GeoTIFF 以及嵌入色彩配置按各自已验配置档处理；失败图层不会把上次地图冒充当前结果。**Windows 正式窗口与独立 C++14 调用者有分项验收，不等于双平台首版、所有服务或全部格式变体已通过。** 下列是产品目标：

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

## 从空窗口到第一张地图

WMS、WMTS 可选择服务声明的 **WebP**，XYZ 可以在网格参数中选择 WebP 或自动识别。普通有损、无损和半透明图片按实际编码显示。遇到动画 WebP，地图显示第一张完整画布并提示“含静态预览”；首图块没覆盖的地方仍能看到底图，不会被文件建议的背景色盖住。当前不播放后续帧，还未接入的 ICC、EXIF 组合也不会静默丢弃后继续显示。

**服务端制图 DPI** 决定服务器绘制的字号、线宽等，不是显示器缩放。在连接编辑器内可为 **GeoServer WMS** 或 **ArcGIS MapServer** 保存常用 DPI；以后双击加载即沿用。“选择参数并添加…”可以给本次图层另设一个数值，修改连接不会改变已经加载的图层。不了解 WMS 厂商时保留“不添加厂商 DPI”；MapServer 缺省为 96。该设置不改变请求的像素尺寸和地理范围，也不向 WMTS、XYZ、ImageServer 或缓存瓦片添加制图参数。

**ImageServer 的 JPEG 压缩质量** 在“选择参数并添加…”中设置。选择动态出图和服务可用的 JPEG／JPGPNG 后，可以不指定，也可以明确选 0 到 100（0 不是“未指定”）。JPGPNG 允许服务在需要透明时返回 PNG；质量值不会把 PNG 强制转换成 JPEG。该参数不用于 MapServer、缓存瓦片或点查。

1. 点空画布或顶部的**新建连接…**，填名称和 WMS 服务地址，点**创建连接**。也可以展开左上“浏览器”里的已有连接。读取目录不等于加入图层。
2. 双击可用图层，或拖到画布。要直接决定叠放顺序，把浏览器里的图层拖到左下“图层”列表的**插入线**：列表里靠上的画在上面。拖动列表中已有图层只改顺序，不复制；勾选框只管显隐。
3. 在地图内用滚轮按指针位置缩放；用平移工具拖动，或在其他工具下用中键、按住空格临时平移。工具栏的**上一视野／下一视野**和鼠标侧键用来回访当前窗口、当前画布坐标系的视野。刷新或调整窗口大小不会多出一步历史。
4. 右下角的地球按钮选择**画布坐标系**，工具栏的取景框是**全图范围**。地图失败或部分出图时，可在状态栏查看可复制的原因、重试地图；读取服务目录的停止和重试仍在浏览器里。图层信息按实际实例查看。

“视图 → 面板／工具栏”可以重新打开误关的工具，“视图 → 恢复默认布局”恢复初始工作台。调整过的面板布局在正常退出时写入连接配置旁的 `.layout.json`；不保存地图、图层或视野历史。连接、代理和自定义坐标系仍沿用各自的配置。

## 连接需要令牌或密钥时

在“新建连接”或“编辑连接”中打开 **服务身份**。已有 Bearer 令牌可选“Bearer 令牌”；使用密钥头的服务选“API Key 请求头”并选择实际名称。使用用户名和密码可选“HTTP Basic”；使用地址参数的密钥可选“API Key 查询参数”（如 tk）。密钥仍填在密码框，不拼进地址。Basic 旧服务没声明编码时默认 UTF-8，只有明确需要时才选 Latin-1。按服务说明填写可以接收身份的**操作和地址**。例如服务同时保护目录、地图和点查，就分别添加这三种操作；仅当给定路径的后代也属于同一服务时才勾“含子路径”。不要把密码或密钥拼在服务地址里。动态导出后的独立图像地址默认不继承凭据。

默认关闭程序后要重新输入秘密。Windows 可选择“在此 Windows 用户下记住”，由应用按连接加密保存；编辑时切回匿名可撤销该连接并忘记相应条目，不影响其他连接。只修改连接名称不需要重输。这些入口支持 Basic 和**预先取得的资源凭据**，与通过系统浏览器登录或自动签发 Token 不同。

### ArcGIS 需要专有令牌时

ArcGIS 浏览器登录与下述专有令牌是两条路径。在连接编辑器点 **ArcGIS 登录… → 系统浏览器 OAuth（PKCE）**，按部署方的客户端登记填写发行方、授权和换码地址、公共 client ID 与回调。点“用系统浏览器登录”后，回到 MapWeaver 等待换码完成，再保存连接。不要在应用里输入浏览器密码、授权码或 Cookie。

默认只保留本次会话的身份。若发行方给了刷新令牌，读取服务或刷新已加载的地图时可续期，不用重新添加图层。要让下一次启动也能续期，明确勾选“记住此连接及可用的续期授权”；Windows 按当前用户和当前连接一并加密保存访问及刷新令牌。没有刷新令牌、发行方拒绝或续期发送后结果不明时，过期后需重新登录。切回匿名或删除连接会忘记本地授权，不等于注销浏览器内的账号。无 Qt 宿主见 [SDK 接入](docs/SDK.md#arcgis-用户-oauthsdk-自带回环监听)。

在连接编辑器点击 **ArcGIS 登录…**。已有令牌可直接选择资源根、允许操作及发送位置。若由 Server 或 Portal 登录，应填写管理员提供的完整签发 URL；联邦模式另填 Portal 的资源根及登记服务器根。确认来源、绑定和授权范围后点击“登录并应用”，等待成功再保存连接。取消不会激活迟到的登录结果。选择服务要求的请求头或查询位置，不会因为失败自动把令牌改放进 URL。

“记住有效的资源令牌”只加密保存令牌，不会连账号密码一起记住。默认过期后需要重新登录；只有再明确勾选“另存签发密码”才允许向原地址续期。多个同时到达的续期需求合并；更改、忘记或删除本连接的身份不影响另一条独立连接。浏览器 OAuth 是另一种流程，不能拿专有令牌登录代替它。

## 加载 ArcGIS REST 地图和影像

在浏览器的 **ArcGIS REST** 根新建连接，可以填服务目录、文件夹，也可以直接填以 `MapServer` 或 `ImageServer` 结尾的服务地址。双击目录逐层展开；只取当前打开的目录，不会为了列名称预下载地图。双击服务整图或拖到地图，默认优先读取服务已有的渲染缓存。要按当前视图动态出图，使用“选择参数并添加”；选一条 MapServer 子图层时只使用该层的动态导出，不会误显示整张缓存图。

加载后可刷新或使用地图点选：地图服务显示命中要素的属性，影像服务显示可用的像元值和目录项。无渲染能力的服务类别、原始高程或多波段数据不会伪装成普通底图。当前这些入口已验证匿名服务；认证入口和完整首版范围见[项目状态](docs/STATUS.md)。

支持时间的 ArcGIS 服务可以通过**选择参数并添加… → 按视图动态出图 → 单一时刻**筛选。输入 UTC 毫秒，或带时区的日期时间（如 `2020-01-02T08:00:00+08:00`）。留空沿用服务默认；不会用电脑时钟代替默认时间，也不会给缓存瓦片追加无效的时间参数。刷新与地图点选沿用该图层的时刻。

**图像格式与签名引用。** ImageServer 的图层参数中可以选动态 TIFF；只有再选“TIFF 压缩方式 → JPEG”才可指定 JPEG 压缩质量，0 不等于“不指定”。如果导出成功但签名图像位于另一个服务器，在该 ArcGIS 连接的“签名图像附加目标”填写服务方确认的允许原点或路径；不要填一次性签名链接或密码。编辑后重新从目录加入图层，新授予的范围不会悄悄改变旧来源。

## WMS 的日期和高程怎么选？

展开服务后直接添加图层。如果服务为每个维度都声明了可用默认值，就直接出图；如果时间、高程或场景有必填项，会打开参数对话框。可以选一个列出的值，也可以在服务声明的范围内输入一个值。“选择参数并添加”可以主动更改默认选择，不改变其他已加载的图层。图层详情区分**你请求的值**与**服务报告实际采用的值**；例如请求 125 m、服务选择 150 m，不把两者显示成同一个数。

## 加载 XYZ 瓦片图

在“浏览器”的 **XYZ** 根新建连接，填写名称和服务给出的 `{z}/{x}/{y}` 模板；从下向上编号用 `{-y}`。普通服务可沿用全球 Web Mercator（EPSG:3857）、256 × 256 逻辑像素的预设，再设置最小、最大级别。**保存不请求瓦片，也不自动加图**：双击连接，或拖到画布／图层列表的插入线，即可与其他服务叠放、显隐、重投影和刷新。纯 XYZ 不提供服务端属性查询。

对区域服务，点 **网格、模板与署名…**，选“显式区域网格”，填写来源 CRS、左上原点以及每个真实级别的分辨率、矩阵列数和行数；可指定有效行列与初始定位范围。服务用 512 × 256 图像表示 256 × 128 逻辑像素时，填写**逻辑宽高 256 × 128、服务像素比 2**，地面范围不会翻倍。也可填写 1.5，使相同逻辑瓦片对应 384 × 192 的回图；若任何一边不能精确对应整数像素，则不能使用该配置。可以配置子域和非秘密模板常量；密钥应走连接身份，不填在模板常量中。桌面识别已支持的 PNG、JPEG，不凭后缀猜测。可见来源的署名显示在**画布右下角**；相同文字只显示一次，最后一个来源隐藏或移除后消失。来源链接可在图层信息查看。支持和实测边界见[项目状态](docs/STATUS.md)。

## 加载 WMTS 并查看瓦片属性

在 **WMS/WMTS** 根下新建连接：有 `SERVICE=WMTS` 的 KVP 能力链接或标准 `WMTSCapabilities.xml` 文档按 WMTS 读取；普通未标协议的服务入口分别读取 WMS、WMTS。只有一份可用目录时直接列其图层，两份都可用时会看到 **WMS** 和 **WMTS** 两组。双击可用的 WMTS 图层，或拖入画布。当前能显示服务声明的受支持 PNG、JPEG；同一画布可以叠加其他来源，不会把 WMTS 的矩阵名当成 XYZ 的缩放级。

需要指定矩阵集、样式或维度时用**选择参数并添加**；服务没有声明维度默认值时须给出显式值。地图显示后，服务若声明点选操作，可用**识别要素**查看对应瓦片内位置的属性。KVP 和 REST 均有受控验证；其他编码、认证及公开服务全范围覆盖不能由本节点推导。

普通双击 WMTS 图层时，若服务提供可用 KVP 就直接出图。在“选择参数并添加”可以选服务声明的某一条 REST 取片模板。只有必须走 REST、且当前样式/格式/维度仍匹配多条时，才需明确选一条。点查模板独立于取片；不会因为某条地址加载失败就换一个来源。

## 点击地图查看 WMS 属性

加载可查询的 WMS 图层后，在左下图层列表选择它，点工具栏的 **识别要素**（圆圈 i），再点地图实际出图的位置。右侧“识别结果”按图层、要素、字段展开；选中一行可在下方查看并复制完整名称与值。只有一个可见层时可直接点图。首次有结果才打开面板；正常无命中在状态栏提示，图层未提供查询或服务出错会说明原因。

“视图 → 识别模式”或结果面板上方可以切换**当前图层、自上而下首个命中、自上而下全部、从命中结果中选择**。最后一种先查后选，不重复发请求；Shift+点击或右键可临时使用。不要用旧图预览或留白查询；先前的结果即使保留供阅读，也不当作新位置的属性。该能力独立提供给[无 Qt 核心调用者](docs/SDK.md#wms-地图点选)。

## 桌面连接与画布坐标系

- 服务浏览器的**服务类型根**右键“新建连接”固定所属类型；WMS/WMTS 共用一类。空画布、顶部工具栏、主菜单和浏览器标题栏“更多”中的全局新建均允许选择类型，不会因为选中了某个节点就锁定类别。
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
cmake -DMAPWEAVER_DEPENDENCY_GROUP=pixels -DMAPWEAVER_CONFIGURATION=Release "-DMAPWEAVER_PERL_EXECUTABLE=<native-perl-absolute-path>" "-DMAPWEAVER_NM_EXECUTABLE=<gnu-nm-absolute-path>" "-DMAPWEAVER_NASM_EXECUTABLE=<nasm-absolute-path>" -P dependencies/Prepare.cmake
cmake -DMAPWEAVER_DEPENDENCY_GROUP=warp -DMAPWEAVER_CONFIGURATION=Release -P dependencies/Prepare.cmake
cmake -S . -B build/core -G Ninja -DCMAKE_BUILD_TYPE=Release -DMAPWEAVER_DEPENDENCY_PREFIX="$PWD/.local/deps/product/Release" -DMAPWEAVER_BUILD_GUI=OFF -DMAPWEAVER_BUILD_TESTS=OFF -DMAPWEAVER_BUILD_EXAMPLES=OFF
cmake --build build/core
cmake --install build/core --prefix out/sdk --component CoreSdk
```

普通配置/构建不下载依赖；关闭GUI/测试/示例后不需要Qt、Catch2、Python或Perl。Linux网络准备改为显式提供`MAPWEAVER_OPENSSL_TARGET`和`MAPWEAVER_OBJCOPY_EXECUTABLE`，不用Windows NASM参数；该入口保留但尚未实际验收，不据此声称Linux已可构建。

安装后的调用者以`find_package(MapWeaver CONFIG REQUIRED)`和`MapWeaver::Core`接入，显式配置安装前缀；线程、PROJ/SQLite、私有curl/OpenSSL/zlib、Expat、libpng及GDAL私有后端静态链接闭包随包导出；后端内部C++17不提升核心调用者要求。向`RuntimeOptions`提供`share/mapweaver/`的显式绝对UTF-8资源目录后，可在[MapSession](include/mapweaver/MapSession.h)调用`ResolveCrs()`，通过类型化结果取得可保留的[CrsSnapshot](include/mapweaver/CrsSnapshot.h)；不搜索其他GIS、用户目录或环境资源，不自动补高度/历元。未知局部参考不凭名称自动关联；场景分别处理无损Direct与需要客户端warp的输入，不提供公开裸点转换API。已实现路径、自动采样与GUI等剩余边界见项目状态。

同一会话可调用`DiscoverWms()`获取[WmsSourceSnapshot](include/mapweaver/WmsSourceSnapshot.h)，由[WmsLayerSelection](include/mapweaver/WmsLayerSelection.h)明确选择真实图层、缺省或命名样式、格式和请求CRS，再通过`Runtime::CreateLayerSource()`建立独立[LayerSource](include/mapweaver/LayerSource.h)。发现不改地图代，不自动发GetMap；同组合可建不同实例，新发现不改旧来源。保留全部真实格式候选，但A当前只接纳PNG来源。`GetDiagnostics()`提供有界类型化处理记录，`WmsLayerInfo::GetCrsIdentifiers()`读取有效继承的共享有序列表；任务成功不表示所有图层/样式/CRS组合可用，创建来源仍检查`metadataStatus`及必要维度/范围。地图服务兼容性优先：按服务实际声明使用HTTP/HTTPS操作地址，普通跳转允许两种协议互转，不因HTTPS转HTTP拒绝来源、不静默改写为另一协议或额外弹窗。`allowHttp`仅控制调用者直接提供的HTTP入口，不限制后续操作地址和跳转。缺必要维度缺省、矛盾地址及无法解释的CRS仍明确失败。已知但未实现的`xml:base`语义明确拒绝，不忽略后请求错误地址；场景已接无损Direct和客户端Warp；目前匿名 WMS 和常用 XYZ 瓦片均有静态 PNG 图像路径。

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

双击WMS连接读取能力，普通树只展示真实图层/分组，不再要求逐级选择Style→Format→CRS。双击图层、添加按钮或拖入地图都自动确定可用参数；Format优先选择服务声明且当前可解码的PNG。主动“选择参数并添加”仍可查看/调整真实样式、格式和请求CRS，只有单值时不要求额外选择。固定数据库中可确定的EPSG/ESRI命名偏差自动兼容并保留原请求标识；不是任意未知CRS的猜测替换。同组合可创建独立实例。常用 XYZ、WMTS 与 ArcGIS 融合缓存分别按各自格网取片，ArcGIS 动态出图按服务实际返回的范围定位，不能将这些来源当作另一种 WMS。

首层在地图尚无目标时采用所选请求CRS及可解释范围；缺范围须明确输入，不猜全球范围。视图菜单/工具栏提供目标CRS与范围、平移、指针锚点缩放、图层范围、全图、刷新和取消。放大/缩小按钮先切换工具，再在地图单击或拉框；中键可临时平移，图层可拖动排序，状态栏显示地图状态、指针坐标和地图CRS入口。全图联合全部已加入图层（包括隐藏项），隐藏项仍不请求；任一范围无法可靠解释则明确失败，不静默漏项。滚轮只合并最新目标并在75ms后提交，拖动释放提交；临时预览只变换原完整旧帧，保留旧图/更新中及Partial、Empty、Failed、Canceled真实状态，不让浏览提示遮住地图状态。关闭窗口保留事件循环至核心异步静止。

离屏Qt事件与实际离屏像素测试已覆盖上述受控流程；安装后的Windows正式程序另有受控原生操作、当前显示文字、保存恢复、图像显示和退出证据；跨屏DPI、设备色准及其他平台仍未验，不能以局部运行外推全部设备。Application具名安装Qt动态库/原生平台插件、核心资源及许可材料；Qt完整对应源码归许可材料，和可执行测试依赖分别统计，不安装本项目测试、QtTest运行库或准备工具。Linux入口保留但未实测。

## 参考资料、许可与 Git

`prototypes` 是可选的本地历史参考，`.local` 保存本地核验与显式依赖准备输出，两者均不纳入本仓库。研究资料不是产品的隐含依赖，正式构建只使用调用者明确选择的已准备前缀。ArcGISRestService 的旧 Git 与根解决方案不完整，已明确接受该限制；具体边界见参考研究，不把它描述为可运行样例。

项目保留闭源和商业集成空间，**自有代码采用[MIT](LICENSE)**；第三方与资源按[实际依赖声明](THIRD_PARTY_NOTICES.md)分别处理，不默认采用旧Demo许可证。参考开源项目和类似产品时，研究经验与代码复用分别审查。

AI 可按规则自主创建中文本地提交，不附带 AI 署名，提交前后均检查隐私和实际内容；push 由项目所有者亲自操作。不要把原始本机路径、身份、凭据或诊断输出加入提交。
