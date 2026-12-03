# C++核心接入

## 获取与语言边界

使用安装组件 `CoreSdk`，链接 `MapWeaver::Core`。公开头和调用者是无 Qt 的 C++14；CMake 从 SDK 自身布局引入 PROJ/SQLite、受控 HTTP/TLS、XML、像素解码与颜色管理以及单一 MEM＋GTiff 静态库和必要系统库。无需另装 QGIS、GDAL 工具、Qt 图片插件或测试框架。公开类型可随 SDK 版本扩充，不承诺任意版本的二进制 ABI，可移位安装不等于热卸载。

只安装 CoreSdk 的读者可从同目录的 `examples/` 独立构建两个示例。安装版指南直接链接包内文件；标作“见源码”的验收材料在对应版本的源码树中，不是 SDK 的运行依赖。

## 代理配置与更新

核心新增`ProxyOptions`，不包含Qt类型。为避免旧SDK因宿主环境突然改变路由，`RuntimeOptions::proxyOptions`缺省为`ProxyMode::Direct`；**正式桌面应用显式缺省为System**。可在创建时配置，也可调用`Runtime::SetProxyOptions`更新后续HTTP请求；资源位置和预算仍不可热调。

```cpp
mapweaver::RuntimeOptions options;
options.proxyOptions.mode = mapweaver::ProxyMode::System;
const auto created = mapweaver::Runtime::Create(options);
```

`Custom`使用`ProxyType::Http`或`ProxyType::Socks5`及显式`host`/`port`。host是主机/IP而非带路径的URL；IPv6可带括号。HTTP代理通过CONNECT承载HTTPS目标，SOCKS5由代理解析目标名称。可提供username/password及bypassHosts；当前HTTP代理认证为Basic，SOCKS5为用户名/密码，不承诺Digest、NTLM或集成认证。TLS-to-proxy及未明确SOCKS版本不假装已支持。

`SetProxyOptions`线程安全、有界验证并原子发布，失败保留旧值；关闭后拒绝更新，`GetProxyOptions`仍可取得当前独立副本。每个已接收HTTP请求保留原配置；重试/跳转不会改用新应用设置，System按新目标解释该次系统配置。新请求读取最新配置，不取消已有任务、不清场景或地图代。调用者须检查返回Status，配置接纳不等于代理可连接或地图成功。

Custom才使用端点、认证和自定义例外；System遵循系统配置/例外，Direct显式忽略代理环境。Windows只读当前用户设置并异步解析PAC/WPAD；Linux常见环境分支存在，但本轮未作Linux或真实WPAD验收。PAC采用首候选；自动解析失败只有明确的有效手动代理才可兜底，不自动补Direct。解析结果就绪与原生句柄退休分开，取消/截止/关闭继续真实收束。

总UTF-8文本最多64KiB，host最多4096字节、username/password各16384字节、例外最多256项且每项4096字节；Custom端口为1—65535。密码只由调用者和会话持有，不由核心保存；查询副本也包含秘密，宿主不得写入日志。代理错误分别报告`ProxyResolutionFailed`、`ProxyAuthenticationFailed`、`ProxyConnectionFailed`，不输出端点或凭据原文。

```cmake
cmake_minimum_required(VERSION 3.28)
project(MapClient LANGUAGES CXX)
find_package(MapWeaver CONFIG REQUIRED)
add_executable(MapClient main.cpp)
target_link_libraries(MapClient PRIVATE MapWeaver::Core)
set_target_properties(MapClient PROPERTIES CXX_STANDARD 14 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
```

配置时显式传入`CMAKE_PREFIX_PATH`，使用与SDK相同的工具链、平台、Release/Debug和动态CRT。完整复制安装目录后可移位，不依赖原源码或原前缀。禁止把测试前缀塞进使用者路径来补缺失依赖；具体构建命令见同目录`BUILDING.md`。

## 正常WMS示例

安装后`share/doc/MapWeaver/examples`是独立CMake工程，只使用公开核心，没有测试服务器地址、断言或测试依赖。先设置shell变量`$sdk`为移位后的SDK绝对目录、`$url`为调用者选择的匿名WMS入口：

```powershell
cmake -S "$sdk/share/doc/MapWeaver/examples" -B build/wms-example -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$sdk"
cmake --build build/wms-example
& ./build/wms-example/mapweaver_wms_view.exe "$sdk/share/mapweaver" $url
```

仅两项参数时只发现能力，列出真实层级、请求Name、样式和CRS标识以及GetMap格式，不发图像请求。完整渲染参数为：

```text
wms_view <absolute-resource-directory> <wms-url> <layer-name> <style-name-or-empty> <format> <request-crs> <minX> <minY> <maxX> <maxY> <width> <height>
```

空样式字符串表示服务缺省`STYLES=`；传参工具必须真的保留空字符串。名称有歧义时示例拒绝，完整宿主应从当前快照明确选择`layerId`。四个范围值使用所选CRS缺省显示轴的原单位，不是协议BBOX轴序；不把经纬度数值跨度说成地面等距。示例目标与来源使用同一CRS快照，构造明确外边界网格，渲染后再刷新一次，打印帧身份、尺寸和首像素，然后等待异步关闭。它演示API使用，不是另一个地图GUI或稳定命令行产品，不猜全球范围、不自动换CRS/格式，也不增加影像导出功能。

## 一条完整业务链

`WmsConnectionSpec::url`可为服务入口或完整GetCapabilities链接；完整链接中的受支持VERSION自动采用，不与缺省`preferredVersion`构成拒绝条件，无显式版本时该字段仅决定协商起点。实际响应版本决定快照和后续GetMap轴序，客户端拥有的WMS操作参数会统一重建，其他部署参数保持原编码。

