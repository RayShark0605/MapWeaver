# C++核心接入

## 获取与语言边界

使用安装组件`CoreSdk`。核心自有代码、公开头文件和调用者保持C++14、无Qt；内部PROJ使用更高标准不向调用者传播。导出目标为`MapWeaver::Core`，具名导入PROJ/SQLite、私有curl/OpenSSL/zlib、Expat、libpng、线程与必要系统库。静态库不承诺任意版本稳定ABI或运行中热卸载。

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

1. `Runtime::Create(options)`使用显式绝对UTF-8资源目录，创建后通过`CreateMapSession()`取得空会话。创建不意味着已经完成所有后端资源校验或网络工作。
2. `DiscoverWms(connection)`返回逻辑任务；轮询或通知后查询`GetOutcome()`，再读取`GetWmsSource()`。检查任务/结果类型及状态，不能把同步受理当作完成。
3. 保留`WmsSourceSnapshot`，使用真实`layerId`、缺省/命名样式、Format及请求CRS组成`WmsLayerSelection`。不可用候选仍可查看；`CreateLayerSource()`是最终来源准入，同组合每次成功创建独立实例。
4. `SceneSpec`由地图目标`ViewSpec`、底到顶的`SceneLayer`及输出选择组成。目标CRS与各来源请求CRS独立；A只接收可证明直通的网格，不重采样、不自动改来源。`ApplyScene()`同步拒绝时不换代、不修改旧场景。
5. 任务成功/部分成功后取得只读`FrameSnapshot`。`Partial`保留合法新内容和逐源失败；`Empty`表示没有可见图层，不等于正常透明图；失败不会用旧图补新代缺口。
6. `Refresh()`重新获取最后已接收场景，旧读取不能满足新刷新。`Cancel()`撤销相应工作资格，但终态、通知与GUI呈现是不同状态，宿主仍须核对会话/任务/代和自己的显示修订。
7. 显式`Close()`先停止新访问并异步收束；只有`CloseHandle`对应屏障才能证明用户访问关闭或资源静止。保留帧/CRS/来源可在关闭后继续只读，最后引用仍归原预算，不能把门面关闭写成所有对象已释放。

## 轴、像素与所有权

- `CrsSnapshot`保留原定义方言、轴/单位和参考证据；`DisplayAxisMapping`显式映射显示X/Y。缺省映射未决时明确失败，不强改极区/斜轴为东/北。
- `PixelGrid`的六参数仿射定位像素**外边界**；像素中心是列/行加半像素。协议BBOX轴序不改变图像列行。无法由BBOX与整数尺寸精确重建时拒绝，不能放松核心判据。
- RGBA8是非预乘编码sRGB，Float32是线性光sRGB预乘；白底来自同一线性结果，不在GUI里对8位透明结果临时混白。读取实际`rowStride`/`numBytes`，不得假设图像紧密排列或把字节RGBA当平台ARGB整数。
- `PixelBufferView`只是借用视图，须保持其`FrameSnapshot`拥有者；浅复制GUI图像也必须延续拥有期。不得写入只读像素，旧帧预览不改变原网格/身份。
- 未请求的输出返回明确状态。正常全透明不等于缺数据，逐源成功和整帧完整性不能从alpha推断。

## 通知与关闭接入

非GUI宿主可低频轮询任务终态，正常示例采用该方式；任务期限由Runtime控制，关闭仍等待真实屏障。GUI宿主实现`INotificationContext::TryPost()`，只把票据投递到自己明确拥有的队列，不能内联执行handler；队列进入时调用`NotificationTicket::Execute()`，核心重新检查访问资格。保持队列/dispatcher及清理责任直到相关关闭屏障满足，不用裸指针空检查代替跨线程寿命保证。

同会话通知串行；工作完成不依赖GUI正在泵事件。拒绝/丢弃/失活绑定不改既有工作终态，任务结果仍可查询。不要在关闭时嵌套泵事件或强杀后台线程，也不要因取消返回成功就声称进程静止。公开头文件对具体线程、借用和错误语义拥有优先说明。

## 能力与交付限制

已实现切片为匿名WMS1.1.1/1.3.0 KVP GET、受控通用二维定义与直通几何、静态8位RGB/RGBA PNG及可解释sRGB；未实现客户端warp、其他图像格式后端、WMTS/XYZ/ArcGIS REST图像后端、点选、认证及业务缓存。四类服务、七类格式、重投影和双平台仍是后续产品门槛。

初始HTTP入口由明确`allowHttp`控制；能力操作地址与普通匿名HTTP/HTTPS跳转默认兼容互转，不静默改写协议。固定CA正常验证链/主机名/有效期，无系统信任搜索和自动吊销/补链。错误诊断有界，不应记录用户URL、原始响应或秘密。

本地验证应分别保存编译标准/实际链接、资源身份、物理请求、独立像素预期、通知/预算/关闭和真实窗口证据。SDK示例成功不替代原生GUI输入、跨屏色彩/字体/DPI或未执行平台验收。
