# 构建、安装与验证

## 边界

核心是C++14静态库，官方GUI单独使用C++17和动态Qt。常规构建只使用调用者明确指定、事先准备的依赖，不联网下载、不借用其他GIS安装。本文是操作入口，不是平台通过声明；当前结果、失败和未验组合统一见仓库的项目状态。

首批工具链基线为Windows 11 x64/MSVC 2022、Ubuntu 24.04 LTS x86_64/GCC 13，CMake 3.28+/Ninja。Release与Debug使用各自依赖前缀和独立构建/安装目录；Windows分别使用动态CRT `/MD`、`/MDd`，不能混用。没有准备Debug依赖时不得把Release库改名或改为C++17来绕过错误。完整的 MEM＋GTiff 准备配方当前限 Release；不要按 Debug 完整交付使用。Linux 入口存在不等于已在 Linux 构建或运行。

## 显式准备依赖

WebP 使用固定 libwebp 1.6.0 的 decoder/demux 静态闭包；`pixels` 组包含它，也可以单独用 `-DMAPWEAVER_DEPENDENCY_GROUP=webp` 准备。与已有私有库一致，显式提供 Perl 和 nm，GNU 平台另给 objcopy；在已配置的原生编译器环境运行。验证新的依赖组合时使用独立的绝对 `MAPWEAVER_DEPENDENCY_INSTALL_PREFIX`，把已核对的其余依赖放在同一新前缀供产品配置，勿覆盖既有验证安装。例如：

```text
cmake -DMAPWEAVER_DEPENDENCY_GROUP=webp -DMAPWEAVER_CONFIGURATION=Release -DMAPWEAVER_DEPENDENCY_INSTALL_PREFIX=<new-absolute-prefix> -DMAPWEAVER_PERL_EXECUTABLE=<absolute-perl> -DMAPWEAVER_NM_EXECUTABLE=<absolute-nm> -P dependencies/Prepare.cmake
ctest --test-dir <gui-test-build> -R "webp[.]Public|sdk[.]SdkCoreOnlyRelocates" --output-on-failure --no-tests=error
```