WMS候选首先按真实权威名解释；服务将未登记的EPSG编号用于已登记的ESRI同编号时，可自动按该固定定义兼容，并通过`RegisteredEsriCrsAlias`诊断说明，候选`identifier`与实际请求仍保留服务原值。通用`ResolveCrs()`不会因此把不存在的EPSG登记说成存在。SDK调用者仍以完整`WmsLayerSelection`表达选择，官方GUI的默认选择和主动参数窗口只是应用层适配，不把Qt或GUI策略引入公共核心。

1. `Runtime::Create(options)`使用显式绝对UTF-8资源目录，创建后通过`CreateMapSession()`取得空会话。创建不意味着已经完成所有后端资源校验或网络工作。
2. `DiscoverWms(connection)`返回逻辑任务；轮询或通知后查询`GetOutcome()`，再读取`GetWmsSource()`。检查任务/结果类型及状态，不能把同步受理当作完成。
3. 保留`WmsSourceSnapshot`，使用真实`layerId`、缺省/命名样式、Format及请求CRS组成`WmsLayerSelection`。不可用候选仍可查看；`CreateLayerSource()`是最终来源准入，同组合每次成功创建独立实例。
4. `SceneSpec`由地图目标`ViewSpec`、底到顶的`SceneLayer`及输出选择组成。目标CRS与各来源请求CRS独立；可证明Direct时保持无损，否则使用同一操作规划实际源网格并重采样，不自动改来源请求CRS。`ApplyScene()`同步拒绝时不换代、不修改旧场景。
5. 任务成功/部分成功后取得只读`FrameSnapshot`。`Partial`保留合法新内容和逐源失败；`Empty`表示没有可见图层，不等于正常透明图；失败不会用旧图补新代缺口。
6. `Refresh()`重新获取最后已接收场景，旧读取不能满足新刷新。`Cancel()`撤销相应工作资格，但终态、通知与GUI呈现是不同状态，宿主仍须核对会话/任务/代和自己的显示修订。
7. 显式`Close()`先停止新访问并异步收束；只有`CloseHandle`对应屏障才能证明用户访问关闭或资源静止。保留帧/CRS/来源可在关闭后继续只读，最后引用仍归原预算，不能把门面关闭写成所有对象已释放。

## XYZ 瓦片与 WMS 调用迁移

通过同一运行时的 `MapSession::ResolveCrs()` 取得来源 CRS 快照，填入 `XyzSourceSpec::crs`，再设置 `name`、`urlTemplate`（含 `{z}`、`{x}` 和 `{y}` 或 `{-y}`）。默认 `WebMercator` 网格为 EPSG:3857、256×256 逻辑像素，`minZoom`/`maxZoom` 默认为 0—18。HTTP 初始模板须显式置 `allowHttp=true`。`Runtime::CreateLayerSource(const XyzSourceSpec&)` 校验并持有配置副本，不会请求瓦片。将结果加入 `SceneSpec::layers`，再用 `ApplyScene()` 或 `Refresh()` 取片并获得合成帧。

对于 `XyzGridKind::Regional`，`grid.origin` 是来源 CRS 默认显示 X/Y 顺序的左上原点，`grid.tileWidth/tileHeight` 是逻辑尺寸。为每个真实 z 填 `XyzGridLevel`：逻辑像元分辨率、完整矩阵的列数与行数、可选的闭区间 `[minColumn,minRow,maxColumn,maxRow]`。区域级别只来自矩阵表，不叠加全球预设的最小/最大级。可选的 `displayBounds` 用于定位，**不裁剪每一片像元**；限制实际请求用逐级行列界限。z=3 但矩阵只有两行时，顶部行的 `{-y}` 是 1，不是 7。

服务像素比 `servicePixelRatio` 与宿主的 `ViewSpec::displayPixelRatio` 分开。以 UTM 来源、左上 (500000, 4200000)、分辨率 10 米、逻辑瓦片 256×128 为例：2× 服务应返回 **512×256，源采样间距 5 米**；地面范围仍是 (500000, 4198720) 到 (502560, 4200000)。不会因回图尺寸不符而猜另一倍率。宿主以物理像素提交目标网格，仅在知道逻辑显示比例时另设置显示倍率；默认 1 适用于无显示设备的调用者。这个 XYZ 逻辑选级规则不改变 WMTS、ArcGIS 既有物理 LOD。`SourceRequestResult` 的 `hasXyzAddress` 与 `xyzZoom/xyzColumn/xyzRowFromTop` 可核对实际选级和原片位置。服务也可以声明分数，例如 1.5× 对应 384×192，但两边都须能从整数像素数反算出同一声明倍率；不向上或向下取整。倍率与显示缩放的分层实测边界见[项目状态](STATUS.md)。

模板 `{s}` 只用于主机标签，按显式子域清单分配；自定义常量在路径或查询**值**中按原始 UTF-8 组件编码一次，不能替换查询键或用于保存凭据。每个实际取片目标仍单独核验身份范围。`attribution` 和可选 `attributionUrl` 供宿主按来源要求展示，核心不访问条款链接、不往 RGBA 中绘字。独立调用者的完整示例和逐像元检查在仓库的 `tests/consumer/XyzConsumer.cpp`（`RunRegionalXyzConsumer`）。

旧代码的 `layer->GetSelection()` 固定返回 WMS 选择。现在协议无关的调用者用 `GetDisplayName()`、`GetDisplayBounds()`、`GetCrs()` 和 `GetKind()`；需要 WMS 样式或能力时，先检查 `const auto* selection = layer->GetWmsSelection()` 非空，再访问 `selection->styleName` 或 `selection->source`。XYZ 可用 `GetXyzSpec()` 读取创建时的配置，不能当成可查询 WMS 图层。两个按类型接口均返回借用指针，持有来源期间有效。独立 SDK 用例从移位安装按四象限的像元和刷新代验证，不依赖 Qt 或 GUI 图像插件。

