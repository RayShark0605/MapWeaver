# C++核心接入

## 获取与语言边界

使用安装组件`CoreSdk`。核心自有代码、公开头文件和调用者保持C++14、无Qt；内部PROJ使用更高标准不向调用者传播。导出目标为`MapWeaver::Core`，具名导入PROJ/SQLite、私有curl/OpenSSL/zlib、Expat、libpng、线程与必要系统库。静态库不承诺任意版本稳定ABI或运行中热卸载。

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

已实现切片为匿名WMS1.1.1/1.3.0 KVP GET、受控通用二维定义（含保留完整底座参考的二维派生投影）、无损直通以及已接入场景的最近邻及Automatic重投影、静态PNG（8位RGB/RGBA、1/2/4/8位调色板/灰度、8位灰度加alpha及tRNS）及可解释sRGB。`SceneLayer`末尾的`samplingPolicy`默认`Automatic`，旧两字段聚合初始化保持有效；调用者可显式选择`SamplingPolicy::NearestNeighbor`。Automatic按目标局部缩小使用目标面积数值积分，否则使用双线性；实际算法可局部混用，不能把策略名当实际单一算法。实际Direct/Warp、自动采样、处理/范围信息与正式GUI完成范围以[项目状态](STATUS.md)为准，不将有限受测组合当完整B。WMS声明的`image/png; mode=...`可选并原文请求，不擅自替换为未声明的纯`image/png`；这不表示16位或未知颜色配置已支持。JPEG等其他图像格式后端、WMTS/XYZ/ArcGIS REST图像后端、点选、认证及业务缓存仍未实现，四类服务、七类格式和双平台目标保留。

初始HTTP入口由明确`allowHttp`控制；能力操作地址与普通匿名HTTP/HTTPS跳转默认兼容互转，不静默改写协议。固定CA正常验证链/主机名/有效期，无系统信任搜索和自动吊销/补链。错误诊断有界，不应记录用户URL、原始响应或秘密。

本地验证应分别保存编译标准/实际链接、资源身份、物理请求、独立像素预期、通知/预算/关闭和真实窗口证据。SDK示例成功不替代原生GUI输入、跨屏色彩/字体/DPI或未执行平台验收。