核验时分别检查归档 SHA-256、私有符号/分配钩子、独立无 Qt 的安装消费者，以及[实际桌面首展示画布](../tests/manual/windows-product-loop.md#回执与限制)。测试关闭的 Application 不随带编码器/图片查看器；CoreSdk 不安装 WebP 头作为公共 API，静态链接需要的两份库与两份许可说明随包交付。

GIF/BMP 与 ICC 在 `pixels` 组中各有独立准备入口 `wuffs` 与 `lcms`。按相同的明确工具和独立前缀准备，最终组合包含 `mapweaver_wuffs`、`mapweaver_lcms` 静态库，各自对应 Wuffs Apache-2.0、Little CMS 基础库 MIT 通知。Wuffs 是既定版本预生成的 C，不要求用户装 Go；LCMS 不从系统路径查 profile，不随包带 GPL 插件或图像验证工具。用 `raster_color[.]Public` 覆盖公共消费者的实际四协议图像/ICC 路径，用 `apng[.]Public` 覆盖 PNG 默认图和声明 MIME；正式窗口可另跑 `--case gif-bmp`、`--case icc-map` 与 `--case apng-default`，不要用测试可执行文件替换安装入口。

在源码根目录运行。Windows先在当前终端加载MSVC x64开发环境，不修改全局PATH；下列尖括号必须替换为已有工具的绝对路径。

```powershell
# 选新的绝对前缀；六个组写入同一处，产品配置和测试也选这一处。
$productPrefix = Join-Path $PWD '.local/deps/full-release'
$common = @('-DMAPWEAVER_CONFIGURATION=Release', "-DMAPWEAVER_DEPENDENCY_INSTALL_PREFIX=$productPrefix")
$tools = @('-DMAPWEAVER_PERL_EXECUTABLE=<native-perl-absolute-path>', '-DMAPWEAVER_NM_EXECUTABLE=<gnu-nm-absolute-path>', '-DMAPWEAVER_NASM_EXECUTABLE=<nasm-absolute-path>')
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=crs -P dependencies/Prepare.cmake
cmake @common @tools -DMAPWEAVER_DEPENDENCY_GROUP=network -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=wms -P dependencies/Prepare.cmake
cmake @common @tools -DMAPWEAVER_DEPENDENCY_GROUP=pixels -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=warp -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=gui -P dependencies/Prepare.cmake
```

仅SDK不需要最后一条。固定源与资源身份由`dependencies/sources.lock.json`维护；失败不换版本、不自行生成“可信预期哈希”。原包、派生源码、构建和发布前缀分开保存在忽略目录。Qt内部可选zstd压缩显式关闭，使用已有bundled zlib，不自动引入宿主额外动态库；Windows SDK ICU属于已选系统平台依赖。Qt源码准备仍需要上游构建工具；它与普通产品构建关闭测试后不需要Python/QtTest是不同边界。Linux网络准备须显式提供`MAPWEAVER_OPENSSL_TARGET`及`MAPWEAVER_OBJCOPY_EXECUTABLE`，不用Windows的NASM参数。

从空缓存准备 Windows x64 时，先确认是原生 x64 的 MSVC 开发终端。若启动器清除了 Windows 的 `PROCESSOR_ARCHITECTURE`，CMake 可能产生空的 `CMAKE_SYSTEM_PROCESSOR`，使固定 GDAL 的编译器探测与 x64 源码分支不一致。应恢复正常的开发终端；只在已核实操作系统、当前进程和目标均为原生 x64 时，才可在**这次构建进程**设置 `PROCESSOR_ARCHITECTURE=AMD64`，并用新的准备目录再配置。不要修改系统环境、强开 AVX2、混用旧产物或修改 GDAL 字节来解决此问题。测试用原始 libcurl 的 OpenSSL 查找根也必须指向本次经核验的 bootstrap，不借用宿主 OpenSSL。

`warp` 与 `gtiff` 组都由同一受控构建从固定 GDAL 源准备一份 MEM＋GTiff Release 静态库，复用 warp 钩子，不同时链接两份 GDAL。先在新的明确前缀准备 PROJ/SQLite 等前置依赖，再运行下例；发现旧 MEM-only 或输入不一致的库时会拒绝覆盖。重复运行同一命令会核对源输入、归档摘要及分发公告。版本 2 收据允许本项目文本配方在 LF 和 CRLF 检出间复用；固定补丁、上游通知和归档仍校验原字节。旧收据只在原输入字节完全相同时复用；换检出方式后无法验证旧收据时，请选新前缀而非覆盖或改写收据。不使用系统 GIS 库。普通产品配置只消费明确指定的前缀。

```powershell
cmake -DMAPWEAVER_DEPENDENCY_GROUP=gtiff -DMAPWEAVER_CONFIGURATION=Release "-DMAPWEAVER_DEPENDENCY_INSTALL_PREFIX=$productPrefix" -P dependencies/Prepare.cmake
```

应用与 CoreSdk 分别安装五份 GTiff 专用公告，包括 TIFF/libgeotiff 原许可、IJG README 与附带声明。驱动编译完毕不是产品通过：还须用独立 SDK 的 `--sdk-gtiff` 和安装应用的 `--case gtiff-grid` 分别核对服务真实网格和显示像元。

## 不带测试的正式构建

```powershell
cmake -S . -B build/core-release -G Ninja -DCMAKE_BUILD_TYPE=Release "-DMAPWEAVER_DEPENDENCY_PREFIX=$productPrefix" -DMAPWEAVER_BUILD_GUI=OFF -DMAPWEAVER_BUILD_TESTS=OFF -DMAPWEAVER_BUILD_EXAMPLES=OFF
cmake --build build/core-release
cmake --install build/core-release --prefix out/sdk-release --component CoreSdk

cmake -S . -B build/gui-release -G Ninja -DCMAKE_BUILD_TYPE=Release "-DMAPWEAVER_DEPENDENCY_PREFIX=$productPrefix" -DMAPWEAVER_BUILD_GUI=ON -DMAPWEAVER_BUILD_TESTS=OFF -DMAPWEAVER_BUILD_EXAMPLES=OFF
cmake --build build/gui-release
cmake --install build/gui-release --prefix out/application-release --component Application
```

CoreSdk不查找Qt、Catch2、Python或Perl。GUI关闭测试后只需要产品Qt，不查QtTest/Catch2/Python/Perl。准备依赖阶段的工具需求不传入使用者。示例可通过`MAPWEAVER_BUILD_EXAMPLES=ON`随源码构建，或从移位后的SDK独立构建，见同目录`SDK.md`。

Application入口为`bin/MapWeaver`，Windows带`.exe`。默认固定资源位置是程序相邻的`../share/mapweaver`；`--resources <absolute-directory>`显式覆盖，`--config <file>`选择连接目录。测试/试用时使用独立配置路径，避免读取或改写真实用户目录。关闭须等待程序自身完成异步收束，不以强杀代替退出验证。

## 测试依赖与全量验证

`sdk.SdkCoreOnlyRelocates` 会另配一个关闭 GUI、测试和示例的核心构建，从**该构建**安装 CoreSdk，再把安装目录搬走，用独立 C++14 工程接入。外层测试工程只负责启动验证，不提供被测的核心库。

```powershell
cmake -DMAPWEAVER_CONFIGURATION=Release -P tests/dependencies/Prepare.cmake
$bootstrap = (Get-Content .local/deps/network-Release-bootstrap.txt -Raw).Trim()
cmake -DMAPWEAVER_TEST_DEPENDENCY_GROUP=network -DMAPWEAVER_CONFIGURATION=Release "-DMAPWEAVER_NETWORK_BOOTSTRAP=$bootstrap" -P tests/dependencies/Prepare.cmake
cmake -DMAPWEAVER_TEST_DEPENDENCY_GROUP=gui -DMAPWEAVER_CONFIGURATION=Release -P tests/dependencies/Prepare.cmake
cmake --preset win-core "-DMAPWEAVER_DEPENDENCY_PREFIX=$productPrefix" "-DPython3_EXECUTABLE=<python-3.12-or-later-absolute-path>" "-DMAPWEAVER_TEST_PERL=<native-perl-absolute-path>"
cmake --build --preset win-core
ctest --preset win-core --output-on-failure --no-tests=error
cmake --preset win-gui "-DMAPWEAVER_DEPENDENCY_PREFIX=$productPrefix" "-DPython3_EXECUTABLE=<python-3.12-or-later-absolute-path>" "-DMAPWEAVER_TEST_PERL=<native-perl-absolute-path>"
cmake --build --preset win-gui
ctest --preset win-gui --output-on-failure --no-tests=error
```

Windows 的 QtTest 准备读取同一次 GUI 准备的收据，核对显式产品前缀中的 Core 摘要；不要用不同构建的 QtTest 代替。Linux 的 XCB 安装布局除平台插件外还包含同一 Qt 的 XcbQpa 运行库。布局检查不等于 ELF 加载、X11 窗口或 Wayland 验收。

对应Linux预设为`linux-core`和`linux-gui`，执行前仍需对应平台的实际依赖。测试Python、Catch2、QtTest、宿主HTTPS参考库和证书工具只在测试前缀；测试临时信任根不安装到系统。`product_loop`测试使用生产控件、安装后资源/Qt运行库及明确测试平台插件，不是已安装正式进程的原生输入证明；后者按仓库`tests/manual/windows-product-loop.md`另行执行。回执按构建、SDK、控件、独立进程、原生输入、DPI/字体分别标识，未运行不得汇总为通过。

## 无桌面干扰的 GUI 自动化与 WMS 清单

GUI QtTest 共用 `HeadlessTestMain.h`，在 QApplication 构造前强制 `offscreen`、禁用原生对话框和原生菜单；直接运行测试或传入 `-platform windows` 也不能切回桌面平台。插件缺失直接失败，不回退到桌面。仅当前测试进程改变环境；不操作鼠标、前台窗口或个人配置。`ConnectionStoreTests`仅用QCoreApplication，无窗口。

### 代理后端与设置

代理功能需要按当前源码**重新准备network组**：旧前缀曾关闭libcurl的PROXY/HTTP_AUTH，仅更新应用源码不能使旧库支持代理。当前准备器为既有固定libcurl启用这些能力，继续独立命名空间审计、动态CRT和固定TLS资源，不引入QtNetwork或新的三方后端。新任务应使用独立依赖前缀保留旧产物，再显式传入`MAPWEAVER_DEPENDENCY_PREFIX`，不要混用旧静态库。

正式桌面入口为“设置 → 代理设置…”，缺省跟随系统，可选择自定义HTTP/SOCKS5或不代理。确认后新请求立即采用新值，保留地图和在途请求；取消不应用。配置保存为连接配置文件名加`.proxy.json`，与`--config`隔离；普通参数原子保存，密码仅当前会话。坏结构/未知版本/外部修改不覆盖，保存失败准确提示“已应用但未保存”。Direct不关闭系统VPN/TUN，只是不使用应用层代理。

离屏清单探针现缺省`--proxy-mode system`，与正式桌面一致；可用`--proxy-mode direct`做明确直连对照。受控CTest总是显式Direct，不读取真实代理来伪造确定性结果。`proxy.*`验证HTTP、CONNECT/TLS、SOCKS5远端DNS、Basic/SOCKS认证、例外、失败不回退、更新快照、取消及关闭；`system_proxy.*`验证配置与本地真实异步PAC；`proxy_settings.*`验证真实控件/落盘/取消及地图保持。实际外网与这些受控证据分别报告。

`mapweaver_headless_wms_probe` 是**测试专用程序**，链接正式窗口、浏览模型、控制器和同一核心。它操作真实新建连接对话框/QAction、发现、遍历实际层级、添加默认有范围图层、等待实际帧并异步关闭；每服务独立进程与临时连接目录。窗口及对话框在离屏平台存在，截图用Widget抓取，不弹到桌面；这不是Computer Use或伪造界面。

构建开启GUI和测试后，可在源码根运行；尖括号须替换为显式位置，输出使用新的忽略目录：

```powershell
cmake --build --preset win-gui --target mapweaver_headless_wms_probe
python tests/scripts/run_wms_probe.py --program "<gui-build>/tests/gui/mapweaver_headless_wms_probe.exe" --resources "<product-prefix>/share/mapweaver" --qt-prefix "<product-prefix>" --qt-test-prefix "<test-prefix>" --urls "<external-wms-url-list.txt>" --output ".local/wms-observation-new"
```

输入为UTF-8/BOM可选、每非空行一个HTTP(S) URL。默认串行、项间等待0.25秒、每进程115秒上限；核心自身传输/CPU/总期限照常生效。原始清单可能含私有地址，报告也可能含服务标题/URL，只保存在调用者选定的忽略目录，不纳入提交。

需要复现“先按来源CRS加载，再切画布CRS”时，给`run_wms_probe.py`增加`--canvas-crs EPSG:4326 --timeout 180`。它使用真实坐标系选择器，记录`initialCanvasCrs`、`initialFrameGeneration`、最终`canvasCrs`／`frameCanvasCrs`／`frameGeneration`和实际`operations`质量；原`crs`仍是来源请求值。不能只看选择器接受或旧帧，必须核对最终目标、本代完整帧和像素。`headless.BestAvailableCanvasReprojection`以受控4490服务验证相同探针，`reprojection_workflow`覆盖先加载/先选CRS、刷新、全图、近似标记清除与取消后的旧帧归属。安装后C++14无Qt消费者另检查Strict/BestAvailable及关闭后质量快照。

每项保存`result.json`、进程日志、`connection.png`、`window.png`；实际取得RGBA8时另存`frame.png`。总表为`summary.json`和`summary.md`，同时记录输入与探针SHA-256、发现/来源准入/地图状态、选择参数、尺寸/像素计数、关闭与离屏断言。全部取得完整帧时退出0；任一服务/工作流失败退出1，但不会因此跳过后续项；探针退出、超时、损坏报告另列基础设施故障。正常透明帧不是损坏，不拿非透明像素数代替完整性。

`headless.*` CTest只访问受控服务，验证成功、HTTP拒绝、异常XML、小写地理CRS、带mode参数的PNG、驱动器故障隔离和强制离屏；外部清单不会自动进入默认CTest。Windows安装测试另验证同版本原生样式插件可实际实例化，以及缺失时不能被开发机插件掩盖。离屏截图不代表原生主题、设备/DPI或Linux验收。

## 工作台与交互验收

在已配置的 GUI 测试目录内，构建 `mapweaver_workbench_tests`，用 `ctest --test-dir <build> -R "^workbench\." --output-on-failure --no-tests=error` 定向验证正式控件。使用独立目录和受控 WMS，不读写日常连接或桌面布局。覆盖首屏键盘加图、服务浏览器拖入列表后的最终叠放像素、临时平移与视野历史、布局恢复与坏文件保护、紧凑对话框以及地图失败的详情/真实重试。另以 `crs_selection.Layout` 等原测试复核表格、完整适用范围说明和不同 DPR。

离屏清单探针除连接对话框、已加载窗口和帧外，也保存 `empty-window.png`，便于在同一次运行比较加图前后。Windows 上仅在测试进程使用已有的可缩放系统字体，不向安装包复制字体。用户视觉样稿不是这些截图或原生窗口的替代。

本轮 Windows 原生验收针对独立 Application 安装的可执行程序，按[真实窗口流程](../tests/manual/windows-product-loop.md)操作。离屏模拟拖放即使取得正确像素，仍不能冒充原生指针或 OLE 拖放；可访问性动作、窗口定向消息和实际设备输入分别记录。

## 静态 JPEG 后端的准备与验证

`pixels` 组准备 libpng 与固定版本 libjpeg-turbo。已有 PNG 前缀仅增量准备 JPEG 时，可在相同命令中将组名改为 `jpeg`；如需新的前缀，用 `MAPWEAVER_DEPENDENCY_INSTALL_PREFIX` 显式指定，不以改变系统安装或 PATH 代替。Windows x64 使用与网络准备相同的原生 Perl、GNU nm 和 NASM；Linux 使用显式 Perl/nm/objcopy（系统提供适用的汇编工具），该平台在本次尚未实测。私有静态库的内存申请归入当前任务账本，固定接口和符号映射不安装为 SDK 头文件。普通构建/安装不联网，不需要 Qt 图片插件或 Pillow。

`ctest --test-dir <gui-test-build> -R "jpeg\.|scene\.Jpeg|sdk\.SdkCoreOnlyRelocates" --output-on-failure --no-tests=error` 包含解码、受控细节和独立接入：非对称 JPEG 检查颜色/取向、灰度/透明度、错误和预算；WMS 只声明 JPEG、WMTS 非方瓦片、XYZ 实际格式与显式不匹配分别验证。Pillow 只用于维护已提供的自制夹具，不是运行测试的依赖。应用和 SDK 的第三方材料保留项目原许可；This software is based in part on the work of the Independent JPEG Group.

## 受保护资源和 ArcGIS 登录核验

OAuth 的回环和授权码测试使用真实的本机回环套接字、临时 HTTPS 发行方和独立受保护的地图资源。运行 `ctest --test-dir <gui-test-build> -R "^oauth\.|ArcGisOAuthCanceledExpired|SdkCoreOnlyRelocates" --output-on-failure --no-tests=error`。受控浏览器在管道中读取授权 URL，不复用日常浏览器资料；回执分别核对一次 S256 换码、作用域内地图读取和点查、错误或取消时零凭据发布。不能从这些验证推导真实租户注册或正式桌面浏览器已经通过。

在 GUI 测试构建运行 `ctest --test-dir <gui-test-build> -R "AuthenticatedWms|ScopedWmtsXyz|ScopedServiceCredentials|BasicWaitsForRealm|QueryKeyIsEncoded|ArcGisIssuedAndFederated|ArcGisDesktop|ConnectionIdentityEditor|SdkCoreOnlyRelocates" --output-on-failure --no-tests=error`。夹具在回环分配专用实例，只接受公开合成材料；记录请求次数、角色、受保护与匿名资源的区别，不记录密码、签发表单、认证头或原始查询密钥。Windows DPAPI 用例只读写临时目录中的指定条目。

需分别核对：签发/显式联邦交换是否成功、**最终地图与点查**是否确属所选账号、公开图片是否没有父身份、短时令牌过期后的行为。未另存签发密码时无第二次签发 POST；显式另存时同时两次刷新只触发一次续期。移位 SDK 还从纯 C++14 调用者对两种资源身份取图、刷新、点查和撤销。受控流程不证明特定生产租户或真实用户已接受。

## WMS 维度核验

运行 `ctest --test-dir <gui-test-build> -R "WmsExplicitDimensions|WmsNearestAndCurrent|WmsMissingDimensions|WmsDimensionDefaults|SdkCoreOnlyRelocates" --output-on-failure --no-tests=error`。夹具用不同时刻、高程、场景编码实际像元，点选端仅在参数与真正的出图请求一致时返回记录；正式控件覆盖必填、非法输入、取消不取图及最终出图。相同值域下可区分两类证据：客户端发送 125 m 不代表服务器报告了 125 m；服务不报告时间时，“未知”是预期结果。

## ArcGIS REST 和四类来源叠图

运行 `ctest --test-dir <gui-test-build> -R "ArcGis|FourServiceFamilies|SdkCoreOnlyRelocates" --output-on-failure --no-tests=error`。受控服务显式返回非连续缓存级别、比请求更大的真正导出图、仅本次有效的图片地址，以及 HTTP 成功但业务失败的 JSON。断言覆盖像元、刷新、两种 Identify、四种服务同场景的合成顺序和隐藏、以及正式窗口从空目录加图；不依赖公网。

测试关闭的 Application 和 CoreSdk 分别安装。在 SDK 安装的 `share/doc/MapWeaver/examples` 上用 CMake 配置独立消费工程，设置 `CMAKE_PREFIX_PATH=<sdk>`，构建 `mapweaver_arcgis_view`；参数见[使用指南](SDK.md#arcgis-rest目录整图子层与点选)。受控夹具、真实 Windows 窗口和公开服务观察分别记录，任一不能代替另一种。

时间夹具在 MapServer、ImageServer 分别以不同颜色和记录区分服务默认、显式 epoch 0 及不同日期。安装消费者用 `tests/scripts/run_fixture.py --sdk-arcgis-time` 核对动态出图和点查均带同一 UTC 毫秒、图像引用不被追加参数且不读缓存。原生 Windows 可按[实际窗口时间核验](../tests/manual/windows-product-loop.md#arcgis-单时刻复核)从“选择参数并添加”输入显式时区、刷新并点查。

## XYZ、WMTS 与双协议浏览器的验证入口

在已准备正式依赖、测试依赖的 GUI 测试构建目录运行以下命令。受控服务只在本机临时启动，证书、连接目录与请求日志保留在测试工作目录，不动用户已有连接或代理设置。

```text
ctest --test-dir <gui-test-build> -R "scene\.(Xyz|RegionalXyz|Wmts)|workbench\.(XyzConnection|RegionalXyz|DualProtocolConnection)|sdk\.SdkCoreOnlyRelocates" --output-on-failure --no-tests=error
```

- XYZ 验证四片的空间位置、反向行及跨 CRS，在另一来源下检查缺片区域、刷新代与保留旧帧。区域夹具另用非连续 z、非二次幂矩阵、限界、子域及须编码的文字常量，核对真实地址和最后像元；服务和显示倍率分别取 1、2，单改声明造成的尺寸错配必须失败。ArcGIS 的双 LOD 缓存另用相同物理网格及不同显示倍率，确认不会因 XYZ 的逻辑选级而退到较粗级。正式控件从新建连接填写 UTM 网格到加图，验证右下署名、重复合并、显隐和 SDK 原像元互不影响。
- 分数服务倍率的区域夹具分别固定返回 384×192、110×220，验证 1.5×、1.1× 与屏幕缩放独立；测试单边非整数以及与已知倍率相邻的不同浮点值会被拒绝。独立 SDK 同一消费者可用 `--sdk-xyz-fractional` 复跑；从实际 Windows 安装版复核启动、F5 后不同代的屏幕像元和署名见[非输入桌面复核](../tests/manual/windows-product-loop.md#xyz-区域网格高清和署名复核)。
- WMTS 使用真实 KVP 参数和 REST 模板，非数字矩阵名、非方瓦片、受限行列、纬经轴序、缺少维度默认、缺片及独立图层包络分别测试。同址双协议从两个真实能力响应建不同分组。
- 移位 SDK 用例创建安装树以外的 C++14 调用者，不查找 Qt、Catch2 或 Python 包。WMTS REST 验出图、片内点选、刷新与关闭后读取；区域 XYZ 对比有署名、刷新和无署名三帧的每个 RGBA 像元，并由服务独立核对三次均读同一反行地址且未强迫绕过缓存。测试关闭的正式 SDK 可用相同消费者及 `tests/scripts/run_fixture.py --sdk-xyz-regional` 分别复核。它与 Windows 安装后窗口的截图核验是两层证据，不能相互替代。

手工使用正式应用时，可将服务方提供的明确 WMTS 能力地址填入 **WMS/WMTS**，或在 **XYZ** 中填模板；加入图层后平移、刷新并尝试点选。只有声明查询的 WMTS 才会发片内请求，XYZ 不会。已审阅的真实覆盖与剩余限制见[项目状态](STATUS.md)。

## WMS 点选的验证入口

在按上文配置的 Windows Release GUI 构建目录执行 `ctest --test-dir <build> -R "Identify|SdkCoreOnlyRelocates" --output-on-failure --no-tests=error`。可控服务只有收到生成原图时的同组参数和正确片内坐标才返回指定要素。协议/核心测试区分两个 WMS 版本、图层顺序、转轴、重投影分片、替代/取消、编码/解析、空集合/部分失败；工作台测试用真实控件点击，并验证候选选择不再联网；SDK 用移位安装后的 C++14 调用者在关闭后读取保留结果。它们不替代正式安装进程。

手工复核可用测试树的 `python tests/manual/review_workbench.py --interactive --application <installed-MapWeaver> --work-root <temporary-directory>`。从“工作台验收”加入底图或道路，选“识别要素”并点击非中心位置，核对属性里的源图行列；叠加不同来源后依次试四种模式。服务、连接、布局与请求记录都在隔离验收环境中，不使用日常配置。正式程序的成功/错误/恢复证据见[当前状态](STATUS.md)。

## 连接与坐标系交互的离屏复核

正式窗口的浏览器菜单、连接输入、自动发现／独立停止、筛选保持、画布CRS与自定义库均复用正式核心。新增测试分别归入`browser_interaction`、`browser_workflow`、`crs_catalog`、`view_bounds`、`canvas_crs`、`custom_crs_store`、`custom_crs_dialog`、`crs_selection`和`crs_area_preview`；可按这些CTest前缀定向执行，但交付前仍需完整回归。

`product_loop.InstalledUsabilityEndToEnd`从空配置经过生产对话框、自动能力读取、浏览筛选与节点菜单、真实地图帧、自定义管理及画布坐标系选择、真实刷新和关闭重读，使用独立安装资源及受控服务记录实际请求。它是强制offscreen控件路径，不是独立安装进程的原生键鼠或设备验收。测试界面在Windows只读注册系统已有的可缩放字体以避免通用offscreen字体匹配伪影，不复制／分发字体或修改系统设置。

范围预览的缩放、拖拽、双击复位以及全文滚动/选择由`crs_area_preview`和`crs_selection`验证；目录迟到既覆盖同名自定义条目的身份保持，也覆盖已有实际快照从临时行迁入标准目录时名称/类型/来源筛选不清空选择，以及下一次主动筛选恢复严格匹配。图层信息从真实成功请求到失败/移除有独立受控回归。连续选中像素检查覆盖当前可用样式（包括Windows11）和分数DPI；这些仍是offscreen样式代码测试，不是原生主题/键鼠验收。范围复制使用Qt标准只读文本控件，测试检查完整文档、选区及copyAvailable，不触碰主机剪贴板。

连接与导航回归使用`connection_store`、`browser_workflow`、`gui_shell`、`map_widget`和`service_browser`：包含任意字符软换行、全类别名称冲突/旧目录兼容、正式表单弹框及草稿保持、保存失败经实际能力读取/地图变化后持续可见、恢复目录可写后的显式保存，以及非中心点击/滚轮/中键和旧拖放CRS快照。空地图响应由`scene.EmptyMapResponseIsRemoteFailureNotInvalidArgumentsOrTransparentImage`和`map_controller.EmptyRefreshKeepsExplicitOldFrameAndCanRetry`经真实受控HTTP验证，另保留合法透明图成功对照；这些不是远端服务已恢复的证据。外网复核仍通过上述离屏清单探针，读取`mapStatus`、`frameCurrent`和最终像素结果，不以HTTP200或MIME单独判成功。

Windows系统警告可能混入非UTF-8字节。测试运行器保留这些字节的转义表示，不屏蔽警告，也不让终端编码异常覆盖真实子进程退出码；`test_runner.QtLogPreservesNonUtf8WarningAndExitCode`覆盖严格本地编码输出下的成功和失败分支。

CRS预览使用嵌入的Natural Earth离线轮廓；普通构建不运行派生脚本、不下载底图、不增加QtSvg或数据库驱动。来源／摘要与public domain许可说明安装在`share/licenses/MapWeaver/natural-earth`。非地球和无声明范围分别提示，不伪装成全球覆盖。CoreSdk不依赖这些GUI资源。

独立验证GUI开启、测试关闭时，使用一个新的构建目录，显式设置`MAPWEAVER_BUILD_GUI=ON`、`MAPWEAVER_BUILD_TESTS=OFF`、`MAPWEAVER_BUILD_EXAMPLES=OFF`和产品依赖前缀；不提供测试前缀。配置trace中的`find_package`不得发现QtTest、Catch2或Python。正常`Application`组件仍不得包含测试程序、QtTest或offscreen插件；离屏测试插件只来自测试运行器显式选择的位置。

自定义库与连接配置文件相邻、文件名追加`.crs.json`。它有8MiB文件／1024条目／名称和定义各64KiB UTF-8上限，未知格式、锁和外部改动保护原文件，保存失败保留编辑草稿；切换条目和新增会临时保留各草稿，关闭管理器才放弃未保存内容。重新加载定义不恢复上一进程的未知工程参考身份；同进程同条目／定义修订才复用实际解释快照。

## 安装清单与发布限制

| 组件 | 包含 | 不包含 |
| --- | --- | --- |
| CoreSdk | 公开头文件、静态核心及具名静态链接闭包、CMake导出、固定资源、构建/SDK说明、正常示例源码和许可 | Qt、测试源码/运行库、证书私钥、工具及原始日志 |
| Application | 正式程序、Qt Core/Gui/Widgets动态库、对应原生平台插件及Windows原生样式插件、固定资源、说明和完整许可/对应Qt源码 | QtTest、Catch2、离屏探针与测试平台插件、测试夹具、私钥及准备工具 |

Windows构建输出和Application都部署`bin/styles/qmodernwindowsstyle.dll`（Debug带`d`后缀），不从另一套Qt安装复制插件。它与`platforms/qwindows.dll`职责不同：前者提供现代原生控件风格，后者提供Windows窗口系统。保留Qt按系统自动选择风格，不强制自创主题；只有平台插件而没有样式插件仍可能运行，却退到内建经典Windows样式。

固定资源为`proj.db`、`crs-resources.txt`、`ca.pem`、`network-resources.txt`；资源目录显式定位且身份核验，地图数据不搜索宿主PROJ/系统CA，不运行时下载格网；系统PAC获取与验证遵循WinHTTP平台机制。Qt对应源包、原始许可和通用重建/替换说明在`share/licenses/MapWeaver/qt6-base`。上游源码包自身包含的自测源码不等于向产品安装测试运行时。动态链接不是完整发布义务自动满足的保证。

本批次不自动打包或安装系统VC运行库、不承诺任意宿主版本ABI；运行环境依赖、Linux系统库、安装器/签名及正式发布组合仍须逐项核验。缺失依赖、失败输出和第三方警告应保留，不通过禁警告、伪造资源或修改验收阈值掩盖。