## WMTS 1.0.0 来源与片内点选

通过 `MapSession::DiscoverWmts(const WmtsConnectionSpec&)` 取得发现任务：KVP 入口使用 `WmtsCapabilitiesBinding::Kvp`，已有能力 XML（文件名不必固定）使用 `Document`，后者按原 URL 获取。终态的 `TaskOutcome::GetWmtsSource()` 提供实际图层及矩阵集。读取每项状态和 CRS，再构造 `WmtsLayerSelection`：填写原图层、样式、格式、矩阵集标识，按需填写维度单值；`Kvp`/`Rest` 可分别要求相应取片绑定，`Automatic` 使用服务已声明的可用绑定。

在同一 `Runtime` 创建实例，加入常规场景并调用 `ApplyScene()` 或 `Refresh()`。矩阵的原点、轴序、尺寸、真实层级标识与有效行列由核心解释。服务若提供 GetFeatureInfo，可沿现有 `MapSession::Identify()` 传入当前帧物理像素；**调用者不用自己算 TileRow/TileCol 或片内 I/J**。没有成功原片、缺默认维度、绑定不可用等情况显式失败。移位安装消费者用 REST 的非数字矩阵和指定日期核对最终像元、片内点选与刷新。

同一格式可能有多条 REST 模板。用 `WmtsSourceSnapshot::GetEligibleResourceTemplates(selection, kind, format)` 查询本次选择下可用的 ID；可结合图层的 `resourceTemplates` 查看用途、格式及维度占位。ID 仅属于该快照，不要跨重新发现保存使用。瓦片可指定 `tileTemplateId`，点查按格式在 `featureInfoTemplateIds` 中单独选择。未指定时优先可用的 KVP；必须走 REST 且多个合格候选时，不猜第一条。点查的某个格式不确定不阻断地图；显式点查未能选择的格式也不会静默改发另一种。

## ArcGIS REST：目录、整图、子层与点选

`MapSession::DiscoverArcGis()` 异步读取一次 `ArcGisConnectionSpec` 指定的真实资源。任务结束后检查状态，再用 `TaskOutcome::GetArcGisSource()` 查看类型。目录用 `GetEntries()` 列出下一层，每项的地址需另行发现，不递归抓取；MapServer/ImageServer 分别提供可选图层、缓存、导出和点选能力。未知服务类型不具备加图语义。

将服务快照放入 `ArcGisLayerSelection::source`，可在 `layerIds` 填真实的 MapServer 子层编号。用 `Runtime::CreateLayerSource()` 绑定，再像其他来源一样 `ApplyScene()`、`Refresh()` 和 `Identify()`。整图的 `Automatic` 优先用具备渲染语义的缓存；子层只允许动态。用 `GetArcGisSelection()` 查看实际选择。动态导出的 `SourceRequestResult::exportIntent` 是请求意图，`grid` 是实际回图网格；不可拿前者替代后者做配准或点查。没有查询能力不影响出图。

安装的 `examples/arcgis_view` 是普通外部 C++14 示例。运行 `mapweaver_arcgis_view <resource-dir> <service-url> --dynamic --identify` 会输出实际像元数与点查记录数；缓存用 `--cache`，地图子层可另加 `--layer <id>`。基础示例不读取用户凭据。

ArcGIS 单时刻：检查 `catalog->GetTimeInfo().supportsTime`；有 `hasExtent` 时两端为 UTC epoch 毫秒。设 `selection.mode=ArcGisRenderMode::DynamicExport`、`selection.hasTimeInstant=true`、`selection.timeUtcMilliseconds=1577923200000LL`。默认不发送 `time`，显式 0 则代表 1970 年起点。不要在服务根地址中拼入 `time=`。同一实例的显示、刷新、识别使用同一值，服务器未报告实际时刻时不推定命中；普通缓存没有时间语义。安装示例可使用 `--dynamic --time-ms 1577923200000 --identify`。

## WebP 与静态预览标记

WMS 和 WMTS 按服务实际声明选择 `image/webp`；XYZ 可显式设为该格式。普通 VP8/VP8L 和透明 WebP 与其他地图进入同一渲染管线。动画只显示第一张完整画布：保留图块偏移，从透明开始，不用 ANIM 背景遮掉下层地图。已接入可执行相对色度变换的常见 RGB ICC v2/v4。内嵌 Exif 的主图取向（1–8）按原值记到 `SourceRequestResult::exifOrientation`，不旋转服务网格；只有缩略图有方向时主图仍为 0。冲突的取向或无可靠解释的色彩不伪装成功，ArcGIS 的混合 PNG/JPEG 也不接收 WebP。

在每个 `SourceRequestResult::isStaticPreview` 上可检查所解码原片是否是静态预览；在帧的 `FrameLayerResult::containsStaticPreview` 上可判断本层进入当前帧处理的内容是否含静态预览。它与地图完整性、透明度、显示代数相互独立；普通静态 WebP 或纯底图不标记。桌面状态提示与图层信息对应当前显示的帧，而非根据文件后缀猜测。

## PNG 默认图、GIF/BMP 与嵌入 ICC

对其他格式，PNG/APNG 使用 IDAT 作为默认图；GIF 显示逻辑画布中的第一张展示图，图块以外优先采用有效的全局调色板背景，透明索引像元保持透明。BMP 正确区分 32 位保留字节与显式 alpha 掩码；RLE 未编码的区域透明，明确写出的索引 0 按调色板出图。常用 MIME 分别是 `image/png`、`image/apng`、`image/gif`、`image/bmp`。WMS、WMTS 仍以服务的实际声明为准。

在 `SourceRequestResult::usedIccProfile` 可查某原片是否实际用嵌入配置完成转换，而不是从 MIME 或显示颜色猜测。转换采用相对色度，不启用黑点补偿；`RgbaFloat32LinearPremultiplied` 平面可保留负颜色分量或大于 alpha 的有限颜色分量，8 位输出按呈现域裁切并在帧元数据中报告。透明度不是颜色通道，不进入 CMM，也不因拼接或重投影而再次预乘。

PNG 按 `cICP → iCCP → sRGB → cHRM/gAMA` 处理优先级。已接入常见的全范围图像 RGB、BT.709/sRGB、P3、BT.2020 原色配合线性或 sRGB 传递、完整有效的 `cHRM+gAMA` 及灰度 `gAMA`。无标记按约定 sRGB；已声明但未支持时不当无标记。保留原始 16 位样本；按显式原色/传递处理不等于 `usedIccProfile`。具体位深、alpha 与 ICC 组合以逐片处理记录和[验收范围](STATUS.md)为准。

## TIFF / GeoTIFF 的服务格网

TIFF 是服务返回的已渲染栅格，不是本地文件导入或任意数值影像。WMS、WMTS 按声明选 `image/tiff` 等相应格式，XYZ 使用明确格式；ArcGIS 动态导出选择 `tiff`。无地理声明时使用当次服务格网；有声明时须同时解释 CRS 和像元外边界，归一 Area/Point 后四个原片角点最大误差不得超过 **0.001 个物理源像元**。ArcGIS 以导出 JSON 实际返回的范围和尺寸核对，不用原请求 bbox。超限、冲突、无法判同不作正常图；不主动找世界文件或外部格网。

成功原片的 `SourceRequestResult::tiff` 可读位深、带数、关联 alpha、独立 mask、逐带 NoData 声明、有无嵌入配准和实际最大偏差；空指针不是“偏差为零”。常用整数灰度、调色板、RGB(A) 经有界内存解码；多页仅预览主图，标静态预览。独立 mask 与颜色 alpha 是两回事；声明 NoData 不改写为透明色。开发者可对照[使用已安装 SDK 的消费者测试](../tests/consumer/GtiffConsumer.cpp)。

## JPEG 地图和瓦片

对于 WMS 和 WMTS，从服务实际声明的格式中选择 `image/jpeg`。桌面仍优先 PNG；只声明 JPEG 时可以直接加图，不会请求服务没有声明的 PNG。JPEG 没有透明通道，WMS 的 JPEG GetMap 和相应点选参数都按不透明图处理。XYZ 的 `XyzSourceSpec::format` 缺省仍是 `image/png`，可设为 `image/jpeg`；空串表示按响应及图像实际编码自动识别，不限于 JPEG 和 PNG，也支持已接入的 APNG、WebP、GIF、BMP 和 TIFF 配置档；正式桌面的常用 XYZ 预设使用这种方式。显式选择的格式仍须与响应 MIME 和真实编码一致，不按后缀猜测、不因解码失败而静默换格式。

当前配置档为 8 位灰度、RGB/YCbCr 的基线/渐进静态图。解码按实际原尺寸进行，交付的不透明 RGBA 走同一套重投影和合成，截断图不靠补 EOI 当成功。未标记的常见图像按 sRGB 解释；CMYK/YCCK、多图及未能转换的 ICC 等不伪装为普通 sRGB。服务原图网格已有明确地理配准时不按照片标签旋转；`SourceRequestResult::exifOrientation` 保留原编码取向提示，0 表示未声明。第三方声明：This software is based in part on the work of the Independent JPEG Group.

## ArcGIS 一次性签名图像

对于 `export` / `exportImage` 返回的已签名 `href`，缺省只信任**原保存服务同源 HTTPS**。从跨源目录发现子服务时，显式传递 `ArcGisConnectionSpec::signedImageConnectionOrigin`（原连接原点，不含路径、查询或凭据）；批准的其他目标写到 `signedImageTargetRoots`，用无查询的原点或精确路径根。授权一个 CDN 路径不等于授权同源的其他路径。已有签名作为不透明的临时凭据原样消费，不附父令牌、不改参数、不在错误或快照中返回签名。过期或重定向不自动重放，刷新可重新导出。普通匿名子图的跳转策略不因本条改变。

## 一条连接一个资源身份

匿名调用者不需要任何新设置。对已获授权的服务，可在 `ConnectionAuthSpec` 选择预供给的 `Bearer` 或 `ApiKeyHeader`，再列出 `ResourceAccessScope`。每项给出授权 URL、`Catalog/Map/Tile/Identify/ImageReference` 中一个操作、是否覆盖路径后代、是否明确同意该 HTTP 范围发送凭据。URL 中如有非秘密查询条件，每个条件须在实际地址中唯一且相符。同源的不同服务不因此自动共享账号。已知可用的密钥头有 `X-Api-Key`、`Api-Key`、`apikey`、`X-Goog-Api-Key` 和 `Ocp-Apim-Subscription-Key`；不能用它替换 Host、Cookie 或代理认证字段。

调用 `Runtime::CreateConnectionAuthentication(spec, secret)`，把成功取得的不透明句柄放入 **该连接** 的 `authentication` 字段（WMS、WMTS、XYZ 或 ArcGIS），再按正常流程加载。此调用不联网、不保存；不同连接分别创建，撤销一个不更改另一个。已设置授权的角色遇到未授权目标时明确失败，不会剥掉凭据再伪报成功；未授权给独立资源角色时该操作仍可单独匿名。例如已认证的 ArcGIS 动态导出不意味着公开图片 URL 应带同一令牌。HTTP 兼容由授权范围的 `allowHttpCredentials` 单独决定，不由普通 HTTP 地图开关决定。

用 `Revoke()` 撤销本连接；旧身份不再读取，迟到请求不能发布为当前结果。宿主自己已取得的快照不是可远程抹除的内存；可用 `LayerSource::HasRevokedAuthentication()` 丢弃自己的旧显示。核心没有公开密钥读取接口，也不替宿主存盘。Windows 官方面板使用应用自己的 DPAPI 可选保存。Basic 和查询密钥另有下列入口；这些不代表 ArcGIS Token 发行或 OAuth 登录。

### Basic 与 API Key 查询参数

Basic 使用 `ResourceAuthMethod::Basic`，通过 `Runtime::CreateBasicConnectionAuthentication(spec, username, password)` 分别传入 UTF-8 用户名和密码，不能将密码拼入服务 URL。可用 `basicRealm` 限定 challenge 的精确 realm；为空时只接受首次唯一可辨的 realm 并绑定，不把相同域名当作同一认证域。仅声明同一作用范围还不够：每个逻辑资源先等待实际 401，不能把 407 或 Digest 当成 Basic。没有声明 charset 时，`basicDefaultCharset` 默认为 Utf8、可显式设 Latin1；已声明 UTF-8 优先，无法表示时不以问号替换或尝试其他组合。独立 SDK 输入应为 NFC；Windows 在声明 UTF-8 的挑战下还会做 NFC 规范化。

查询密钥使用 `ResourceAuthMethod::ApiKeyQuery` 及 `queryName`，配合 `CreateConnectionAuthentication(spec, secret)`。支持 key、api_key、api-key、apikey、tk、access_key、subscription-key，按给出的实际拼写生成请求；配额与撤销和头部方法相同。密钥作为一个单独的值编码，不能用它覆盖 SERVICE、REQUEST、LAYERS 等协议控制字段。查询密钥必然出现在最终资源服务器所见的请求目标中，经过 TLS 终止的代理或服务端日志仍可能看见；产品不承诺第三方服务不记录它。

### ArcGIS 用户 OAuth：SDK 自带回环监听

部署者填写 `ArcGisOAuthRegistration` 的 issuer、授权和换码端点、公开 client ID、回环主机/路径/端口以及资源根与操作范围。固定登记端口不能使用时明确失败；只有登记允许临时端口时才设 `allowEphemeralPort=true` 和端口 0。`MapSession::BeginArcGisOAuth()` 成功表示本机已监听，**不表示已登录**。

保留返回的 `ArcGisOAuthLogin`，将 `GetAuthorizationUrl()` 交给宿主的系统浏览器。无 Qt 核心不打开浏览器，不接收用户密码或浏览器 Cookie。通过 `GetTask()->GetOutcome()` 等待终态：只在成功后用 `GetAuthentication()` 取得身份，赋给实际连接再发现、出图或点查。任务取消、释放登录对象、关闭会话或超过浏览器时限，都不能通过迟到回调产生可用身份。授权 URL 内的临时 state、回调、表单及原始令牌不应写入日志。桌面接入、自动刷新与实测边界以[项目状态](STATUS.md)为准。

已经打开的图层可以继续使用原先的 `ConnectionAuthentication`。宿主在需要时调用 `MapSession::RefreshArcGisOAuth(identity)`；成功受理不代表成功续期，仍须核验任务终态及 `GetAuthentication()`。同一会话对同一身份的在途续期共享任务，只向登记的换码端点发送一次；成功时在**同一句柄**更新到期信息，地图来源及实例 ID 不变。`HasOAuthRefreshGrant()` 只表示当前有可用的刷新材料，不保证发行方接受。原授权从未给出刷新令牌、已撤销、被拒或发送后回复未知时，不会凭空取得新授权；过期后重新调用浏览器登录。核心不读写持久存储。

### ArcGIS 资源令牌、签发和联邦交换

手工令牌走 `Runtime::ImportArcGisToken(info, scopes, token)`：明确 `resourceRoot`、`ArcGisTokenPlacement`（Authorization、X-Esri-Authorization 或 token 查询参数）和已知到期/绑定。导入的资料不会冒充真正由 Portal 签发的交换凭据。若令牌已知仅限 HTTPS，即使某资源范围允许明文也不向 HTTP 发送它。授权同时匹配资源服务器、路径/角色，公开的导出图像地址不自动获得 token。

要签发，给 `ArcGisTokenRequest` 填精确的 `issuerUrl`、Server 或 Portal 种类、资源根、操作范围及客户端绑定；调用 `MapSession::AcquireArcGisToken(request, username, password)`，等待任务终态，再取 `TaskOutcome::GetAuthentication()`。以 `GetArcGisTokenInfo()` 看非秘密属性：签发方用 UTC epoch 毫秒表达有效期，申请时长单位为分钟，不能混用。HTTP 成功但业务 JSON 拒绝、错误类型、缺失/已过期的 expires 均不会返回可用身份。所有签发/交换都是一次 POST，不从服务目录自动找站点提交密码，且不跟随 3xx、不因 503 重放请求。

联邦服务先用 Portal 签发身份，再调用 `ExchangeArcGisToken(exchange, portal)`；`exchange.portalIssuerUrl` 必须匹配原签发端点，`serverUrl` 是登记服务器的 URL，**不是**接收 Portal 凭据的目标。兑换的 server-token 可用于相应资源，不能再充作 Portal 票据。撤销父身份会停用派生身份，单独导入的身份不受影响。将成功句柄放入 `ArcGisConnectionSpec::authentication` 后正常发现服务、创建图层、刷新与点查，整个过程不需读取令牌原文。该流程不是浏览器 OAuth 授权码流程。

## ArcGIS ImageServer 压缩质量

ImageServer 动态 `exportImage` 才接受 `ArcGisLayerSelection::compressionQuality`：-1 表示省略，0–100 表示显式值。JPEG/JPGPNG 可用；TIFF 必须还明确指定 `tiffCompression=ArcGisTiffCompression::Jpeg`，可用 `CanUseCompressionQuality(format, compression)` 检查。TIFF 的服务默认、不压缩、LZ77 各自不接 JPEG 质量；不往缓存瓦片、MapServer、图像 href 或 Identify 添加这些参数。JPGPNG 回透明 PNG 属正常，并不证明所见像元用了 JPEG 压缩。

## 服务端制图 DPI

- WMS：`WmsConnectionSpec::defaultGeoServerDpi` 缺省 0，不注入厂商参数。已明确是 GeoServer 的服务可设正整数；`WmsLayerSelection::geoServerDpi` 的 -1 继承、0 停用、正值覆盖。已绑定来源返回实际非负值。正常 GetMap 与基于该原片的 GetFeatureInfo 使用同一份 `FORMAT_OPTIONS=dpi:<值>`。固定操作 URL 里的同值不重复；有冲突则明确失败，不替用户覆盖或任意拼接其他厂商子键。
- ArcGIS：`ArcGisConnectionSpec::defaultMapDpi` 缺省 96。`ArcGisLayerSelection::mapDpi` 在未绑定的输入上 0 表示继承、正值覆盖；在已绑定 MapServer 来源上是实际值。动态 MapServer 导出带 `dpi`，其点查的 `imageDisplay` 是原图宽、高、实际 DPI。ImageServer 不使用 MapServer 的制图 DPI；缓存 tile 地址不因此改变。保存连接属于官方 GUI 或自定义宿主的责任，核心不写连接配置文件。
- 两个 DPI 相异的同名图层可同时存在。换屏或改变 `ViewSpec::displayPixelRatio` 不把这两个服务参数自动乘以屏幕倍率，也不改变已选服务的矩阵级别。

## WMS 时间、高程与自定义单值

`WmsLayerSelection::dimensions` 只填写显式选择的 **声明名 → 请求单值**；例如 `time`、`Elevation`、`Scenario`，不写 `DIM_` 前缀。省略某一维度表示使用该层可验证的声明默认值；没有可用默认且未选值时，创建来源失败，不向服务器猜取第一项。保留原格式、单位和自定义参数拼写。1.1.1 的 Dimension/Extent 与 1.3.0 的 Dimension 分别读取，GetMap、刷新及 GetFeatureInfo 都沿同一实例复用相同选择。新字段位于原聚合尾部；更新静态 SDK 后，调用者需重编译，不能混用旧头文件与新静态库。

`WmsDimension::AcceptsSingleValue()` 可在构建 UI 时校验枚举、十进制及固定日/时/分/秒步长的 UTC 时刻。没有展开区间、动画、月份步长或通用日期编辑器。服务声明 nearest 时可发送合法的数值/时刻让服务选择，不在客户端舍入；`current` 也不替换成本机日期。选中服务声明的默认值与用户显式填写同一个值是两种意图，在 `GetWmsSelection()->dimensions` 中仍可分辨。

`LayerProcessingSnapshot::requests[i].wmsReportedDimensions` 是**该成功原片**收到并能解释的服务报告：只保留已声明维度且单位匹配的 OGC 默认/最近值提示。未返回、矛盾或不完整时不推断，不把一片的报告推广到全图。图层详情将请求值与服务报告分开展示；同一请求参数也不保证动态服务最晚一代的数据内容不变。

## WMS 地图点选

公开入口为 [IdentifySpec 与 IdentifySnapshot](../include/mapweaver/Identify.h)、`MapSession::Identify` 和 `TaskOutcome::GetIdentify`。对本会话当前帧传入**物理像素**列/行，左上是 (0,0)。不要提交控件逻辑坐标、地图坐标、底图瓦片行列或自行拼装的查询 URL。下面以已经取得的当前帧、已加入的来源实例和有效点击为输入；任务仍异步完成：

```cpp
mapweaver::IdentifySpec identify;
identify.frame = currentFrame;
identify.mode = mapweaver::IdentifyMode::CurrentLayer;
identify.instanceId = layerSource->GetInstanceId();
identify.column = pixelColumn;
identify.row = pixelRow;
const auto started = session->Identify(identify);
```

准入成功仅表示开始。沿用正常通知/非阻塞查询，通过任务的 `GetOutcome()` 取得终态后先检查 `GetCompletionStatus()`，再取 `GetIdentify()`。有逐层诊断时，即使整体失败或部分成功也可读此快照；无有效结果（如取消或过期）不造空列表。层顺序是**自顶向下**：

- `CurrentLayer` 要求指定当前帧中的可见实例；`FirstHit` 遇结构化记录或正常文本即停，已识别的空集合继续。非结构化文本不证明记录数。
- `AllLayers` 和 `LayerSelection` 返回各可查询实例；后者供宿主先查后选，选择仅在这份快照上进行。按场景图层顺序、实例身份及逐层状态处理，不按服务名合并。新点选取代前一个，不改变地图代；刷新、导航换代或关闭后旧结果不具备当前发布资格。
- `IdentifyLayerResult` 分开表达记录、已识别的正常空集合、未解释文本及错误。记录中的空串、空值、缺失字段、数值文本、嵌套 JSON 各有不同含义；HTML 只能作为原文展示，不能交给富文本解释器。快照可在会话关闭后继续只读。
- WMS 1.1.1/1.3.0 的点选使用 KVP GET 和已显示的原图上下文。匿名可用；设置连接身份时，以该连接对实际 GetFeatureInfo 目标的 `ServiceRequestRole::Identify` 授权为准，不能用出图授权代替。默认从服务实际声明中依次选 GeoJSON/JSON、简单 GML/XML、纯文本、HTML；`infoFormat` 可指定完整声明。按 UTF-8（可带 BOM）和明确的 ASCII 检查，不推断未知编码。默认单次点选总期限为 30 秒，不自动换格式重试、不保存属性到连接配置。

## 轴、像素与所有权

- `CrsSnapshot`保留原定义方言、轴/单位和参考证据；`DisplayAxisMapping`显式映射显示X/Y。缺省映射未决时明确失败，不强改极区/斜轴为东/北。
- `PixelGrid`的六参数仿射定位像素**外边界**；像素中心是列/行加半像素。协议BBOX轴序不改变图像列行。无法由BBOX与整数尺寸精确重建时拒绝，不能放松核心判据。
- RGBA8是非预乘编码sRGB，Float32是线性光sRGB预乘；白底来自同一线性结果，不在GUI里对8位透明结果临时混白。读取实际`rowStride`/`numBytes`，不得假设图像紧密排列或把字节RGBA当平台ARGB整数。
- `PixelBufferView`只是借用视图，须保持其`FrameSnapshot`拥有者；浅复制GUI图像也必须延续拥有期。不得写入只读像素，旧帧预览不改变原网格/身份。
- 未请求的输出返回明确状态。正常全透明不等于缺数据，逐源成功和整帧完整性不能从alpha推断。

## 坐标操作策略

`RuntimeOptions::coordinateOperationPolicy`创建后固定。`CoordinateOperationPolicy::Strict`保持旧SDK默认：不使用ballpark，首选不可用时明确失败。`BestAvailable`优先选择当前可执行的有定义操作，再考虑已知参考之间由PROJ提供的近似；不补高度/历元、不猜独立未知局部参考、不下载或搜索额外格网。正式桌面main显式选BestAvailable，嵌入MainWindow不覆盖宿主Runtime。

```cpp
mapweaver::RuntimeOptions options;
options.coordinateOperationPolicy = mapweaver::CoordinateOperationPolicy::BestAvailable;
```

策略同时用于实际影像Warp、`ResolveLayerBounds()`和`ResolveViewBounds()`，刷新不变。源请求CRS与`ViewSpec::crs`分别保留，不能用改标签代替重投影；未知参考、必要输入不足、真实几何/采样/资源或取消失败仍准确报告。BestAvailable是浏览可用性策略，不是测绘精度保证，也不把变换元数据精度与图像采样误差混为一谈。

`CoordinateOperationDescription`由独立公开头提供，旧`LayerProcessingSnapshot.h`仍包含它。原来源/目标、映射、身份、数据库和精度字段保持，新增`isBallpark`与`usedFallback`说明实际选择；`hasAccuracy == false`时数值字段无效，不能解读为0米。帧的`LayerProcessingSnapshot::operation`、每源`LayerBoundsResult::operation`及`ViewBoundsSnapshot::GetOperation()`均提供实际操作描述，快照在关闭后可保留。返回范围不等于地图已完成，来源失败/Partial与坐标质量独立判断。

## 重投影、实际处理与辅助范围

`SceneLayer::samplingPolicy`缺省为`Automatic`，局部缩小时采用完整目标像元面积加权，其他像素采用双线性；`NearestNeighbor`为显式半开最近邻覆盖。处理在线性预乘域进行，源外/无效邻点不重新归一。保持来源CRS不变、只替换`SceneSpec::view`的目标CRS/网格即可触发客户端重投影；来源和目标仍须由同一Runtime解析。

`FrameLayerResult::processing`为可关闭后保留的只读`LayerProcessingSnapshot`。它记录请求策略、实际Direct/Warp、实际最近邻/双线性/目标面积像素数量、原CRS引用与显示轴、操作身份摘要、后端已知/未知精度、数据库逻辑摘要，以及每个实际请求的完整源网格、编码尺寸与状态。不包含URL、本机路径或原生指针。`hasCoverage`为false表示覆盖尚未建立，不能把默认枚举值读成正常无覆盖；有效的`coverageKind`与颜色alpha、任务成功和帧完整性分开。

WMS最大尺寸或固定尺寸需要多请求时，实际分片按唯一源像素归属拼接，失败片保留独立无效mask；不会借旧帧或把alpha当有效性。多请求时旧`encodedWidth/Height`为0，以请求列表为准；`acquired`只有全部必要获取/解释成功才为true。有效新片与独立失败可产生Partial，`numContributingLayers`计合法本代覆盖（全透明也计），`numSucceededLayers`只计完整成功实例。`noSubsets`使用服务声明全幅与实际固定编码尺寸，处理快照不伪装为原自选分辨率。共同预算、取消或原总期限失败仍整体停止。

`MapSession::ResolveLayerBounds(const LayerBoundsSpec&)`是不发GetMap、不换地图代的独立辅助任务。输入显式列出全部来源、目标CRS和显示映射，结果从`TaskOutcome::GetBounds()`或`TaskHandle::GetBounds()`读取。`BoundsSnapshot`保留原输入顺序、每源连续范围片、联合规范包络及数据库逻辑摘要；任一来源范围缺失或无法解释就失败，不偷偷遗漏隐藏图层。GUI应另核对来源/目标修订，晚结果不能改写新导航。它使用同一PROJ操作加密边界，不是通用公开点转换服务或严格数学区域证书。

普通PROJ/SQLite及数值积分不是完整内部申请隔离、CRT状态隔离或严格全区域误差证明；高曲率/复杂路径达到工作或精度限额会准确失败。实际构建、受控影像、GUI和平台边界由[项目状态](STATUS.md)维护，不把有限用例外推为所有CRS、格网或全平台通过。

## 坐标目录、详情和当前视野转换

`MapSession::ListCrs(CrsCatalogQuery)`、`InspectCrs(CrsDefinition)`和`ResolveViewBounds(ViewBoundsSpec)`均为异步只读工作，沿用任务取消、期限、预算和关闭合同，不更换地图代，不发GetMap，不搜索其他GIS或用户资源。

- `ListCrs`从同一已核验的固定PROJ数据库枚举轻量水平候选。可按authority筛选及包含已弃用项；不为每条记录预先生成WKT。目录含其他天体时保留其说明，目录记录数不是可用于当前场景的支持计数。
- `TaskOutcome::GetCrsCatalog()`取得可保留的`CrsCatalogSnapshot`；每条包含真实名称、来源、代码、类别、天体和声明地理适用域。西经度大于东经度表示跨反经线；`hasBounds=false`不能被当作全球。
- `GetCrsMetadata()`取得完整WKT、基准、椭球、投影方法和原轴／原单位。**详情可读不等于可应用**：必须单独检查`GetResolvedCrs()`和实际显示映射；CRS解析不补必要高度/历元或猜未知参考；实际转换按Runtime策略单独准入，缺少首选格网可否选择替代也由该策略决定。
- `GetViewBounds()`与既有`GetBounds()`是不同结果类别，错误getter返回`WrongResultKind`。前者转换调用者明确提供的完整`sourceView`，后者联合来源图层声明范围；不能互相重解释。
- 视野边界使用原有PROJ加密边界路径，显式转换显示映射／原轴及原单位。`GetPieces()`保留反经线连续片，`GetExtent()`是规范保守包络，可能比最短跨缝窗口大；旋转视野先取显示平面包络。不宣称全区域数学证明，也不修改来源请求。
- 所有结果引用借用相应快照，快照可跨线程只读、关闭后保留，持续计量至最后释放。不同Runtime的实际CRS不能混用；相同WKT不会自动合并未知工程参考的身份。

```cpp
#include <mapweaver/CrsCatalog.h>
#include <mapweaver/CrsMetadataSnapshot.h>
#include <mapweaver/ViewBoundsSnapshot.h>

mapweaver::CrsCatalogQuery query;
query.authority = "EPSG";
const auto directoryTask = session->ListCrs(query);
const auto detailsTask = session->InspectCrs({mapweaver::CrsDialect::Authority, "EPSG:3857"});
// 按同一通知/查询合同等待各任务终态，再分别读取类型化结果并检查实际完成状态。
mapweaver::ViewBoundsSpec bounds;
bounds.sourceView = currentView; // 已有真实视野，不把旧范围数值贴到另一CRS。
bounds.targetCrs = targetCrs;     // 同Runtime的真实解释快照。
const auto displayMapping = targetCrs->GetDefaultDisplayMapping();
if (displayMapping.IsSuccess())
{
    bounds.targetDisplayMapping = *displayMapping.GetValue();
    const auto boundsTask = session->ResolveViewBounds(bounds);
    // 检查同步接纳，再查询GetViewBounds；拒绝/后台失败均不修改旧视野。
}
```

GUI的命名自定义库属于应用配置，不进入CoreSdk，也不改写`proj.db`；SDK调用者自行管理命名、保存与原快照身份。安装后C++14消费者覆盖这三类公开工作及关闭后保留，证据平台范围仍以当前状态为准。

## 通知与关闭接入

非GUI宿主可低频轮询任务终态，正常示例采用该方式；任务期限由Runtime控制，关闭仍等待真实屏障。GUI宿主实现`INotificationContext::TryPost()`，只把票据投递到自己明确拥有的队列，不能内联执行handler；队列进入时调用`NotificationTicket::Execute()`，核心重新检查访问资格。保持队列/dispatcher及清理责任直到相关关闭屏障满足，不用裸指针空检查代替跨线程寿命保证。

同会话通知串行；工作完成不依赖GUI正在泵事件。拒绝/丢弃/失活绑定不改既有工作终态，任务结果仍可查询。不要在关闭时嵌套泵事件或强杀后台线程，也不要因取消返回成功就声称进程静止。公开头文件对具体线程、借用和错误语义拥有优先说明。

## 能力与交付限制

四类协议的具体入口、格式、认证与窗口证据见本指南对应小节和[项目状态](STATUS.md)。WMS 保留实际声明的 `image/png; mode=…`、`image/png8` 等原文；GeoServer 混合 JPEG/PNG 和 JPEG/PNG8 只允许 PNG/JPEG 正文，点选沿用出图所选格式而非最近下载的编码。WMTS 与其他协议不会因 WMS 厂商别名放宽校验。

没有通用离线下载、矢量编辑或任意 IdP/图像编解码认证；Windows Release 验证不外推到 Linux。

初始HTTP入口由明确`allowHttp`控制；能力操作地址与普通匿名HTTP/HTTPS跳转默认兼容互转，不静默改写协议。固定CA正常验证链/主机名/有效期，无系统信任搜索和自动吊销/补链。错误诊断有界，不应记录用户URL、原始响应或秘密。

本地验证应分别保存编译标准/实际链接、资源身份、物理请求、独立像素预期、通知/预算/关闭和真实窗口证据。SDK示例成功不替代原生GUI输入、跨屏色彩/字体/DPI或未执行平台验收。
