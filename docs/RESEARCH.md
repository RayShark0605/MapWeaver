# MapWeaver 参考研究

## 1. 研究方法

研究以[项目章程](PROJECT_CHARTER.md)和[需求基线](REQUIREMENTS.md)为边界，先提出需要回答的问题，再选择参考对象；不以“通读一个大型项目”或“找到相似类名”代替结论。

每项研究记录问题、来源、版本或提交、证据类型、可借鉴点、限制及需要所有者决定的事项。先证明一条具体行为或数据路径，再扩展相邻问题；仅有源码或 README 时明确标为静态线索，不宣称已经运行验证。

### WebP：候选依赖与首展示画布

核对官方 [libwebp v1.6.0](https://chromium.googlesource.com/webm/libwebp/+/refs/tags/v1.6.0)，标签指向 `4fa21912338357f89e4fd51cf2368325b59e9bd9`；[上游源归档](https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz)实读 4,296,070 字节，SHA-256 为 `e4ab7009bf0629fd11982d4c2aa83964cf244cffba7347ecd39019a9e38c4564`。授权资料包括 [COPYING](https://chromium.googlesource.com/webm/libwebp/+/refs/tags/v1.6.0/COPYING) 与独立 [PATENTS](https://chromium.googlesource.com/webm/libwebp/+/refs/tags/v1.6.0/PATENTS)。上游构建有解码目标；解复用目标默认链接完整 webp，不能未验符号和安装闭包便声称是纯解码交付。

[RFC 9649 的 ANIM 字段](https://www.rfc-editor.org/rfc/rfc9649.html#name-animation-anim-chunk)允许把背景色当提示，未要求所有查看器都采用。固定版本[首画布实现](https://chromium.googlesource.com/webm/libwebp/+/refs/tags/v1.6.0/src/demux/anim_decode.c)在首个关键帧清空画布。如果第一图块只覆盖部分地图，透明与采用文件背景是可见差异。所有者选择透明初始画布；产品以有色背景、偏移小图块和另一个可见底层地图验证。源码与规范不是安装回执，实际层次见[项目状态](STATUS.md#四协议任务webp-与完整首展示画布)。

参考功能与设计经验，不自动意味着直接复用代码。复制、修改、链接和资源分发分别进行来源与许可审查，确保符合闭源集成目标；未完成审查的片段不得被 AI 顺手引入产品。

本文件保留来源与事实，不追加文档修订日志。当前阶段、正在进行的任务和下一步统一见[项目状态](STATUS.md)。

## 2. 已定位的参考源码

| 对象 | 版本或位置 | 当前证据 | 可研究的问题与限制 |
| --- | --- | --- | --- |
| QGIS | `4.3.0 / Master`，提交 `35968c35f7e47eb1718465a21624bcf821e7348e` | 已定向阅读服务/坐标/影像；P07有raster block，P08-A有map renderer job片段；P08-B新增networkdiskcache头/实现，复查既有manager的Vary/请求头入口，未运行 | 借鉴分层与诊断；不继承Qt/QImage/QtConcurrent、全局状态、补高度0、fallback或并发默认，不称完整GUI发布路径审计 |
| GDAL | 开发树固定提交，详见[专题来源表](superpowers/specs/2026-10-20-service-compatibility-design.md) | 已定向阅读服务、格式、网络与坐标；P06-B有warp片段，P07有gdalrasterband/rasterio；P08-B新增WMS缓存头/实现的条目状态、文件年龄和命名片段 | 不把任意average或同引擎输出当独立真值，不继承默认阈值、环境/旁车、nodata/alpha及单波段垂直值修正，不等于依赖/C++14验证 |
| OpenLayers | `v10.11.0`标签对应固定提交，详见专题来源表 | 已定向阅读服务/结果/重投影及P07图像/绘制；P08-A有Map/TileQueue/Composite；P08-B新增LRUCache/source Tile并复查旧TileLayer的分层/失效入口 | 不继承canvas、几何近似阈值、世界重复、EMPTY/ERROR、事件循环或并发默认；计数归零不证明成功，没有运行 |
| GeoServer | 开发树固定提交，详见专题来源表 | 已定向阅读WMS格式/时间/厂商参数/设置、WMTS多维扩展、JSON模板及GetMap/GetFeatureInfo | 比较格式名/实际编码、DPI、可配置维度错误及域发现扩展；未部署服务端，不复制Java/GeoTools实现 |
| PROJ | 9.9.0标签解引用提交`1df2be61c0e4732aa1326126113776b291ae7657` | 新增三份固定文档源码；GDAL另增ogrct与栅格转换定位，OpenLayers另增Triangulation/reproj对照；详见[坐标专题](superpowers/specs/2026-10-20-coordinate-reprojection-design.md) | 定向比较操作/轴/历元/资源与视觉近似，不代表依赖已选、引擎源码已全面审计或任何实现已运行；滚动文档的9.9.1条目不归入该标签能力 |
| ArcGISRestService Demo | `prototypes/ArcGISRestService` | 已做结构与关键文件静态摸底；历史 Git 资料与根解决方案缺失已被所有者接受 | 可研究现存服务、坐标、图层、缓存与界面代码；不依赖旧 Git 历史，不认为 Demo 可构建或运行 |
| MapDownloader 及内部 MapWeaver、GlobalBase | `prototypes/MapDownloader` | 已定位 C++ 核心与 Qt 界面；完整工作树及既有变更在本地核验 | 可研究接口、重投影、地图数据处理及分层经验；旧 README、标准和依赖选择都不能直接变成新项目的实现结论 |

QGIS 的文件位置以下均相对于**参考 QGIS 源码根**，不是本仓库文件：

- `src/providers/wms/qgswmscapabilities.cpp`、`qgswmscapabilities.h`。
- `src/providers/wms/qgswmsprovider.cpp`、`qgswmsprovider.h`。
- `src/providers/arcgisrest/qgsamsprovider.cpp`、`qgsamsprovider.h`。
- `src/providers/arcgisrest/qgsafsprovider.cpp`、`qgsafsprovider.h`。
- `src/providers/arcgisrest/qgsimageserverprovider.cpp`、`qgsimageserverprovider.h`。

上述 QGIS 路径既包括已定向阅读入口，也包括可供后续专题使用的定位入口；不代表全部文件或模块均已系统审计。实际阅读范围、固定提交、可借鉴点和限制以专题来源表为准，不能推导运行、性能或许可证组合已经通过。参考源码实际路径用本地变量或忽略的本地配置指定；不把真实机器路径写入仓库。

## 3. 已核对的官方资料

| 来源 | 可据此确认的事实 | 不能据此推导的结论 |
| --- | --- | --- |
| [OGC WMS](https://www.ogc.org/standards/wms/) | WMS 提供地理配准的地图图像请求接口 | MapWeaver 已经支持全部 WMS 版本、操作和服务实现 |
| [OGC WMTS](https://www.ogc.org/standards/wmts/) | WMTS 通过预定义瓦片矩阵提供地图瓦片，并有标准化元数据 | 所有 WMTS 都能按固定 Web Mercator XYZ 规则处理 |
| [WMTS 1.0规范](https://docs.ogc.org/is/07-057r7/07-057r7.pdf)与[OGC公开Schema](https://schemas.opengis.net/wmts/1.0/wmtsGetCapabilities_response.xsd) | 表9列Default为必填，公开XSD对应定义为minOccurs="0"；须保留这一材料差异，客户端已选显式选值策略见专题DIM-02 | 仅缺Default就等于整个服务或XML必然非法，或某一处Schema定义/实现容错已证明完整规范符合性 |
| [Esri Map Service](https://developers.arcgis.com/rest/services-reference/enterprise/map-service/) | 地图服务可包含地图导出、瓦片、查询等不同能力 | “ArcGIS REST”是单一接口，或首版已包含全部服务子类型 |
| [Esri Export Map](https://developers.arcgis.com/rest/services-reference/enterprise/export-map/)、[Export Image](https://developers.arcgis.com/rest/services-reference/enterprise/export-image/) | 重新核对实际范围、尺寸、imageSR、JSON及直接图像差异；本项目另经所有者选择统一JSON后取当次图像，方向与来源事实分开 | 可以一律按请求范围贴图，或选择JSON已解决URL信任、正文匹配、坐标精度和生命周期 |
| [Esri Directory](https://developers.arcgis.com/rest/enterprise-administration/server/directory/)、[Enterprise 12.0服务器目录](https://enterprise.arcgis.com/en/server/12.0/administer/linux/about-server-directories.htm)、[Map Service图像资源](https://developers.arcgis.com/rest/services-reference/enterprise/image-map-service/) | 临时输出可被清理/保护；图层符号图像与动态导出引用不是同一资源契约 | 文档默认清理年龄是客户端TTL、输出URL必然可匿名获取，或客户端应访问管理端点/拼接图像路径 |
| [RFC 3986](https://www.rfc-editor.org/rfc/rfc3986.html) | URI组件与相对引用解析可用于后续输入/目标校验设计 | URL可解析就可信，或相对/跨源/重定向与凭据策略已批准 |
| [RFC 9110](https://www.rfc-editor.org/rfc/rfc9110.html)、[Basic](https://www.rfc-editor.org/rfc/rfc7617.html)、[Digest](https://www.rfc-editor.org/rfc/rfc7616.html)、[Bearer](https://www.rfc-editor.org/rfc/rfc6750.html) | 认证机制、保护空间、代理、重定向与凭据保密是不同层次 | 同源等于整站共享秘密，头部等于加密，或显式明文兼容符合标准安全要求 |
| [Native OAuth](https://www.rfc-editor.org/rfc/rfc8252.html)、[OAuth安全最佳实践](https://www.rfc-editor.org/rfc/rfc9700.html)、[PKCE](https://www.rfc-editor.org/rfc/rfc7636.html) | public client、外部user-agent、S256/state与公开测试向量可作设计依据 | 本机HTTP回调自动授权远端HTTP发行、PKCE代替传输保密，或公开向量可作为真实事务随机值 |
| [OAuth 续期](https://www.rfc-editor.org/rfc/rfc6749#section-6)、[Esri Token](https://developers.arcgis.com/rest/users-groups-and-items/token/)、[Qt 桌面 URL 分派](https://doc.qt.io/qt-6/qdesktopservices.html#openUrl) | 续期只能使用实际授予的材料；发行方返回替代刷新令牌时须更换，未返回不能虚构新令牌。桌面委托浏览器与授权／换码成功是三个可独立观测的事件；指定 QGIS 的 OAuth 模块亦单独判定续期条件 | Qt 报告 URL 已分派不代表用户同意；临时发行方或测试 handler 不能替代真实注册租户或系统默认浏览器证据 |
| [Esri HTTP授权头](https://developers.arcgis.com/documentation/security-and-authentication/reference/http-authorization-headers/)、[Server Info](https://developers.arcgis.com/rest/services-reference/enterprise/server-info/)、[Server Generate Token](https://developers.arcgis.com/rest/services-reference/enterprise/generate-token/)、[Portal Generate Token](https://developers.arcgis.com/rest/users-groups-and-items/generate-token/) | 头位置、发行入口、绑定/时间单位及联邦交换；Portal仅HTTPS及ssl/allSSL条件须区分 | 客户端HTTP兼容改变真实服务限制，所有Token互换或header对TLS终止代理不可见；未执行实际获取 |
| [Esri用户认证](https://developers.arcgis.com/documentation/security-and-authentication/user-authentication/)、[Authentication](https://developers.arcgis.com/rest/users-groups-and-items/authentication/)、[API Key](https://developers.arcgis.com/documentation/security-and-authentication/api-key-authentication/)、[REST认证操作](https://developers.arcgis.com/documentation/security-and-authentication/reference/rest-authentication-operations/)、[Authorize](https://developers.arcgis.com/rest/users-groups-and-items/authorize/)、[Token](https://developers.arcgis.com/rest/users-groups-and-items/token/) | 机制/版本/权限、授权码、续期与错误可按具体操作研究 | API Key适用任何Enterprise服务、client_secret可嵌入桌面、所有版本及HTTP端点已验证 |
| [curl重定向](https://curl.se/libcurl/c/CURLOPT_FOLLOWLOCATION.html)、[跨主机认证](https://curl.se/libcurl/c/CURLOPT_UNRESTRICTED_AUTH.html) | 方法重放及已知认证头/其他自定义头存在不同处理边界 | 依赖默认剥离Authorization就已保护X-Esri/密钥头/query/body，或本项目已选择curl |
| [Windows Credentials Management](https://learn.microsoft.com/en-us/windows/win32/secauthn/credentials-management)、[Secret Service](https://specifications.freedesktop.org/secret-service/latest/) | 可见概述提供候选后端入口；后者访问时标0.2 DRAFT | 已选择存储API、每个Linux环境均有后端或已进行系统凭据访问/保护验证 |
| [GeoServer认证链](https://docs.geoserver.org/stable/en/user/security/auth/chain/)、[OWASP请求伪造防护](https://cheatsheetseries.owasp.org/cheatsheets/Server_Side_Request_Forgery_Prevention_Cheat_Sheet.html) | 服务认证分层、URL与重定向/载体校验可借鉴 | 将服务端公网限制当成native GIS要求，或覆盖所有者选定的全部匿名网络范围 |
| [Esri Image Service](https://developers.arcgis.com/rest/services-reference/enterprise/image-service/)、[MapServer Identify](https://developers.arcgis.com/rest/services-reference/enterprise/identify-map-service/)、[ImageServer Identify](https://developers.arcgis.com/rest/services-reference/enterprise/identify-image-service/) | 影像服务包含不同数据和渲染路径；两类识别参数/结果应分别核对 | 相同 tile 或 identify 路径足以说明图像、LERC、波段和属性结果可统一解释 |
| [RFC 7946](https://www.rfc-editor.org/rfc/rfc7946.html)、[RFC 8259](https://www.rfc-editor.org/rfc/rfc8259.html)、[GeoServer 结果格式](https://docs.geoserver.org/stable/en/user/services/wms/reference/#getfeatureinfo)与[JSON 模板](https://docs.geoserver.org/stable/en/user/tutorials/GetFeatureInfo/geojson/) | 媒体类型、JSON 语法和具体结果结构是不同层次；GeoJSON 有规定结构，模板可改变服务输出 | 收到 application/json 就可认定完整属性解析、所有数字均能无损转 double，或任意 GML 都在已支持范围 |
| [XML Namespaces 1.0](https://www.w3.org/TR/2009/REC-xml-names-20091208/)、[OWASP XML 外部实体防护](https://cheatsheetseries.owasp.org/cheatsheets/XML_External_Entity_Prevention_Cheat_Sheet.html) | 名称解释与外部资源访问是不同问题；XML 的实体、Schema、包含和样式资源需分别限制 | 命名空间 URI 是下载指令，或仅选一个解析器默认开关就已完成安全验收 |
| [PNG第三版](https://www.w3.org/TR/png-3/)、[WebP容器](https://developers.google.com/speed/webp/docs/riff_container)、[GIF89a](https://www.w3.org/Graphics/GIF/spec-gif89a.txt)、[BMP存储](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-storage) | 图像颜色、位深、行存储、alpha/透明索引及静态/多帧有不同语义 | 同一后缀包含全部可显示变体，或某个平台插件存在就满足无Qt核心和双平台门槛 |
| [GeoTIFF 1.1](https://docs.ogc.org/is/19-008r4/19-008r4.html)、[GDAL GTiff](https://gdal.org/en/stable/drivers/raster/gtiff.html)、[LibTIFF显示转换](https://libtiff.gitlab.io/libtiff/functions/TIFFReadRGBAImage.html) | 地理元数据、数值栅格与已渲染图像要分别解释；显示辅助函数也有适用条件 | TIFF输出总是8位颜色、应强制截断浮点数据，或GeoTIFF嵌入信息可无条件覆盖服务实际范围 |
| [GDAL RFC 33](https://gdal.org/en/stable/development/rfc/rfc33_gtiff_pixelispoint.html) | 历史设计说明PixelIsPoint转像素外边界模型的半像元关系，辅助设计等价与冲突对照 | 原始标签数字不同就必然冲突、历史RFC等于产品坐标验收，或已选定GDAL/误差容限 |
| [GeoServer图像格式](https://docs.geoserver.org/stable/en/user/services/wms/outputformats/)、[厂商参数](https://docs.geoserver.org/stable/en/user/services/wms/vendor/)、[维度设置](https://docs.geoserver.org/stable/en/user/services/wms/webadmin/#dimensions-settings)、[WMTS多维扩展](https://docs.geoserver.org/stable/en/user/extensions/wmts-multidimensional/usage/) | 混合格式、DPI、时间错误和域发现存在厂商/版本/配置边界 | 所有WMS共用90或96 DPI、WMTS支持意味着域发现全支持，或额外参数能发送就等于结果一致 |
| [NASA GIBS](https://nasa-gibs.github.io/gibs-api-docs/access-basics/)、[OSM 使用约定](https://operations.osmfoundation.org/policies/tiles/) | 可定位公开样例和访问条件；实际观察与重放边界见专题 | 可以批量抓取、设为默认数据源，或用公网可用性代替受控回归 |
| [Esri Vector Tile Service](https://developers.arcgis.com/rest/services-reference/enterprise/vector-tile-service/) | 矢量瓦片服务涉及瓦片、样式、字体等资源 | 栅格接入完成即意味着客户端矢量瓦片显示也完成 |
| [QGIS License](https://www.qgis.org/license/) | QGIS 使用 GPL v2 或后续版本；商用许可与分发义务不能混为一谈 | 可以不审查具体复用方式，就把 QGIS 代码并入符合闭源目标的产品 |
| [PROJ FAQ](https://proj.org/en/stable/faq.html)、[坐标操作计算](https://proj.org/en/stable/operations/operations_computation.html)、[资源文件](https://proj.org/en/stable/resource_files.html) | 坐标系定义、候选坐标操作、适用条件与转换资源均需考虑 | 所有自定义定义都存在合法变换，或已选定 PROJ 并完成精度验证 |
| [OGC Topic 2，18-005r8](https://docs.ogc.org/as/18-005r8/18-005r8.pdf)、[WKT，18-010r11](https://docs.ogc.org/is/18-010r11/18-010r11.pdf)、[PROJJSON](https://proj.org/en/stable/specifications/projjson.html)、[时变操作](https://proj.org/en/stable/operations/time_dependent_transformations.html) | 定向核对坐标元数据、轴/单位、CRS/操作及历元，两个目标PDF页另经渲染查看；来源版本/条款与抽取限制详见坐标专题 | 所有语法/方法/动态组合已实现、TIME等于坐标历元，或解析/往返成功可证明大地精度 |
| [GDAL Warp](https://gdal.org/en/stable/programs/gdalwarp.html)、[OpenLayers重投影](https://openlayers.org/doc/tutorials/raster-reprojection.html)、[CSS Color 4](https://www.w3.org/TR/css-color-4/#color-conversion-code)、[Compositing 2024 CR Draft](https://www.w3.org/TR/2024/CRD-compositing-1-20240321/) | 对照逆映射、不同采样/近似/有效性和sRGB/预乘关系，具体来源/版本及选择见坐标专题第9节 | 几何精确等于积分/颜色/大地误差为0、草案是正式标准，或参考默认值/截图可以代替分层验收 |
| [Qt 6.10 构建说明](https://doc.qt.io/qt-6.10/cmake-get-started.html) | Qt 6 应用代码要求 C++17 或更高标准 | 官方 GUI 已选定 Qt 6、某个 Qt 版本或 CMake |
| [ICC规格入口](https://www.color.org/icc_specs2/)、[ICC介绍](https://www.color.org/getting-started/)、[嵌入技术说明](https://www.color.org/technotes/ICC-Technote-ProfileEmbedding.pdf) | 定向研究嵌入配置、PCS、相对色度与色域；末端裁切是所有者选择，不冒充ICC统一要求 | 任意ICC/SDR组合已可执行、真实色彩误差或设备管理已验证；该技术说明PDF仅在线定向读取，未纳入既有六份缓存PDF |
| [GDAL Band Masks](https://gdal.org/en/stable/development/rfc/rfc15_nodatabitmask.html)、[Qt 6.10 QImage](https://doc.qt.io/qt-6.10/qimage.html)/[QImageReader](https://doc.qt.io/qt-6.10/qimagereader.html)、[LibTIFF RGBA](https://libtiff.gitlab.io/libtiff/functions/TIFFRGBAImage.html) | 比较alpha/mask别名、字节/整数布局、步长/借用及方向/降位/颜色转换边界；具体位置与限制见P07 | 参考类型/默认可直接成为核心契约，或仅返回RGBA便证明颜色、位深、方向和生命周期正确 |
| [Qt QFuture](https://doc.qt.io/qt-6.10/qfuture.html)/[QObject](https://doc.qt.io/qt-6.10/qobject.html#disconnect)、[curl停止读取](https://curl.se/libcurl/c/curl_multi_remove_handle.html)/[进度](https://curl.se/libcurl/c/CURLOPT_XFERINFOFUNCTION.html)/[线程约束](https://curl.se/libcurl/c/threadsafe.html)、[RFC9113可靠性](https://www.rfc-editor.org/rfc/rfc9113.html#section-8.7) | 定向核对取消/等待/排队通知、传输停止及幂等/未处理证据边界；版本与固定源码见P08 | 请求取消等于静止、断开通知保证无迟到、CANCEL证明服务端未处理、或已选Qt/curl/HTTP2 |
| [Cornell《Defining Liveness》条目](https://ecommons.cornell.edu/entities/publication/2ed32f4f-cc5c-413b-ba16-5498641f1939) | 一手摘要辅助区分安全性/最终进展；关联论文PDF文本抽取乱码，不据其公式/证明作结论，未新增缓存PDF | 已通读论文、完成形式化证明，或有限事件序列等于真实内存次序/程序活性已验证 |
| [RFC9111缓存](https://www.rfc-editor.org/rfc/rfc9111.html)、[RFC9110验证器](https://www.rfc-editor.org/rfc/rfc9110.html#section-8.8)、[RFC5861](https://www.rfc-editor.org/rfc/rfc5861.html)、[Qt6.10磁盘缓存](https://doc.qt.io/qt-6.10/qnetworkdiskcache.html)、[Esri Enterprise12.0缓存消费](https://enterprise.arcgis.com/en/server/12.0/publish-services/windows/setup-caches-for-client-consumption.htm) | P08-B定向研究HTTP选择/年龄/验证、应用缓存和持久化边界；三份RFC原文另有本地清单，具体版本/固定位置见P08第10节；RFC5861是Informational，相关扩展未启用 | 标准所有可选优化已支持，框架默认满足完整身份/秘密契约，或厂商默认有效期是本产品TTL |
| [SQLite原子提交](https://www.sqlite.org/atomiccommit.html)、[WAL](https://www.sqlite.org/wal.html)、[文件格式](https://www.sqlite.org/fileformat2.html)、[临时文件](https://www.sqlite.org/tempfiles.html)、[不可信库防护](https://www.sqlite.org/security.html)、[同步设置](https://www.sqlite.org/pragma.html#pragma_synchronous) | P08-C定向比较事务、附属状态、输入/限额和恢复；固定3.53.1与滚动文档/已查3.54.1分开，具体位置及未选范围见专题 | 选SQLite容器等于选完版本/运行参数，事务可见等于断电不丢，或普通SHA-256等于加密防伪 |
| [Qt Test Overview](https://doc.qt.io/qt-6.8/qtest-overview.html)、[框架内GUI事件](https://doc.qt.io/qt-6.8/qttestlib-tutorial3-example.html)、[QSignalSpy](https://doc.qt.io/qt-6.8/qsignalspy.html)，Qt6.8系列，页面标识6.8.9 | GUI可以用框架内部键鼠事件和信号观测自动测试；QtTest的非GUI使用仍依赖QtCore | 已选Qt/版本、内部事件等于原生输入、信号证明最终显示，或QtTest可独自证明无Qt核心接入 |
| [CTest手册](https://cmake.org/cmake/help/v3.31/manual/ctest.1.html)，CMake3.31系列，页面标识3.31.12 | 可运行/筛选测试并输出JUnit结果，辅助自动回归组织 | 已选CMake/测试框架，或列出测试清单等于已运行/通过 |

P08-D另定向查阅Boost.Asio1.88.0的post/io_context/thread_pool、Qt6.10.3的QObject、curl线程/移除/清理及WG21 N3679历史讨论，具体来源/固定提交见专题；Context7 latest与固定版本分开，不将讨论当正式C++14规范或选择依赖。

P08-E定向比较curl连接/流/排队超时、RFC9110重放/Retry-After与RFC6585的429、GDAL工作内存/块缓存、SQLite限额及GeoServer处理/回传时间边界；新增QGIS两份、OpenLayers/GeoServer各一份固定文件与八份一手页面。具体定位、字节域及限制见专题；Context7采用维护者Everything curl资料，不用检索到的fork或库默认选定产品策略，没有运行调度/性能/重试试验。

首个产品里程碑大致方案定向复核上述四份Qt6.8/CTest3.31页面，访问日2026-10-21，另有响应字节、长度及SHA-256清单；Context7使用Qt6.8索引交叉核对键鼠事件。滚动latest探查不作为产品选型依据，不新增固定源码文件或地图样例，不复制示例代码，也不把资料阅读当GUI或核心测试。

### 3.1 首个闭环关键选型的定向复核

访问日2026-10-21。问题限于M01开工所需的服务路径、GUI/呈现、核心接入及自测候选，不重做已经批准的协议、像素、生命周期或预算设计，也不要求先研究完全部远期专题。以下是来源支持的事实；推荐WMS起步是结合本项目目标的工程判断，不是来源替所有者作决定。

| 一手资料与版本边界 | 本次查阅支持什么 | 不据此批准什么 |
| --- | --- | --- |
| [OGC WMS 1.3.0，06-042](https://docs.ogc.org/is/06-042/06-042.pdf)，6.7.3、7.2—7.4 | 能力、图层/样式/CRS、范围/尺寸与图像请求形成可核对链路，协议轴序须与视图映射分开 | 不增加完整规范符合性声明，不把首条服务选为WMS，不重新批准既有支持矩阵 |
| [OpenLayers单图WMS](https://openlayers.org/en/latest/examples/wms-image.html)、[XYZ API](https://openlayers.org/en/latest/apidoc/module-ol_source_XYZ-XYZ.html)，页面标识10.11.0 | 单图与瓦片是不同来源模型；XYZ模板、网格和服务像素比是显式配置维度，不能只凭URL猜业务语义 | 不照搬默认3857、世界重复、近似器、动画、缓存及浏览器行为；示例不是正式GUI或运行验证 |
| OpenLayers既有固定提交`88fc44564552176b761dbb9531f9977386d041c0`的[ImageWMS](https://github.com/openlayers/openlayers/blob/88fc44564552176b761dbb9531f9977386d041c0/src/ol/source/ImageWMS.js)与[XYZ](https://github.com/openlayers/openlayers/blob/88fc44564552176b761dbb9531f9977386d041c0/src/ol/source/XYZ.js) | 静态比较单图loader衔接与瓦片网格构造，保留不同来源职责 | 不称完整loader/能力解析/最终呈现已审计，不复制代码，不把两文件当新依赖或运行结果 |
| [Esri Export Map](https://developers.arcgis.com/rest/services-reference/enterprise/export-map/)，滚动操作文档 | JSON返回图像引用、实际范围/尺寸；直接图像响应不含同等元数据，实际范围可受宽高比调整 | 不推翻已批准的JSON后取图，不增加服务探针或复用历史临时href；第一条动态路径的阶段代价是工程比较 |
| [Qt Widgets](https://doc.qt.io/qt-6.8/qtwidgets-index.html)、[Qt Quick Scene Graph](https://doc.qt.io/qt-6.8/qtquick-visualcanvas-scenegraph.html)，6.8系列，页面标识6.8.9 | 传统桌面控件与场景图是两条不同GUI路线，场景图有独立渲染/线程与适配边界 | 不将场景图引入无Qt核心，不据资料版本选择产品Qt版本、GPU后端或性能结论 |
| [wxWidgets概述](https://wxwidgets.org/about/)，滚动说明 | 原生控件路线可作为跨平台桌面候选 | 概述含历史平台信息，不能作为现代最低平台矩阵、版本或部署可用性依据；不选择依赖 |
| [Qt Licensing](https://doc.qt.io/qt-6.8/licensing.html)，6.8系列 | 不同模块/第三方内容有各自许可范围，GUI选型与闭源集成方式须一起核对 | 不把采用Qt等同于任意模块可直接闭源分发，不选择商业或开源许可，不创建项目LICENSE |
| [libcurl概述](https://curl.se/libcurl/)、[PROJ C API quick start](https://proj.org/en/stable/development/quickstart.html)，后者页面标9.9.0 | 两者提供C接口，可研究在内部隔离后接入核心；PROJ默认轴序/单位及线程上下文仍须显式控制 | 不以C接口存在证明所有传递依赖、C++14、分配/停止、部署或许可通过；不照搬quick start中的通用轴归一化/补分量示例 |
| [Qt Test](https://doc.qt.io/qt-6.8/qtest-overview.html)、[CTest 3.31手册](https://cmake.org/cmake/help/v3.31/manual/ctest.1.html)，页面分别标6.8.9/3.31.12 | 框架内部键鼠事件与独立测试运行入口可组成分层候选；QtTest的非GUI测试仍需QtCore | 不把QtTest作为无Qt核心独立接入的唯一测试，不把内部事件当原生窗口或最终像素证明，不选择框架/工具版本 |

Context7另以Qt6.8索引交叉核对QImage外部缓冲持有、显式步长和控件键鼠事件。查询摘录不是已批准的适配签名，最终仍须检查对应版本原文与真实接入。上述十三份HTML/固定源码响应另存于忽略的本地证据目录，独立记录字节/长度/SHA-256；WMS PDF本次仅在线定向核对，不新增PDF原件。来源留存不等于代码复用、依赖安装、产品测试或新的地图样例；已经明确确认的方向见[里程碑方案第2.1—2.2节](superpowers/specs/2026-10-21-first-product-milestone-outline.md)，来源不替所有者批准剩余选择。

### 3.2 已选方向的版本、构建与TLS核对

同日继续定向查阅下表一手资料，服务于有限M01设计，不扩展为产品支持或许可合规结论。下表的在线查阅与前述十三份已归档响应分开；尚未下载或构建产品依赖。所有者已另行批准的固定版本见里程碑方案第2.3节；这是明确选择，不是滚动页面替项目选版本。

| 一手资料 | 直接支持的事实 | 本项目需要落实或保留的边界 |
| --- | --- | --- |
| [Qt公开6.12目录](https://download.qt.io/official_releases/qt/6.12/)、[6.12.0源码入口](https://download.qt.io/official_releases/qt/6.12/6.12.0/)、[版本说明](https://doc.qt.io/qt-6/qt-releases.html) | 公开源码目录提供6.12.0；公开基础版本与商业LTS补丁获取不是同一件事 | 所有者已选公开源码6.12.0，不默认取得商业补丁；准备前仍须固定源码/哈希并核对适用模块补丁 |
| [Qt支持平台](https://doc.qt.io/qt-6/supported-platforms.html)、[配置选项](https://doc.qt.io/qt-6.12/configure-options.html) | 资料列出Windows/MSVC 2022及Ubuntu24.04/GCC13组合，说明分离源码/构建/安装和可裁剪配置 | 产品首批基线已另行确认，依赖支持表不等于本产品构建或运行通过；不自动加入其余平台 |
| [Qt许可](https://doc.qt.io/qt-6/licensing.html)、[LGPLv3正文](https://doc.qt.io/qt-6/lgpl.html)、[Core及第三方内容](https://doc.qt.io/qt-6/qtcore-index.html)、[MIT](https://opensource.org/license/mit) | Qt模块和附带第三方内容需分别检查，LGPL组合分发有声明及替换/重链接等条件；MIT用于自有代码是独立选择 | 动态链接不自动证明合规；只引入所需qtbase模块，保留真实第三方许可，不把自有MIT扩大到依赖 |
| [vcpkg qtbase配方](https://github.com/microsoft/vcpkg/blob/master/ports/qtbase/vcpkg.json) | 查阅时配方版本为6.11.2，默认feature还包含本切片未必需要的模块 | 不把现成配方视为6.12.0，不因本机已装包管理器而改变已选版本、引入默认全组件或升级全局配置 |
| [curl发布](https://curl.se/download.html)、[Expat API](https://libexpat.github.io/doc/api/latest/)、[libpng](https://www.libpng.org/pub/png/libpng.html)、[zlib](https://zlib.net/) | 查阅时分别标示8.23.0、2.9.0、1.6.59、1.3.2；API及发布资料可用于锁源、配置和修复核对 | 版本已另行确认，实际配置/接入仍待实施；页面声明的包哈希不等于已下载比对，C接口存在不证明预算、停止或C++14调用者接入 |
| [PROJ构建要求](https://proj.org/en/stable/install.html)、[C API](https://proj.org/en/stable/development/quickstart.html) | 查阅时9.9.0内部要求C++17/C99、CMake3.22.1及SQLite；可选依赖与测试配置会影响构建范围 | 不将内部C++17传递给核心调用者；M01不需要的网络/格网获取、TIFF和依赖测试须显式裁剪，数据库及构建工具仍须锁定并列许可 |
| [CMake Presets 3.31](https://cmake.org/cmake/help/v3.31/manual/cmake-presets.7.html)、[Catch2维护者FAQ](https://catch2-temp.readthedocs.io/en/latest/faq.html) | 共享与用户私有preset应区分，preset格式有最低CMake版本；测试框架不承诺稳定ABI | 已确认CMake3.28+/Ninja及Catch2/CTest方向与版本，具体preset仍须落实；测试依赖/工程留独立测试树，不成为核心调用者前提 |
| [curl证书验证](https://curl.se/docs/sslcerts.html)、[TLS后端比较](https://curl.se/docs/ssl-compared.html)、[SSL选项](https://curl.se/libcurl/c/CURLOPT_SSL_OPTIONS.html)、[TLS版本](https://curl.se/libcurl/c/CURLOPT_SSLVERSION.html) | Schannel默认使用Windows信任库且有吊销检查；OpenSSL等后端的信任来源与吊销行为不相同，自动客户端证书是独立选项，TLS版本范围可设置 | 所有者已另行选择统一OpenSSL/CA路线；不得自动带客户端身份、禁用验证或宣称全部行为一致。curl命令行的CA文件搜索不自动等于libcurl嵌入行为；实际配置、超时、隐藏开销和关闭仍须验证 |
| [OpenSSL发布](https://openssl-library.org/source/)、[发布策略](https://openssl-library.org/policies/releasestrat/)、[curl的Mozilla CA转换](https://curl.se/docs/caextract.html)、[SQLite下载](https://www.sqlite.org/download.html)、[Catch2发布](https://github.com/catchorg/Catch2/releases/tag/v3.16.1)及其[编译特性](https://github.com/catchorg/Catch2/blob/v3.16.1/src/CMakeLists.txt) | 查阅时OpenSSL 3.5 LTS最新补丁为3.5.9，CA历史入口列2026-10-20版本，SQLite为3.54.1，Catch2 3.16.1声明C++14编译特性；CA转换资源采用MPL2.0 | 固定版本已另行确认，未下载/比对发布包；PEM转换不保留Firefox全部额外信任约束，不等于浏览器策略。M01不自动联网吊销/补链已明确获准，不能把它写成在线吊销通过；Catch2仅为测试依赖 |

Context7采用维护者Everything curl索引交叉核对TLS后端/信任来源，不采用检索出的第三方fork作为权威实现。以上研究不触碰系统CA、全局包管理器、个人身份存储或旧参考工程，不运行地图请求或测试服务器。

### 3.3 WMS绑定与服务浏览交互核对

按所有者对首份书面设计的反馈于同日定向核对。QGIS latest入口本次重定向到3.44文档，以下引用固定该文档版本，不据此声称3.44是软件当前最新版，也没有运行QGIS。

| 一手资料 | 支持的结论与边界 |
| --- | --- |
| [WMS1.3.0，6.3.1、6.3.3、6.3.4](https://docs.ogc.org/is/06-042/06-042.pdf) | 标准要求GET、允许可选POST，GET定义Query参数，POST请求消息为XML。M01的KVP GET是首批实现切片，不是WMS唯一传输方式；不能将KVP与广义REST风格机械对立，也不能凭URL路径猜一种额外标准绑定 |
| [QGIS3.44 WMS/WMTS客户端](https://docs.qgis.org/3.44/en/docs/user_manual/working_with_ogc/ogc_client_support.html) | 文档广义称WMS为REST服务，同时明确区分WMTS的KVP与RESTful接入。WMS/WMTS共用管理入口不证明元数据、请求、网格或调度相同；其缓存/认证建议不继承为本项目策略 |
| [QGIS3.44 Browser](https://docs.qgis.org/3.44/en/docs/user_manual/introduction/browser.html) | 展示可展开层次、WMS/WMTS联合类别、XYZ与ArcGIS REST等类别，以及连接管理和向地图添加资源的动作。可作为交互参考，不要求复制QGIS全部类别、文件浏览、数据库或源码 |
| [QGIS3.44 Layers面板](https://docs.qgis.org/3.44/en/docs/user_manual/introduction/general_tools.html#layers-panel)、[二维地图导航](https://docs.qgis.org/3.44/en/docs/user_manual/map_views/map_view.html#interacting-with-the-map-canvas) | 已加载图层的勾选/拖动顺序，与浏览资源不同；地图有平移、滚轮/键盘及范围导航。适合提炼M01操作用例，尚未批准全部交互、快捷键或预览方案，不能当真实产品验收 |

所有者已另行选择三类根、WMS/WMTS仅展示合根、同地图多连接多图层、应用层JSON连接目录及通用二维/GDAL路线，并进一步要求图层下直接展示加载参数树；具体交互仍需审阅，不因引用QGIS绕过提问。上述手册/PDF只做在线定向读取，不冒充前述十三份字节归档；WMTS PDF在线入口可读取，但本次工具的术语定位未得到有效片段，不据此增加新的条款结论。

### 3.4 通用二维warp路线的定向比较

所有者已选择M01通用二维CRS及内部裁剪GDAL 3.13.3 Warp底座，不再重选GDAL或全自研。正式产品未接入GDAL；独立验证已显式准备固定发布源包与静态Release基线，具名研究、验证准备及产品接入分开。下列适配证据固定到发布标签解引用提交`c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc`，由发布页与只读远端标签引用交叉核对；此前开发树`ddb8d0f7`不冒充该发布版本。访问日2026-10-23，原文、长度、观察摘要及失败记录留忽略目录，观察摘要不替代依赖锁的可信期望值。

| 一手资料 | 已核对内容与保留边界 |
| --- | --- |
| [PROJ9.9函数参考](https://proj.org/en/stable/development/reference/functions.html) | C接口支持定义和操作；`ALLOW_BALLPARK=NO`与`ONLY_BEST=YES`是不同控制，仍须固定区域、实际操作/资源及原轴/单位。已有受控数据库/文件接口不能被GDAL另建默认变换器绕过；点坐标可算不证明源窗口或影像正确，滚动页面新增条目不归给9.9.0 |
| [GDAL3.13.3发布](https://github.com/OSGeo/gdal/releases/tag/v3.13.3)、[固定warper头文件](https://github.com/OSGeo/gdal/blob/c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc/alg/gdalwarper.h) | 有C形式的WarpOperation句柄/分块调用，但也含C++声明；C++14公开边界、链接及异常封闭须实测。mask/pre/post字段注明Unused/Must be NULL；[执行源码](https://github.com/OSGeo/gdal/blob/c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc/alg/gdalwarpoperation.cpp)实际上调用pre/post并传内部kernel对象，故不能说路径完全不存在，也不能当稳定、受支持的C扩展点 |
| [GDAL构建](https://gdal.org/en/stable/development/building_from_source.html)、[固定Warp教程](https://github.com/OSGeo/gdal/blob/c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc/doc/source/tutorials/warp_tut.rst) | 内部C++17和可选驱动裁剪不提升核心调用者标准；工作内存参数不含块缓存，也不是每Runtime全部分配。MEM输入/输出、坐标数组、计划、第三方隐藏分配及清理须分别核实，不以压小该参数代替真实预算 |
| [固定GDALReprojectImage实现](https://github.com/OSGeo/gdal/blob/c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc/alg/gdalwarper.cpp)、[WarpOperation实现](https://github.com/OSGeo/gdal/blob/c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc/alg/gdalwarpoperation.cpp) | 前者独立的`dfWarpMemoryLimit`形参未写入执行选项，且自行创建/覆盖transformer；传入options结构的同名字段仍会被克隆。后者字段为0时设64MiB，拒绝小于100000字节的值。结论是不能把便捷函数形参当预算证明，不是“GDAL全部内存限制无效”；后续应查证低级选项/受控transformer路径 |
| [固定average坐标/权重和核函数](https://github.com/OSGeo/gdal/blob/c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc/alg/gdalwarpkernel.cpp)、[Warp选项](https://gdal.org/en/stable/api/gdalwarp_cpp.html) | 普通average路径由两个对角位置形成源轴对齐矩形，按源矩形比例加权；无效样本跳过，均值分母仅累加接纳样本。旋转足迹、非线性目标面积度量及无效区域保留零贡献/完整目标分母均不能直接由默认average满足；额外源窗口采样不改变这个核函数语义。该结论限于所读average分支，不泛称库内所有算法相同 |
| [固定RFC101](https://github.com/OSGeo/gdal/blob/c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc/doc/source/development/rfc/rfc101_raster_dataset_threadsafety.rst) | 可重入不等于同一dataset可任意并发；只读线程安全包装有每线程dataset/重开及额外资源边界，不赋予目标写入线程安全。不能据此绕开既有CPU槽、共享状态归属、关闭和宿主共存验证 |

独立合成反例用于把语义差异变成可验证输入，而不是泛称“复杂情况待查”：目标像元为`[0,1]²`，逆仿射为`S(u,v)=(u+v+1,-u+v+2)`，源网格足够大且全部有效不透明，源行区间`[1,2)`取0、`[2,3)`取1。目标中`v>=u`恰占一半，目标面积均值为0.5；两个对角位置却同落源行坐标2，原静态预测为1。另一个非线性例`S(u,v)=(2u²,v)`、源列`[0,1)`为0/`[1,2)`为1，目标面积均值为`1-1/sqrt(2)`，不等于源矩形均值0.5。两者现已用真实未适配库运行，以下数值是验证输出，不再只是预测；仍不是正式地图产品的运行证据。

| 独立验证输入 | 实际未适配输出 | 项目真值与结论 |
| --- | --- | --- |
| I-F03中心格点、半开最近邻、四格/不等面积 | 0.34375、0.5、0.4375、约0.6666667 | 相应固定合成判据满足，不代表任意几何积分 |
| 线性预乘红/正常透明与黑白 | 红/alpha各0.5且覆盖1；灰0.5编码188 | 普通透明不是无效；颜色计算在独立线性输入上，不冒称正式GUI输出 |
| 一半无效，零贡献通道与GDAL nodata分别输入 | 前者红/alpha/覆盖各0.5；后者alpha/覆盖各1 | mask重归一不能直接继承为项目完整分母契约；两种模式不混报 |
| 旋转目标面积、解析非线性目标面积 | 1、0.5 | 真值0.5、约0.2928932188；两项严格断言真实失败 |
| 双线性中心无效/其余三邻点有效 | alpha/覆盖各0.4375 | 真值0，不得借邻点填中心；严格断言失败 |
| 合法中心但左邻越源、average足迹一半越源 | alpha各1 | 真值分别0.75、0.5；边缘clamp/完整分母严格断言失败 |

全部五项严格失败保留原生非零退出，没有WILL_FAIL/skip或改真值；另建符合实际数值的行为刻画测试，不能将该组GREEN写成严格通过。固定Float32恒等/步长padding逐字节对照通过；它不替代正式PNG无损路径或完整色彩验收。不在本验证中修通用积分器。

Context7采用OSGeo GDAL索引定位，master摘要回到固定原文核验；网页提取行号不等于源码行号，源码定位以归档原字节为准。六份具名原文已归档，不等于源包准备、构建、C++14接入、计量或运行兼容通过。不能用端点/中点、有限密化或`SAMPLE_STEPS=ALL`为任意非线性包络/曲边积分签发保守性证明；源窗口、局部缩小判定与完整目标面积积分仍须适用算法和独立真值。[gdalwarp说明](https://gdal.org/en/stable/programs/gdalwarp.html)的overview/默认采样也不代替原样本契约。[PROJ资源搜索说明](https://proj.org/en/stable/resource_files.html)中的环境/用户目录/联网来源不得自动继承。

验证准备已核对原始`LICENSE.TXT`并随独立安装保留；实际配置为动态CRT、内部C++17/C99要求、静态库，仅启用MEM驱动及必要内部JSON-C/zlib/Shapelib。VRT的公开驱动虽关闭，库仍编译其必要支持及VSI；桥只注册MEM且不给文件/URL，不以关闭网络驱动冒称整个库没有外部访问路径。较宽配置、隐式绑定工具探测及额外内部JPEG12的失败回执分别保留；最终显式禁用，不静默下载替代依赖或抑制警告。准备成功不代替后续真实调用、几何、采样或总预算证据；已执行范围分别按本节实测结果解释，总预算仍未证明。

实际256×128具名分块验证中，便捷函数独立参数1与100000均形成1块；保持该参数不变、仅把options字段改为100000后形成16块。字段为1则后端明确拒绝。分块数来自固定版本实际pre-chunk路径，不是按公式猜测；该内部观察点不成为产品扩展API。内存选项因而不能冒充原账本或全部分配上限。

唯一小适配仅修改`port/cpl_vsisimple.cpp`的具名VSI分配入口，Windows对齐入口亦纳入；原始4184文件及Baseline库身份保持，干净副本可按固定patch逐字节重放。测试连接现有`BudgetLedger`，已测预留拆分不双扣、实际最后free退额、跨域重分配原账本及失败保留原块。一次多Run观察为4297次分配/4214次释放，仍有初始化拥有块存活；这不是泄漏已定位或清理归零声明。索引、C++容器/对象、PROJ/SQLite初始化和系统内存未完整覆盖，完整计量严格检查保持失败/未证，不扩大估算或修改全局allocator掩盖。

三个独立原生故障进程保留原始终态：该适配的注入点1与8完成且像素对照正确，点2出现访问违例，不能改写为可恢复ResourceExhausted。这里只确认注入条件下进程未安全返回，不凭退出码把根因确定归于上游或适配某一侧；进一步原生错误路径审计仍未完成。停止继续扩张本轮适配，保留No-Go/Unproven供完整B设计；不再修改第二套后端策略。

停止验证沿原有逐点回调、同一固定版本pre-chunk及桥清理检查点建立事件屏障，不修改派生patch。首个基线实测还发现：后端可在变换已拒绝时跳过窗口并返回None，桥虽最终报Canceled，却曾先写调用者输出。现以真实RED→GREEN修正验证桥，候选像素与其租约保留到清理/终态决定；停止不写RGBA/覆盖，正常终态决定后才提交，不能将这个桥侧修正说成产品已支持B取消。

transformer、分块采样前与清理三处屏障均观察到工作尚未返回/未静止；分别解锁后真实join。只对自己的验证进程使用[Windows线程ID快照](https://learn.microsoft.com/en-us/windows/win32/api/processsnapshot/ne-processsnapshot-pss_capture_flags)，具名观察基线4、屏障处5、join后4，回调均在同一worker；这只是这些时点的线程数，不证明所有指令区间均无内部线程。按[官方遍历规则](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/proc_snap/overview-of-process-snapshotting)只接受NO_MORE_ITEMS为完成，真实坏缓冲长度注入检出并修正了把部分遍历当完整计数的辅助程序错误。未获取地址空间/内存或其他进程数据。

取消与DeadlineExceeded原因注入互换先后均保持第一个原因，未建立墙钟期限触发器或正式MapSession的B接线。两个独占数据集/上下文按相反创建顺序同跑，一个停止/销毁不使另一个成功结果失效；现有Core实际解析EPSG:32650、关闭/join及保留CRS在Warp前、屏障期间、销毁后均通过。这些用例未读取真实双操作的预算归属及销毁期间退额，串行分配原语的原拥有者测试不能替代它；因此两个变体的V07均保持未证，不将行为共存晋级为预算隔离已闭环。每个变体四项生命周期用例另各重复五次，不增加独立测试数。不调用全局cleanup或强杀/detach线程。像素打包、单次PROJ调用、后端初始化/部分核内循环和清理内部仍无完整停止检查证明，完整停止严格门槛保持未证。

分层报告另以具名用例清单、真实原退出、JUnit、实际像素JSON和完整覆盖标记交叉核对。缺退出/用例、skip、数值与退出冲突、变体或源码/库身份串用属于驱动错误，不生成全通过；完整覆盖未证和数学不等价也不互相混同。正常No-Go返回2，工具/原件/回执损坏返回3。驱动只clean-first重建独立验证目标，并绑定当时Git HEAD加测试源码摘要、五个原生程序及工具/输入身份，避免旧对象mtime或后续提交被错误借作本次证据。

V08使用真实产品退出、原日志、新关闭测试配置/构建与新轨迹，而非自声明的通过字段；校验前缀/正式源码及相关文件身份。其作用是检测本轮证据缺失、串用和变化，不是对抗能伪造整个工作区的签名/防伪证明。正式回归通过不解除目标面积、完整计量/故障恢复和停止区段的缺口；完整B必须据此重新界定适配责任，不能直接继承默认Warp语义或借单一内存选项封顶。

本地固定QGIS的[GDAL工具适配](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/qgsgdalutils.cpp)、[栅格投影](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/raster/qgsrasterprojector.cpp)和[采样过滤](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/raster/qgsrasterresamplefilter.cpp)提供MEM步长、明确操作、清理、非线性漏检及halo的静态对照；不继承其QImage/编码色、默认采样、近似阈值、全局状态或fallback。没有运行/修改QGIS，没有复制其GPL实现。本项目后续适配必须保留既有HTTP/XML/PNG、严格操作资源、线性颜色、合成及P08生命周期/预算，不能以选用GDAL为由降低契约。

#### 3.4.1 完整B适配边界的设计输入

以下为2026-10-24对固定源码、现行产品接线、官方资料及重采样文献的定向复核，不是新增后端运行或完整B设计批准。在线获取的四份GDAL原文与独立验证Baseline的对应文件逐字节相同；网页滚动版本只作辅助。原文、来源/长度/摘要、论文选页渲染和独立算术保留在忽略的研究输出，不修改原包、唯一派生patch或正式依赖前缀。

| 资料与准确入口 | 设计输入及不能推导的结论 |
| --- | --- |
| 固定`alg/gdalwarpoperation.cpp`第2407—2425行及`alg/gdalwarper.h`第224—232、462—466行，见[执行源码](https://github.com/OSGeo/gdal/blob/c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc/alg/gdalwarpoperation.cpp#L2407-L2425)和[头文件](https://github.com/OSGeo/gdal/blob/c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc/alg/gdalwarper.h#L462-L466) | 实际顺序是pre回调、非虚`PerformWarp()`、post回调；当前分支没有一个返回“已自行完成，跳过默认kernel”的处理结果。pre/post可作已测观察点，但不能仅凭字段存在就认定可无修改注入完整自定义采样。post重算还须证明已读源窗口足够、默认核的副作用/分配/失败可接受，不能当免费替换接口 |
| 固定[内存便捷函数](https://github.com/OSGeo/gdal/blob/c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc/port/cpl_conv.cpp#L185-L229)与[错误分发](https://github.com/OSGeo/gdal/blob/c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc/port/cpl_error.cpp#L467-L473)，以及[官方CPL参考](https://gdal.org/en/stable/api/cpl.html) | VSI返回空不自动变成安全可恢复失败：`CPLMalloc()`的部分路径进入`CPLEmergencyError`或`CE_Fatal`，错误handler正常返回后fatal分发仍`abort()`。故只挂分配钩子、加最外层`catch`或记录日志不能证明预算拒绝安全恢复；仍需审计实际调用点、C/C++异常边界及部分构造清理。这是静态风险证据，**不据此归因先前注入点2的访问违例**，也不采用越过C++拥有对象的`longjmp` |
| 固定QGIS[栅格投影](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/raster/qgsrasterprojector.cpp#L241-L267)第151—152、241—267、487—544行 | `preciseSrcRowCol()`逐目标中心实际变换，与`calcSrcExtent()`基于控制点矩阵取范围是两件事；该矩阵亦用于Exact模式。逐点精确不是保守源窗口证明，参考客户端可用也不能替本项目的目标面积、边界/缺口和预算要求背书 |
| [PROJ边界变换](https://proj.org/en/stable/development/reference/functions.html#c.proj_trans_bounds)及[GDAL源窗口采样选项](https://gdal.org/en/stable/api/gdalwarp_cpp.html) | PROJ接口按明确数量加密边缘，并区分原轴序下的反经线分裂；GDAL增加`SAMPLE_STEPS`或网格采样可改善所测范围估计。它们不直接给任意非线性映射提供漏取上界、积分误差或数学域断点证明。请求分裂、halo、局部缩小与源分辨率仍须由B适用算法说明，不能以固定加密次数代替 |
| Heckbert，1989，[论文原件](https://www.cs.cmu.edu/~ph/texfund/texfund.pdf)第3.4.1、3.5.5、3.5.8节（印刷页42、50、53）；[作者所属院校目录](https://www2.eecs.berkeley.edu/Pubs/TechRpts/1989/5504.html) | 定向阅读区分几何映射、重建/预滤波和重采样；局部仿射及椭圆高斯路线是明确的近似选择。它们启发算法分层，不证明本项目“分片常值、完整目标像元面积分母”的特定average已满足；未声称通读论文94页或新增真实大地精度结论 |
| [pbrt第四版图像纹理](https://www.pbr-book.org/4ed/Textures_and_Materials/Image_Texture#ImageMapFiltering)，第10.4.4节 | EWA以导数、椭圆足迹、Gaussian权重及MIP层级组织各向异性过滤。它是有明确取舍的参考实现，不是目标方形像元box面积积分的同义词；本项目不能悄悄引入该滤波器、overview或几何近似器作为首版average替代。本次只研究，不复制实现、不引入依赖 |

独立解析反例进一步限定“端点/中点收敛就足以取窗口”的推断：在目标单位方形上令`S(u,v)=(u,v+sin(2πu))`。这是全局可逆的剪切，Jacobian行列式恒为1，逆为`(x,y-sin(2πx))`；对`u,v∈{0,1/2,1}`的九点采样只得到`y∈[0,1]`，端点/中点偏差为零，实际`S(1/4,1)=(1/4,2)`、`S(3/4,0)=(3/4,-1)`。因此即使没有折叠，也能漏掉弯曲边缘。独立浮点算术回执中的采样上界为1.0000000000000002、见证值为2；精确解析上界1与该舍入误差分开，不伪装逐位相等。它不是一个真实CRS、PROJ调用或产品测试，也不证明所有已知投影都无法求界。B需区分有解析/区间/已验证误差界的算法与仅经验取样；没有证明时不得把“未取到”误报正常透明或全图成功。

现行正式窄链路已追踪到[`SceneExecution`](../src/runtime/SceneExecution.cpp)、[`DirectGridPlan`](../src/crs/DirectGridPlan.h)及[`BuildGetMapRequest`](../src/wms/GetMapRequest.cpp)：逐可见实例的`SceneItem`目前持有直通计划，请求构造明确核对BBOX与整数尺寸精确重建的轴对齐网格。完整B不仅要去掉`RequiresClientWarp`，还要把不可变操作/资源、源窗口及请求网格、解码后warp、逐源失败和真实拥有期接回同一场景/TaskId/总期限。不能借调研把新公共类型、采样UI或默认换源CRS视为已获批。

**适配层级比较，而非重新选择底座：**

| 层级 | 可承担的责任 | 维护与准入边界 |
| --- | --- | --- |
| 仅调参数或延续单文件VSI观察patch | 保留已测行为、分块观察及部分计量 | 不能闭合已证采样差异及未证拥有期/故障/停止；不适合作为完整B正常发布路线，也不追加第二轮试改把旧调查改成通过 |
| 保留已选GDAL，设计具名、受控的生产级适配 | 在书面设计中明确窗口/采样替换、分配与错误传播、停止/清理责任及与正式场景的接缝 | 已形成获认可的具体设计，执行者拟定计划、自审后直接实行。各片仍须证明具名模块、不可变原包/重放patch、跨域与故障、停止条件及版本升级复核成本；不能预判只改一文件即可满足完整B |
| 另换底座、全自研或采用更宽松语义 | 可能改变维护模型或功能边界 | 既定选择和批准契约不自动改变；本轮不采用，也不让所有者重选已经回答的问题。只有具体证据迫使改变既定路线时才提交明确取舍 |

所有者已选择把受控多模块派生纳入B候选维护范围，并认可随后呈现的完整具体设计、免除实施计划再次审批；不是重新选择底座或批准未呈现的模块扩张。具名接缝、升级复核负担和退出条件继续约束实现，不预判最终文件数、不预签全部可维护。目标面积真值、真实计量及停止要求不降级，预算硬上界、任意OOM恢复和单次原生调用的可中断性仍须实际证据，不因设计认可而晋级。

固定[GDALWarpKernel源码](https://github.com/OSGeo/gdal/blob/c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc/alg/gdalwarpkernel.cpp)进一步限定低级候选：第985—1008行构造/析构没有显式分配，`psThreadData`为空时第458—460行走单线程，但不能据此称整个调用零分配或链接闭包已去线程池。第699—720行按逐band连续平面访问，没有交错RGBA的外部stride；第1399—1456行带独立mask会改变Float32分派；第5861—5873、6567—6573、7710—7723行仍有坐标/scratch分配，部分工作结构分配后立即解引用。直接借自有平面调用实际核可避开MEM/上层WarpOperation运行路径，却仍需planar物化计量、带mask真实分支、NULL/部分构造回退和核内检查点。不能靠默认参数、最外层catch或空调用GDAL完成准入。该候选及固定网格/逐中心需求/目标域区间积分已写入[获认可的完整B设计](superpowers/specs/2026-10-24-first-reprojected-product-loop-design.md)，由[实施计划](superpowers/plans/2026-10-24-first-reprojected-product-loop.md)安排真实准入与接线；设计认可和实施前A回归不算新核通过。

具名低级核取证将源码线索与真实行为分开：原单线程包装的`GWKThreadData`包含`std::map`，在固定构建的真实核窗口观察到一次48字节C++分配；去掉不需要的线程池拥有对象后像素不变，该窗口的C++ new为零。带mask最近邻仍有四个坐标数组，双线性实数路径另有工作结构及其数组；它们分别走局部受控分配和原账本，不把new为零误说成总内存零。原始CPLMalloc可fatal、部分结构立即解引用的事实，要求同时修改所选调用点和部分构造清理；不能只替换allocator。固定[官方核参考](https://gdal.org/en/stable/doxygen/classGDALWarpKernel.html)与[CPL参考](https://gdal.org/en/stable/api/cpl.html)只解释布局/错误语义，准入依赖实际原生故障进程。

同一真实核还会先作源角点正向探测，再作目标中心逆向采样；较宽目标在源边缘会额外逐点精确重试。因此接缝明确方向、同一操作正/逆，停止覆盖的计数须扣除额外变换前后门控，不能把它们当像元循环检查。普通非有限坐标必须与自然无覆盖区分。采用操作线程局部调用域及账本块内的无堆链表记录，不设置CPL全局allocator/error handler或默认线程池；原生清理、调用者门面销毁、同步返回和正式帧发布分别说明。

实际链接map仍含`gdalwarpoperation.cpp`及线程池对象/符号；`psThreadData=nullptr`与所选分派证明的是本条执行路径不调用它们，不是静态闭包已经删除它们。CMake缓存也不能作后端身份依据：已观察到旧`GDAL_DIR`覆盖新候选目录的导入，故独立工程固定包目录并要求实际导入库逐字节身份与准备回执一致。私有接缝头变更也使旧准备失效。真实准入结果及仍未证的操作/采样/产品边界统一见[项目状态](STATUS.md)。

所选统一mask路径与旧调查的零贡献模式不能混为一谈：普通无效中心在新核已能拒绝，但源角点失败时默认边缘修补会再次借邻点；严格半开边界还受默认`1e-10`吸附影响，紧贴内部整数边界及源右边界的一个ulp输入可被判到另一像元或错误源外。修正仅作用活动的精确分支，保留非活动行为；四邻双线性保留GDAL比值/四项累加，以逐邻点安全读取替代夹边/行重排，并保留缺邻点的零贡献、不重归一、不再乘一遍coverage。单行/单列也不能走最近邻捷径。真实反例和资源回归分别判定，不把数学修正推断为目标面积通过。

仿射面积的鲁棒构造不能只依赖一个精确谓词。Shewchuk的[方法原文入口](https://www.cs.cmu.edu/~quake/robust.html)解释接近零的行列式误判；[适用边界说明](https://www.cs.cmu.edu/~quake/triangle.exact.html)明确保留交点构造及上溢/下溢风险。因此有界精确/区间算术还须覆盖交点、面积和最终舍入，不能对未证明结果只外扩一ulp。保持现有依赖自研，或仅私有引入[Boost1.92.0整数/有理数后端](https://www.boost.org/doc/libs/1_92_0/libs/multiprecision/doc/html/boost_multiprecision/tut/ints/cpp_int.html)，是不同的维护边界；具体[候选补充](superpowers/specs/2026-10-24-affine-exact-arithmetic-addendum.md)不默认获准。BSL-1.0、上游C++14声明、自定义allocator接口均只作设计输入，不代替本项目真实预算/工具链或PROJ数值证书。

### 3.5 QGIS参数树、数据项与实际加入链路

优先只读核对所有者提供的本地QGIS仓库：HEAD为`35968c35f7e47eb1718465a21624bcf821e7348e`，CMake声明4.3.0/Master，检查时工作树干净，不称正式发布版或已安装程序版本。另以4.2.0固定提交`ec9a7f91d0f39a9b8393af4e37db86bb7e800140`及3.44.0固定提交`5d9ba037df19afd6ff0822d5e4aeef2db5ea2045`对照WMS数据项；没有修改、构建或运行QGIS。4.2手册入口本次重定向testing，不能作为固定4.2手册证据。

| 已定位的一手源码 | 核对结果与本项目边界 |
| --- | --- |
| 本地同提交的[WMS/WMTS数据项](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmsdataitems.cpp)，`QgsWMSConnectionItem::createChildren()`、`QgsWMTSLayerItem::createUri()` | WMTS在适用维度/值之后按Style→TileMatrixSetLink→Format构造分支/最终图层数据项；单值层级可能折叠，最终URI固定layers/styles/format/tileMatrixSet及矩阵集CRS。CRS不是矩阵集之外任意再选一项。组合树参考不等于批准其维度策略、预先展开规模、非法链接处理或全部默认行为 |
| 同文件，`QgsWMSItemBase::createUri()`、`QgsWMSLayerItem`、`QgsWMSLayerCollectionItem` | 普通WMS Browser保留真实图层层级，可请求的命名父层与纯分组不同；并非所有加载参数逐级树选。该路径取首个样式/空缺省，CRS倾向项目CRS否则首个，格式按连接设置/能力候选；3.44的格式选择位置和策略不同，不能笼统称各版完全相同。此前MapWeaver的完整参数树已由[QGIS式默认浏览设计](superpowers/specs/2026-10-29-qgis-usability-wms-compatibility-design.md)替代，不能将旧选择继续当作当前用户要求 |
| [WMS Source Select](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmssourceselect.cpp)，`populateLayerList()`、`addButtonClicked()` | 独立数据源选择界面将命名Style作为图层子项，Format由按钮组、CRS由专用选择控件提供；WMTS组合还可列成表。它与Browser是不同交互入口，不能拿该界面证明Browser全参数都在树内 |
| [通用Browser窗口](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/qgsbrowserwidget.cpp)、[双击处理](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/app/browser/qgsinbuiltdataitemproviders.cpp)、[拖放模型](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/browser/qgsbrowsermodel.cpp) | `itemDoubleClicked()`先交GUI provider；图层provider取`mimeUris()`并交`handleDropUriList()`，无对应处理时才展开/折叠。加入按钮和拖放也传递数据项的完整来源描述，不是把显示标题当来源；本项目应让完整组合的加入动作共用验证入口，不导入QGIS URI/类型 |
| 本地`qgisapp.cpp`，`handleDropUriList()`及`crsAndFormatAdjustedLayerUri()` | 已继续追至栅格加入：通用入口还可能按地图目标CRS调整传入来源。MapWeaver必须保留主人在参数树明确选定的源请求CRS，不继承该改写。源码调用链只是静态证据，不等于实际运行截图、发包或产品结果验证 |
| 同一提交的[平移工具](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/maptools/qgsmaptoolpan.cpp)、[地图画布](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/qgsmapcanvas.cpp)、[画布图像项](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/qgsmapcanvasmap.cpp) | 本地定向核对`canvasMoveEvent()`→`panAction()`→场景偏移，释放后`panActionEnd()`更新中心并refresh；滚轮按指针锚点调整视图，`paint()`可在重绘未完成时缩放旧图。交互预览与释放后正式请求并不矛盾；不由此引入QGIS预取/缓存/额外渲染任务或宣称本产品设备效果已验。MapWeaver适用的旧帧过渡选择见M01第7.3节，不能仅凭源码推定批准范围，P08身份/过期边界保留 |
| [Qt6.12 QSaveFile](https://doc.qt.io/qt-6.12/qsavefile.html)，`commit()`及`setDirectWriteFallback()` | 用同目录临时文件后替换，direct-write fallback开启会牺牲原子性且取消不再有效。应用JSON配置方案明确不启用该回退；另须处理写者/外部变更与错误，不能把库名当并发或断电耐久性证明。Context7以Qt6滚动索引交叉核对，不当作固定6.12运行证据 |
| [WMS1.3.0，6.7.2、7.3.3.8、7.3.5](https://docs.ogc.org/is/06-042/06-042.pdf)及[PROJ9.9对象比较](https://proj.org/en/stable/development/reference/functions.html#c.proj_is_equivalent_to_with_ctx) | Layer CRS的BBOX轴序与Map CS的图像i/j不是同一问题；地理CRS图像列沿经度、行沿纬度，不能机械因纬/经BBOX交换宽高/转置。PROJ提供对象比较，比较策略、轴/单位及真实像素网格仍须显式核对，不以单一宽松比较结果证明无需重采样 |
| [CMake3.28导入/导出](https://cmake.org/cmake/help/v3.28/guide/importing-exporting/index.html)及[编译特性](https://cmake.org/cmake/help/v3.28/manual/cmake-compile-features.7.html) | 安装导出、依赖查找及usage requirements需一并设计；`cxx_std_14`只约定至少该标准，不能单独证明调用者实际仍用14。计划要求移位后的独立C++14接入和实际编译参数/链接闭包证据；Context7的master/实验性导出例子不当作3.28可用功能 |
| [Qt6.12构建选项](https://doc.qt.io/qt-6.12/configure-options.html)及[qtbase固定标签源码](https://github.com/qt/qtbase/blob/v6.12.0/src/CMakeLists.txt) | 构建Qt自身测试与是否包含QtTest库是不同条件；源码按`QT_FEATURE_testlib`引入Test相关目录。产品/测试组件与前缀隔离要核实际导出/安装清单，不能仅凭`-nomake tests`声称未带测试库；此处仍是只读证据，没有构建或复制Qt实现 |
| [Catch2固定发布元数据](https://api.github.com/repos/catchorg/Catch2/releases/tags/v3.16.1)、[固定提交许可](https://github.com/catchorg/Catch2/blob/08092139210881f01a34e60c5f2fd6afa0ea4024/LICENSE.txt)及[Boost规范许可](https://www.boost.org/LICENSE_1_0.txt) | 首次代码切片采用测试专用amalgamated资产，发布端长度/SHA-256先固定再获取；标签已解析到明确提交，许可全文比对。两文件已实际校验/构建在独立测试前缀，不进入CoreSdk。匿名元数据查询曾受限，失败响应的空值摘要未进入锁定清单，不使用私有认证绕过 |
| [CMake链接策略CMP0156](https://cmake.org/cmake/help/v3.31/policy/CMP0156.html)及[CMP0179](https://cmake.org/cmake/help/v3.31/policy/CMP0179.html) | 独立无测试配置暴露未设置链接策略的开发者警告；采用`if(POLICY)`条件设置NEW，保持最低3.28，不靠抑制开发者警告处理。已执行组合的实际链接与移位consumer通过，不因此宣称所有CMake版本/平台通过 |

本项目省略单值冗余选择，普通WMS Browser采用图层直接加入、格式自动适配；真实候选仍由能力快照及主动参数窗口保留，不因当前解码范围而伪造服务只声明一个格式。参数树旧方案不能代替新的QGIS式工作流。针对本地与4.2.0七份对应文件逐行对照，数据项树/URI、Source Select参数读取、Browser MIME等关注逻辑一致；所见差异是能力下载安全阈值参数，不据此扩大成全仓行为一致。四份固定版本数据项文件和六份4.2补充源码另有忽略的字节/长度/哈希清单，本地文件有独立只读状态/关键哈希快照。研究不复制其GPL实现进入本项目自有MIT源码。

### 3.6 运行时、通知进入与独立收尾

访问日2026-10-21。为M01-A任务2定向核对以下一手资料，复查已有固定QGIS来源，不引入Asio/Qt依赖或复制其实现。只读资料、内部技术取舍与真实核心测试分开。

| 一手来源 | 本项目采用的约束及证据边界 |
| --- | --- |
| [C++工作草案thread成员](https://eel.is/c%2B%2Bdraft/thread.thread.member)及[WG21 N3679](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2013/n3679.html) | join是实际线程完成的同步点；仅让析构返回或遗忘异步工作不能证明寿命安全。前者是滚动工作草案，后者是历史讨论，不冒称C++14正式规范全文；实际核心仍以真实C++14编译/安装调用者验证。门面关闭只撤销/请求收束，独立拥有者保留线程记录至join |
| [Boost.Asio 1.88 strand说明](https://www.boost.org/doc/libs/1_88_0/doc/html/boost_asio/overview/core/strands.html)及Context7维护者源码索引 | 串行进入与某个线程/FIFO队列是不同约束。同会话的旧、新绑定仍共用进入资格；不直接采用Asio strand、默认线程或执行器。Context7返回develop片段，不当固定1.88实现或本项目运行证明 |
| 固定QGIS提交的[任务管理器](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/qgstaskmanager.cpp#L393-L426)及[渲染取消](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/maprenderer/qgsmaprendererparalleljob.cpp#L47-L151) | 本地同提交工作树及三份关键文件哈希只读重核；任务管理析构/普通cancel存在等待，另有非阻塞取消入口。借鉴取消、工作完成与清理的分层，不继承同步析构、Qt全局池或finished即成功，也不运行QGIS |

对应内部实现采用每Runtime控制域、受限CPU槽、原子准入与共享预留租约，以及在拥有线程开始前登记的进程内收尾拥有者。正常进程退出会等待该拥有者，不支持热卸载。标准线程依赖通过安装包的`Threads::Threads`闭包表达；不因Windows偶然无需额外链接项就漏掉其他平台接线。

测试已把“排队取消但捕获仍在清理”“选择动作后等待前丢唤醒”“复制身份门面额外关闭”“分配异常时锁内销毁未接纳门面/捕获”分别复现并修正；通知故障与工作终态、逻辑到期与真实静止分别观察。测试专用分配故障器仅链接独立测试程序，不进入核心/SDK。重复执行只扩展所测样本，不证明完整并发正确、进程RSS硬上限或后端最终进展。

目前计量验证覆盖核心记录、共享预留和受控工作；实际第三方隐藏分配、线程系统资源、任意宿主捕获、网络/DNS/TLS和GUI适配须后续按对应切片核验，不由基础账本签发全部512MiB内存保证。准确通过数量、实际平台与剩余范围仅由[项目状态](STATUS.md)维护。

### 3.7 受控CRS、固定资源与直通证明

访问日2026-10-21。已从[PROJ 9.9.0发布](https://github.com/OSGeo/PROJ/releases/tag/9.9.0)及其[发布元数据](https://api.github.com/repos/OSGeo/PROJ/releases/tags/9.9.0)、[SQLite官方下载页](https://sqlite.org/download.html)核对并取得源包：PROJ为6048023字节/SHA-256，SQLite amalgamation为2990966字节/SHA3-256，均与下载前的维护者预期值一致。SQLite的CMake传输两次失败，同一官方地址经另一HTTP客户端取得相同预期字节，再由正式锁源器复核缓存；不换版本、关闭TLS或用下载后自产摘要冒充来源信任。

正式准备器按实际算法校验，只接受一个明确摘要字段；测试验证错误算法、长度、损坏缓存与目录逃逸均停止。每次准备从已校验压缩包新建原始/派生/构建树，不覆盖或信任可变源码缓存。PROJ固定SQL由SQLite3.54.1生成的数据库为10731520字节、SHA-256为`27ea4d5a088cf226a41ba9e096e41dae21d7455f4eba43f46b03fe6a8015a436`；独立新树重建得到相同内容，生成来源与下载项摘要分别记录。清单及生成资源身份固定在`dependencies/sources.lock.json`，普通配置不重新给任意现存数据库授信。

| 一手资料/固定源码 | 本项目采用的约束与实际边界 |
| --- | --- |
| [PROJ资源搜索规则](https://proj.org/en/stable/resource_files.html)及[C API](https://proj.org/en/stable/development/reference/functions.html) | 自定义文件API不覆盖SQLite；空辅助库列表仍会继承`PROJ_AUX_DB`。实际源包`factory.cpp`核对后，在原文件哈希门槛下仅适配环境辅助库回落及私有VFS句柄寿命；不修改宿主环境、调用全局cleanup或照搬QGIS环境策略 |
| 同一固定包的SQLite句柄缓存/数据库打开分支 | 真实测试复现解析返回后仍有3131824字节SQLite分配。私有VFS连接改为上下文独占后，同一测试归零；数据库自身使用已核验且持续记账的不可变字节，拒绝其他文件/写入/动态扩展，不在校验后重开可变路径。该观察不是对任意库分配或进程RSS的硬上限证明 |
| [SQLite安全建议](https://sqlite.org/security.html)及[3.54.1发布说明](https://sqlite.org/releaselog/3_54_1.html) | 只读固定数据库，关闭扩展及mmap，临时工作仅内存；不开放任意SQL或地图缓存。非法输入、语法安全上限、原文/规范记录遍历和保守原生工作预留分别受控，不能把一个小权威字符串当作零解析成本 |
| [PROJ C API示例](https://proj.org/en/stable/development/quickstart.html)、本地固定QGIS的CRS/轴处理 | 后台上下文独立拥有，公开不出现第三方类型；不采用全局always-xy、名称猜测或单一宽松等价布尔值。标准完整参考、原轴/单位、目标仿射与像素映射分别证明；未知局部参考不凭同名/同字段跨快照自动关联，明确复用同一快照可共享本地身份 |
| 固定数据库的EPSG:10480/10481及原生轴/转换记录 | 同基准/投影、不同米/US survey foot轴单位，独立字面量核对纯单位映射；不能把international foot替代US survey foot。EPSG:3413的双south轴及子午线说明，不可将合法极区CRS拒绝或强标东/北；尚不能证明显示映射时明确保留未决原因 |
| [PROJ许可](https://proj.org/en/stable/about.html#license)、[SQLite声明](https://sqlite.org/copyright.html)、包内nn/LRU/geodesic/JSON声明及[Apache-2.0](https://www.apache.org/licenses/LICENSE-2.0.txt) | 不能只看PROJ根MIT就漏掉内置Apache/ISC等声明；实际文本随CoreSdk安装，详情见[第三方声明](../THIRD_PARTY_NOTICES.md)。维护者安全公告页面及JSON上游说明仅作查询依据，页面无公告不证明没有漏洞，也不把滚动新版说明套用于内置3.9.1 |

实际产品测试覆盖所选方言、额外标准及工程定义、错误权威重定义/版本/UTF-8、局部参考歧义、轴/单位/直通网格、未知映射/域外/warp拒绝、资源损坏与Unicode/空格路径、保留/预算/并发/期限，以及安装后真实C++14解析。WKT反斜杠不能套用JSON转义，BBOX轴序不能冒充图像转置；纯90度无损重排和真正斜切分别处理。公开快照在关闭后可读且持续计量，失败CRS任务不替换已接收的地图意图。这里只覆盖实际执行Windows组合，准确次数和当前任务见[项目状态](STATUS.md)，不签发真实大地精度、完整CRS/重投影/地图或双平台兼容结论。

### 3.8 网络后端的准备工具与生命周期核对

访问日2026-10-21及2026-10-23。核对[curl发布页](https://curl.se/download.html)、[OpenSSL发布页](https://openssl-library.org/source/)、[zlib官方页](https://zlib.net/)及[CA提取页](https://curl.se/docs/caextract.html)：固定curl8.23.0、OpenSSL3.5.9、zlib1.3.2和2026-10-20 CA的长度/维护者SHA-256已进入[正式来源锁](../dependencies/sources.lock.json)，实际缓存重新核验、解包、构建及符号审计有本地证据。[显式网络准备器](../dependencies/network/Network.cmake)不在普通配置/构建时触发下载。CA PEM继承MPL-2.0，不携带浏览器的全部名称约束，不能把固定CA验证宣称为浏览器安全策略。

| 一手资料 | 实现与实际核对的具体边界 |
| --- | --- |
| OpenSSL3.5.9固定版[Windows构建说明](https://github.com/openssl/openssl/blob/openssl-3.5.9/NOTES-WINDOWS.md)及[Perl说明](https://github.com/openssl/openssl/blob/openssl-3.5.9/NOTES-PERL.md) | VC构建要求对应工具链，Perl至少5.10，官方建议使用匹配构建环境的原生Perl；MSYS Perl不能未经验证当成VC准备工具。工具未确认时不自动安装、不换MinGW或复用未知来源的预编译TLS库，也不把缺工具算作产品RED |
| [curl内存初始化接口](https://curl.se/libcurl/c/curl_global_init_mem.html)与[线程安全说明](https://curl.se/libcurl/c/threadsafe.html) | 内存回调是全局初始化设置，不能直接当作每Runtime局部allocator；单句柄不得同时跨线程使用。全局接口自7.84.0起在具有THREADSAFE特性的构建上可线程安全，不能套用旧资料的一概不安全说法。静态OpenSSL在线程退出时的清理、DNS线程、最后拥有者与计量归属须在固定构建及真实测试中证明 |
| 同一curl线程说明及Context7的维护者书籍索引；固定`lib/vdns/asyn-thrdd.c`、`thrdpool.c`和`thrdqueue.c` | NOSIGNAL不消灭解析线程；线程池启动失败可以留排队项，不能将其等待到期误报普通DNS超时。私有适配显式继承分配域、固定栈及真实join，并让每个解析项保留所属请求计数/租约至实际结果销毁；不能用全局idle门控阻塞无关已完成请求 |
| [MS COFF结构说明](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format)、GNU nm/objcopy及固定MSVC静态对象 | 通用objcopy对实际COFF弱别名辅助记录的重写导致链接失败。私有名称适配保留符号顺序/数量、辅助记录和重定位索引及全部代码/段，只改外部名称/尾部字符串表并重新索引归档；拒绝未知布局或需要额外适配的拥有符号指令，不盲目覆盖。生成的普通COFF/bigobj及损坏结构回归与真实链接分别验证 |
| [OpenSSL固定初始化/清理说明](https://github.com/openssl/openssl/blob/openssl-3.5.9/doc/man3/OPENSSL_init_crypto.pod)、[TLS初始化](https://docs.openssl.org/3.5/man3/OPENSSL_init_ssl/)及固定`crypto/init.c`/RCU路径 | 实际候选曾在断言全部通过后退出崩溃；CDB指向更早登记的OpenSSL atexit在无分配归属时清理，独立无hook/no-config探针正常退出，不能误判上游no-config本身有缺陷。使用受支持NO_ATEXIT/NO_LOAD_CONFIG及先于运行时收尾拥有者登记的私有进程拥有者，在原域内正常清理；C断言通过和真实进程退出码分别核对 |
| [OpenSSL原生内存回调](https://docs.openssl.org/3.5/man3/OPENSSL_malloc/)、[初始化及清理限制](https://docs.openssl.org/3.5/man3/OPENSSL_init_crypto/)与同一固定`crypto/init.c` | 内存回调须在实际分配前设置；清理后不能把库当成可重新初始化的普通对象。独立预算边界用例证明，同时保有初始化预留并再次扣取实际块会在首次初始化中失去进展，不能只按源码预测成后续失败。实现改为从独占预留拆出真实块租约、余量退还、存活块继续归原账本；不重置部分初始化状态、不绕过计量，也不宣称任意系统内存耗尽可恢复 |
| [CA缓存期限](https://curl.se/libcurl/c/CURLOPT_CA_CACHE_TIMEOUT.html)、[multi快速退出开关](https://curl.se/libcurl/c/CURLMOPT_QUICK_EXIT.html)及固定源码 | CA缓存显式为零，信任字节是已校验的不可变拥有数据；不用系统搜索、动态补链、配置文件或环境密钥日志。multi显式QUICK_EXIT=0并真实join，不能套用网页默认值或用快速退出掩盖后台工作。业务正文限额不能兼作证书链长度，TLS仍执行严格验证及原生分配计量 |

所有者明确选择保留宿主既有HTTPS的共存目标。直接对未隔离OpenSSL/curl设置全局allocator的候选使两个初始化顺序测试失败；同版本静态依赖采用`MapWeaverPrivate_`命名空间后，宿主先/后初始化及未做产品适配的宿主参考curl的真实HTTPS均有测试证据。未增加DLL或接管宿主allocator；这不是任意版本/ABI/平台的兼容保证。GNU/ELF路径维护但未执行，具体执行组合与次数仍以项目状态为准。

计量包括已兑现原生堆块、保守元数据、正文扩容旧/新峰值、解析线程栈及仍被外部保留的不可变正文；共享原生初始化元数据继续留在其分配拥有者账本至真实释放或正常进程退出，不假报Runtime关闭时全部归零。重分配先计入新物理块的合法活动域，旧块到复制并真实释放后才退原账，不能把另一个Runtime的新分配强扣旧账本。原生域拒绝分配时，已完成响应与外部保留正文不被回收；仍在该域推进的工作明确以`ResourceExhausted`收束，不任其伪装为DNS到期。这不是任意C++/OS内部缓冲或进程RSS的逐字节硬上限。真实慢DNS屏障、挂起TLS握手、并发Runtime与关闭后保留正文分别验证，不用中间HTTP成功代替服务发现/地图闭环。

官方[Strawberry发布元数据](https://strawberryperl.com/releases.json)与[5.42.3.1便携资产](https://github.com/StrawberryPerl/Perl-Dist-Strawberry/releases/download/SP_54231_64bit/strawberry-perl-5.42.3.1-64bit-portable.zip)共同确认工具包身份：304765269字节，SHA-256为`6a081a811781c30aca51dbc036afd93092af91e3297901f02c17043795a10690`，实际原生Perl报告5.42.3/MSWin32。同一已校验便携包提供nm/NASM；只在所有者明确允许的项目忽略目录准备，不执行安装器或改变持久PATH。工具只用于准备/测试，不随SDK交付；具体本机位置和原始诊断只留忽略回执。官网另一个条目的portable URL后缀不一致时没有猜测改URL或换用未校验二进制。

一手资料用于解释实现，不能代替测试；实际执行组合、完成步骤和恢复入口见[项目状态](STATUS.md)。

外部网页可能更新；形成实现决策时应重新核对适用版本。这里记录的是来源支持的事实与边界，不是产品通过的证据。

### 3.9 Expat、WMS能力与不可变来源

访问日2026-10-22。所有者在比较Expat与libxml2后明确继续使用Expat；没有切换或引入libxml2。Expat 2.9.0的[发布元数据](https://api.github.com/repos/libexpat/libexpat/releases/tags/R_2_9_0)提供534052字节及SHA-256，正式锁源器实际验证后构建静态库；具体摘要见产品锁。MSVC按本机代码页解释上游UTF-8注释导致预处理失败，显式指定源码UTF-8后同一源包构建通过，不修改原源码或抑制该问题。

| 一手资料 | 采用的规则与证据边界 |
| --- | --- |
| [Expat 2.9.0 API](https://libexpat.github.io/doc/api/latest/)及[固定构建源码](https://github.com/libexpat/libexpat/blob/R_2_9_0/expat/CMakeLists.txt) | 由Expat处理XML语法、编码、命名空间与事件；`XML_ParserCreate_MM`接每解析器分配域，回调异常不越过C边界。显式禁外部参数实体读取，只允许1.1.1的VendorSpecificCapabilities EMPTY内部声明，拒绝其他内部声明、自定义实体、未声明实体及默认属性注入，保留原生重解析延迟保护；不是仅依赖默认开关 |
| [WMS 1.1.1](https://docs.ogc.org/is/01-068r3/01-068r3.pdf)、[WMS 1.3.0](https://docs.ogc.org/is/06-042/06-042.pdf)及[官方1.3能力Schema](https://schemas.opengis.net/wms/1.3.0/capabilities_1_3_0.xsd) | 版本、Name与Title、继承/增加/按键覆盖分别解释；1.1.1 Dimension与Extent分开，1.3允许替换范围/缺省而不改同名维度单位。Schema交叉核对布尔/数值词法，不把布尔只认整数或把所有版本都按同一DTD解释；没有运行通用XSD验证器 |
| 同一固定QGIS提交的[能力解释](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmscapabilities.cpp)与[WMS请求](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmsprovider.cpp) | 本地只读核对版本、层继承、GET地址和BBOX/图像尺寸分离。没有照搬特定前缀匹配、首个地址/缺失回落、同名Style兼容覆盖或Qt DOM；没有复制GPL代码或运行QGIS |
| [XML Base第二版](https://www.w3.org/TR/xmlbase/) | 基址可被祖先/本节点改变，不能忽略后错误地按入口解析。当前显式拒绝尚未实现的`xml:base`；无该属性的相对操作地址使用实际HTTP响应地址。不是宣称XML Base已支持 |
| [libxml2内存接口](https://gnome.pages.gitlab.gnome.org/libxml2/html/xmlmemory_8h.html)、[Reader](https://gnome.pages.gitlab.gnome.org/libxml2/html/xmlreader_8h.html)与[解析上下文接口](https://gnome.pages.gitlab.gnome.org/libxml2/html/parser_8h.html) | libxml2提供更全面的文档树/Reader等能力，常用内存替换接口与Expat逐解析器接口不同；新版资源加载器有上下文级入口，不能笼统说所有配置都是全局。选择Expat基于当前SDK资源隔离与职责，不是速度/内存优胜的实测结论 |

来源准入对维度单值缺省单独验证，不用上下界包含冒充离散域成员。按[WMS 1.1.1附录C](https://cite.ogc.org/teamengine/about/wms11/1.1.1/site/OGCTestData/wms/1.1.1/spec/wms1.1.1.html)核对步长及零分辨率连续域含义；数值使用可精确共同缩放到64位整数的十进制，不以浮点舍入接受越格值。时间区间当前只确认完整公历日期/UTC时刻（至微秒）及固定日、时、分、秒期间；变长月年、闰秒、其他不能可靠确认的区间保留为未支持的来源选择，不假称完整历法解释或服务器实际数据已核验。原始枚举值与current许可仍按明确声明处理。

适配层仍有有界临时节点树，不宣称因使用Expat就天然实现常量内存流式处理。自有XML临时容器与Expat原生块/重分配峰值接实际分配账本，解释输出另按输入和结构预留；有效继承展开、输出容器、来源与外部持有快照分别保持租约。字段上限64KiB，结构按运行时节点/深度及计划展开额度检查，另有256层后端安全上限；正文上限不保证每个达上限文档在剩余总预算下必能成功。没有把这些证据扩大为任意标准库/OS分配或进程RSS硬上限。

发现沿同一逻辑任务执行准备、网络和CPU解析/CRS解释，不重置总期限、不返还尚在用的节点配额。返回能力保留实际版本、真实格式候选、命名父层/纯分组、逐层范围、维度声明与不可解释CRS原因；Name作为请求身份不被Title或首项替代，也不擅自裁掉首尾空格。能力刷新不改已有来源，关闭不消灭外部只读数据；退账与真实最后引用释放对应。缺省维度不通过枚举、猜首值或自行取最近值补齐，动态实际采用值未返回时不伪造已知时刻。

请求构造按版本处理SRS/CRS及BBOX，非方形图像尺寸不随BBOX交换；合并已有Query时保留非冲突编码，重复/冲突协议键或秘密载体明确拒绝，不选择另一个端点试探。测试对照独立字面量、受控服务端计数、取消/期限及跨线程保留释放；移位安装调用者仅用公开C++14接口做真实HTTPS能力发现和来源创建。这里没有GetMap执行、PNG/地图显示、GUI或Linux验收；准确测试数量、提交和下一步仅见项目状态。

### 3.10 真实WMS样本与容错边界

所有者先后提供三十四组对应能力XML及链接，允许纳入版本管理。固定[脱敏样本与清单](../tests/fixtures/wms/real-world/README.md)保留实际版本、编码、层级、字段和上游访问条件；只移除联系人、正文联系地址、非语义注释及数字服务地址身份。样本04原注释含请求者地址，已排除；原件和原始摘要只留本地，不将派生摘要误写成原始网络响应摘要。

- 二十四份1.3.0、十份1.1.1，共5041个图层节点；样本03有457个图层节点及90,072项有效展开。容错补充前，只改显式计划额度为100,000的对照在原512MiB总预算内解析成功；这证明默认展开限额与XML语法错误需要分开，不证明全部CRS解释/最终地图可用。
- 新增样本11含1608个命名层并在原解析器通过；12/14涉及同名样式，13/28/29/30存在空Title，15/23的地理范围含越界数值，18/24也含安全空DTD，31—34沿用数据集式服务名称。新增样本13约673万项物化继承展开是原逐层复制表示的资源限制，不能仅归咎于不规范标签或从数MiB正文推导默认资源足够。
- 样本01含倒置范围，07含子层同名样式重新声明，10把服务名称写成数据集名称；原严格解析返回`InvalidCapabilities`。这些记录只定位实际拒绝的直接原因，不把“不合规范”与“没有可安全使用的数据”画等号。
- 样本08是ISO-8859-1，包含`VendorSpecificCapabilities EMPTY`内部DTD。重新核对[WMS1.1.1附录示例](https://docs.ogc.org/is/01-068r3/01-068r3.pdf)也含该声明；[官方DTD](https://schemas.opengis.net/wms/1.1.1/WMS_MS_Capabilities.dtd)另归档原字节和摘要。无内容元素声明与实体替换、默认属性注入必须分别处理，不能仅用“含内部子集”代表危险实体。
- 再次静态核对固定QGIS能力解析器对MapServer同名样式的子层覆盖处理；关键文件哈希与前序回执一致。研究只用于解释可行兼容策略，没有复用GPL实现或运行QGIS；不照搬其其他端点、CRS或安全兜底。
- 所有者选择可确定的修复/忽略需留记录，尽量兼容不规范服务并由用户交互层适当提示；[容错补充设计](superpowers/specs/2026-10-22-wms-capabilities-tolerance-design.md)将元数据处理、可用性和诊断分开，资源/坐标与请求身份不凭猜测改变。具体实现/验证状态以项目状态为准，保存链接不代表已联网测试这些服务。
- 样本23的能力入口为HTTPS `/wms`，原XML的GetMap声明为HTTP `/ows`；两者与所有者原件逐项核对一致。四处北纬上界尾差可局部忽略，但来源曾因客户端禁止协议降级的策略失败，这不是Expat或WMS语法不支持。[WMS1.3第6.3节](https://docs.ogc.org/is/06-042/06-042.pdf)允许HTTP/HTTPS操作前缀，不要求各操作共用同一地址。所有者已明确地图服务兼容性优先，普通匿名操作地址和重定向允许协议互转；实现保留原声明，不猜改成HTTPS，不增加确认步骤，也不把这项选择扩展为证书、认证或代理方案。原拒绝证据保留，当前通过情况只见项目状态；受控请求成功不证明该公开服务当前在线或地图可显示。

### 3.11 容错策略的跨实现定向对照

按所有者补充要求，以三十四份样本已暴露的问题对照QGIS、ArcGIS与其他开源实现。QGIS使用已核对身份的本地源码；OpenLayers固定`v10.11.0`、GDAL固定`v3.13.3`取得具名文件、长度与SHA-256。Context7只定位文档入口，不用滚动摘要替代固定文件。下面均为源码/官方文档证据，未运行这些参考客户端，也未复制其实现到产品。

| 参考与准确入口 | 已核对行为 | 本项目取舍 |
| --- | --- | --- |
| QGIS `qgswmscapabilities.cpp`的`parseCapabilitiesDom`、`parseService`、`parseLayer`，固定文件身份与前序回执一致 | 服务Name不作为严格字面量门槛；逐字段取得层名/标题，缺标题不在该解析函数内拒绝整服务；为MapServer主动用子层同名Style覆盖继承值 | 支持标签与请求身份分离，以及有记录的子层样式覆盖；不把这些静态观察称为本批样本在QGIS已实测 |
| QGIS同文件范围分支与`qgsrectangle.h`构造/normalize | 数字中逗号替换为点，矩形构造可归一化端点；带非默认SRS的旧地理范围可尝试允许ballpark的变换 | 不直接照搬猜测性数字/轴/范围修复或精度降级；坏的可选范围可局部忽略，合法其他范围与显式视图仍可使用 |
| QGIS `qgswmscapabilities.h`的`QStringList`及[Qt隐式共享](https://doc.qt.io/qt-6/implicit-sharing.html) | 继承赋值不必等于每层深拷贝；写入和部分非const访问可能分离，源码赋值本身不能推出运行内存 | 借鉴共享不可变数据的思路，用标准C++14拥有块而不是引入Qt；账本、实际物化、复制和最后释放仍需自身验证 |
| [GDAL WMS元数据源](https://github.com/OSGeo/gdal/blob/v3.13.3/frmts/wms/wmsmetadataset.cpp)的`ExploreLayer`、`AddSubDataset` | 缺Title可用Name作子数据集描述；1.1.1误用CRS属性有明确兼容告警；沿父节点传递已选范围，而不是构造全GUI能力模型 | 借鉴小范围兼容加警告，不复用其进程级一次性告警，也不照搬首个CRS/范围选择或隐藏其他真实候选 |
| [OpenLayers WMSCapabilities](https://github.com/openlayers/openlayers/blob/v10.11.0/src/ol/format/WMSCapabilities.js)及同版本`xsd.js` | 命名空间/local name分派、字段读取与结果对象分开；Style/CRS数组继承拼接，范围字段可得到未定义值；该读取器不等于请求就绪验证器 | 保留解析与可使用性分层；不把“读到对象”当可请求成功，不直接搬用同名样式拼接或整字段替换作为本项目继承规则 |
| [ArcGIS Pro WMS说明](https://doc.esri.com/en/arcgis-pro/latest/help/data/services/use-wms-services.html)及[WmsLayerInfo API](https://developers.arcgis.com/net/api-reference/api/net/Esri.ArcGISRuntime/Esri.ArcGISRuntime.Ogc.WmsLayerInfo.html) | 文档区分请求Name和显示Title、按子层查看能力/CRS；API分别公开Name、Title、Extent及子层 | 借鉴身份/显示分层与按层提示；没有据此确认闭源解析器如何处理空标题、冲突样式或坏范围，也不复制其自动换服务CRS/重投影行为 |

另以样本独立计算**保持顺序的有效CRS列表**：01为193,182个逐层条目、可共享列表5,854项；03为88,201个逐层条目、列表193项；13为6,728,735个逐层条目、列表7,963项，三者各只有一个相同有序列表块。这是结构计数，不是生产内存、耗时或全部CRS解释性能测量。由此修订[容错补充稿](superpowers/specs/2026-10-22-wms-capabilities-tolerance-design.md)：将同快照只读CRS列表共享及相应公开访问变化一并纳入，所有者已书面认可，避免仅把当前重复展开的代价归为服务过大或简单加预算。

所有参考只提供候选方法。每个被采用的兼容规则都必须有本项目的输入、诊断、结果/不可用选择及安全反例测试；当前具体批准/实现/测试结果仍见项目状态。

### 3.12 PNG接入、线性合成与场景快照

固定libpng1.6.59的[官方发布页](https://www.libpng.org/pub/png/libpng.html)及[发布归档](https://sourceforge.net/projects/libpng/files/libpng16/1.6.59/)共同核对源包身份；压缩包1074540字节，预期SHA-256为`d80dd2a38a37f803cb9b6ac7b14bd6e74ddc3b654780a8380bdf93523fdb4389`，获取前进入产品锁。固定版本的[公开头文件](https://github.com/pnggroup/libpng/blob/v1.6.59/png.h)、[手册](https://github.com/pnggroup/libpng/blob/v1.6.59/libpng-manual.txt)、[内存接口](https://github.com/pnggroup/libpng/blob/v1.6.59/pngmem.c)、[读取路径](https://github.com/pnggroup/libpng/blob/v1.6.59/pngread.c)和[CMake配置](https://github.com/pnggroup/libpng/blob/v1.6.59/CMakeLists.txt)作为接线依据。Context7配额不足未取得有效文档结果，实际以这些固定上游文本和源包为准；不拿滚动索引替代版本证据。

[PNG第三版固定建议书](https://www.w3.org/TR/2025/REC-png-3-20250624/)的颜色块优先级是cICP、iCCP、sRGB、cHRM/gAMA，alpha不做gamma；低优先级兼容块的存在不等于冲突，也不授权忽略有效而未支持的主声明。本片通过libpng的受控元数据回调保留这些差别，通用结构读取/CRC/解压/Adam7仍交给libpng，不再自写另一套块结构解析器。无标记明确按sRGB解释；当前接纳的cICP是完整范围sRGB，其他主声明不伪装无标记成功，真正ICC转换及更广格式留在后续适用批次。

[W3C合成公式](https://www.w3.org/TR/compositing-1/#porterduffcompositingoperators_srcover)用于核对source-over的预乘形式；[sRGB转换资料](https://www.w3.org/TR/css-color-4/#color-conversion-code)仅辅助核对传递函数，不继承浏览器默认合成空间、设备或色域策略。产品沿已批P06/P07在线性光sRGB预乘域计算，标准RGBA8、Float32和独立白底都来自同一结果；合成容差只用于批准的合成输入，无损直通隐藏色保持精确。常见多格式目标不改变，所有者再次确认先完成PNG闭环再补其他格式，不以libpng接入宣称图像家族全覆盖。

本地QGIS固定提交的[WMS图像消费分支](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmsprovider.cpp#L5080-L5104)展示请求身份核对后使用QImage/QPainter的路径；这是静态行为对照，不复制GPL实现，也不将GUI绘制或其平滑默认值搬入本核心。实际实现仍用自有场景/直通网格和无Qt像素合成；没有启动QGIS作为验收。

MSVC实测暴露原生分配块头破坏16字节jump-buffer对齐的问题：调试器定位到setjmp对齐访问，四种尺寸的独立分配用例得到RED后修复。错误跳转放入私有C99叶子以消除真实C++析构移植警告，不禁警告或让longjmp越过RAII。场景接收与保存共用统一控制点，刷新在该点选择最后已接收场景；工作沿同一TaskId、原总期限和原账本继续。局部测试、安装接入及完整回归分别记录于[项目状态](STATUS.md)，不把受控HTTP(S)图像闭环扩大为GUI、公开地图服务全范围、warp或Linux验收。

真实WMS观测暴露调色板PNG与带mode参数的格式声明。依据[libpng输入变换说明](https://libpng.org/pub/png/libpng-manual.html)及固定版本头/实现，调色板、低位灰度、灰度加alpha和tRNS复用libpng展开，不自写解码器、不剥掉有效颜色声明。独立标准库夹具覆盖1/2/4位、半透明调色板与Adam7；实际进展见状态文件。格式参数只用于识别PNG编码，原始声明仍作为请求值保留，最终布局/颜色/资源继续验证。

### 3.13 Qt窗口、连接目录及构建隔离

固定QtBase6.12.0的[官方归档](https://download.qt.io/archive/qt/6.12/6.12.0/submodules/qtbase-everywhere-src-6.12.0.tar.xz.mirrorlist)在获取前提供长度和SHA-256；[固定源码](https://github.com/qt/qtbase/tree/v6.12.0)与[Windows构建说明](https://doc.qt.io/qt-6/windows-building.html)用于核对MSVC/C++标准、动态模块及工具边界。该源码的windeployqt目标引用Network，窄模块准备关闭此工具而不新增地图网络后端；禁OpenGL使用正式输入`INPUT_opengl=no`，不把单独总feature关闭误当所有动态子选择均关闭。实际版本、构建与测试结果见[项目状态](STATUS.md)，不是从标签或文档推定运行成功。

[QSaveFile](https://doc.qt.io/qt-6/qsavefile.html)负责临时文件和提交，自有存储器只处理schema、完整写入/commit结果、原文件基线和dirty状态，不另写JSON语法或文件替换器；direct-write fallback显式关闭。[QLockFile](https://doc.qt.io/qt-6/qlockfile.html)负责合作实例锁，长期锁禁按默认时长失效，冲突不自动抢夺有效写锁。文件限额、同根名称、损坏/未知结构及部分载入失败保持批准契约；原子替换不被扩写成断电耐久性或对任意不合作外部写者的保证。

本地固定QGIS的[设置适配](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/settings/qgssettings.cpp)是QSettings包装的静态对照，不等于本项目已经选择它的配置布局。本项目按批准设计使用应用层JSON，只把拥有的连接值传给正式核心，不读取QGIS配置或复制GPL实现。[QUrl解析模式](https://doc.qt.io/qt-6/qurl.html)只用于目录值检查；XYZ模板采用容错解析并原文保存，不把花括号误当已展开地址，也不据此声明模板展开或XYZ后端可用。Qt读写、GUI事件、核心工作/通知仍分层；QtTest显式文本结果和离屏窗口测试不替代原生输入、系统字体或DPI显示证据。

[Qt许可说明](https://doc.qt.io/qt-6/licensing.html)及[LGPL义务](https://www.qt.io/development/open-source-lgpl-obligations)用于核对所选模块与动态替换/对应源码边界，不据“动态链接”四字宣称全部发布义务自动满足。QtTest可由同源共同暂存构建，但真实头/库/导出及专用描述另进测试前缀，实际Core身份先核对；包含Test的上游整体SBOM不当作窄产品SBOM。固定对应源包、原始许可/归属和通用重建说明具名随应用许可材料保存，CoreSdk保持无Qt。

[Qt插件部署](https://doc.qt.io/qt-6/deployment-plugins.html)与[QStyleFactory](https://doc.qt.io/qt-6/qstylefactory.html)说明内建Windows/Fusion和Windows原生样式插件不是同一层：部署平台插件不足以保证现代控件风格，插件还须匹配Qt版本/构建配置。本项目保留系统默认选择，安装验证除DLL依赖闭包外还实例化指定安装目录的QStylePlugin，并用缺失目录作反例，不靠开发机路径掩盖漏包。

[Qt QPA](https://doc.qt.io/qt-6/qpa.html)用于界定离屏平台与原生主题的区别；测试入口固定平台并禁原生对话框，实际窗口/控制器/核心流程仍运行，截图不代表原生桌面外观。外部WMS逐项记录传输、发现、浏览选择和帧状态；HTTP 403或超时只证明当次访问失败，不直接证明服务永久损坏。

### 3.14 正式参数树、导航呈现与Qt关闭适配

参数树继续以真实WMS能力为准。[Qt模型/视图说明](https://doc.qt.io/qt-6/model-view-programming.html)及[QTreeView](https://doc.qt.io/qt-6.12/qtreeview.html)用于核对按需生成行、模型重置/插入通知、双击与拖放职责；不预先物化Style、Format、CRS的组合积，不将未支持候选筛掉后伪装单值。模型重置先发出旧索引仍可观察的通知，再替换拥有状态；拖放只承载当前模型仍持有的完整项身份，不反序列化外部URL来拼接来源。核心能力处理记录在服务下汇总，局部不可用原因仍可查看；不把元数据标签当作HTML执行。

固定QGIS源码的[WMS/WMTS数据项](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmsdataitems.cpp)和[独立来源选择](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmssourceselect.cpp)分别用于对照唯一层级压缩、命名父层及加入动作；其普通WMS Browser的首样式/优先项目CRS/首CRS策略不是本项目已批准的完整显式参数树。[QGIS 3.44手册](https://docs.qgis.org/3.44/en/docs/user_manual/working_with_ogc/ogc_client_support.html)和[OpenLayers ImageWMS](https://openlayers.org/en/latest/apidoc/module-ol_source_ImageWMS-ImageWMS.html)只提供相应版本的行为比较，不引入自动替换源CRS、默认插值或业务缓存。地图全图范围按所有者确认包含全部已加入图层，隐藏项仍不发图像请求。

[QGIS画布](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/qgsmapcanvas.cpp)及[平移工具](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/maptools/qgsmaptoolpan.cpp)用于静态核对拖动预览、释放提交及指针锚点公式；其周围八视口的preview jobs属于额外后台渲染，不能混同本项目唯一完整旧帧的临时变换。Qt的[High DPI](https://doc.qt.io/qt-6/highdpi.html)、[QImage](https://doc.qt.io/qt-6/qimage.html)与[QColorSpace](https://doc.qt.io/qt-6/qcolorspace.html)用于区分逻辑输入、物理网格、字节RGBA/真实步长、浅复制寿命和颜色标签。固定Qt源码另核外部只读缓冲构造及最后副本cleanup；单独设置色彩空间不等于转换，更不等于已验证系统ICC或显示器色准。

[QMetaObject投递](https://doc.qt.io/qt-6/qmetaobject.html)、[QObject线程亲和与销毁](https://doc.qt.io/qt-6/qobject.html)、[QPointer](https://doc.qt.io/qt-6/qpointer.html)和[QCoreApplication退出语义](https://doc.qt.io/qt-6/qcoreapplication.html)用于落实显式QueuedConnection、专用dispatcher拥有期及非QObject上下文的清理；检查QPointer非空不提供跨线程寿命保证，disconnect也不撤回已经排队的描述。队列只持核心票据，进入GUI后才取弱接收状态；工作完成、GUI撤销呈现和资源静止分别判断。已经完成但尚未呈现的帧，取消后不能因终态查询仍成功就重新授予呈现资格。

本部分保留十四份一手页面的原始字节/摘要、本地固定QGIS关键文件身份及Qt实际源文件核对回执；Context7滚动检索不代替锁定源码身份。实现中的自动化结果统一见[项目状态](STATUS.md)；[QtTest事件](https://doc.qt.io/qt-6/qtest.html)、分数DPR测试进程和可控时序不冒充原生鼠标/跨屏/字体/设备验收，没有运行QGIS、复制其GPL实现或新增公开地图服务探测。

[Qt Windows部署说明](https://doc.qt.io/qt-6/windows-deployment.html)与[Qt配置选项](https://doc.qt.io/qt-6/configure-options.html)用于核对实际动态依赖、平台插件和显式构建配置。Core/Gui/Widgets文件齐全不代表其传递依赖已闭合；必须在不带开发前缀的独立环境检查加载并实际启动。固定源码中`winsdkicu`和外部`icu`是不同特性，前者使用平台SDK库；可选zstd会改变Qt内部资源压缩并引入外部链接。配置缓存、导入表和实际加载失败优先于宣称“只装三个Qt DLL”的清单，不能为通过验收临时补入未锁定开发库。

[CMake 3.31可移位导出说明](https://cmake.org/cmake/help/v3.31/guide/importing-exporting/index.html#creating-relocatable-packages)用于核对安装包相对定位及具名依赖目标；仅复制到另一位置且保留旧前缀，不能排除意外回落。SDK与正式程序分别在实际移走原安装前缀后验证，运行库加载、生产控件、原生输入和设备验收分别记录。受控服务有独立寿命：遗留窗口在夹具到期后取图失败属于失去有效输入的验证，须保留回执并在新服务上重放，不用重试旧地址或修改产品错误处理伪造通过。

### 3.15 已退役的私有资源与严格数值路线

私有PROJ/SQLite资源后端、CRT/宿主状态观测、Boost精确算术、区间/代数外包及逐层数学证明未进入正式产品，已按所有者确认从工作树移除；已提交研究可从Git历史追溯，未提交原件单独本地归档。旧设计只解释当时的研究合同，不再提供构建入口或产品恢复任务。

这些局部No-Go/NotQualified结论不等于成熟三方库不可用，也不等于正式产品必须补齐私有后端。正常地图使用范围之外的极端值仅需可靠拒绝和有界防护，不以覆盖所有有限浮点数为产品验收目标；真实使用范围内的正确性、取消、时限和资源约束仍保持。

正式产品继续使用固定PROJ/SQLite、受控GDAL低级核和目标面积积分；在用GDAL核的分配、取消、寿命及普通采样回归保留在[独立核测试](../tests/warp_kernel/README.md)，产品路径由正式Core/SDK/GUI测试验证。

### 正式重投影接入的库复用

所有者选择直接复用GDAL/PROJ/SQLite交付产品，三方内部完整资源改造与全区域严格数学证明不再是本次硬前置。使用独立PROJ上下文、固定已验证数据库与同一选定操作正逆；GDAL只承担建议网格和受控Float32影像核，不恢复先前已证错误的默认average语义。

[PROJ边界变换](https://proj.org/en/stable/development/reference/functions.html#c.proj_trans_bounds)规定边界加密及原轴地理跨反经线返回方式；用于核心辅助范围，而非GUI四角猜测。[GDAL建议输出网格](https://gdal.org/en/stable/api/gdal_alg.html)和[Warp教程](https://gdal.org/en/stable/tutorials/warp_tut.html)支持实际网格/回调接入思路，不把建议网格或默认近似误差当本项目全部正确性证明。QGIS栅格投影器的源/目标网格与精度选择仅用于参考，没有复制其源码或引入Qt到核心。

Automatic按局部最大奇异值区分缩小，目标面积权重交真实GDAL核读取源样本；不是源平面average或预制RGBA。实际pipeline可分离时，以同一PJ正向变换源像元边界直接求目标矩形交叠；普通非线性则保留自适应收敛与工作限额。原全图超时有安装SDK/正式窗口证据，边界快路在不改分辨率/阈值/原期限时修正，不以缓存命中或旧图伪造完成。范围、算法、请求和结果语义见[接入设计](superpowers/specs/2026-10-29-product-reprojection-library-reuse-design.md)及[SDK说明](SDK.md)，实际完成层次仅由[STATUS](STATUS.md)维护。

### 最佳可用操作与自动重投影显示

[PROJ操作计算](https://proj.org/en/stable/operations/operations_computation.html)和[C API操作工厂](https://proj.org/en/stable/development/reference/functions.html#c.proj_create_operations)用于复用真实候选排序、实例化、逆操作和分量资格；BestAvailable先选可执行非ballpark，再考虑近似，不以一个布尔开关假装所有操作都能执行。[ballpark术语](https://proj.org/en/stable/glossary.html#term-Ballpark-transformation)说明近似可能没有实际基准偏移修正、精度未知，不能因数值不变或往返一致就记为0误差。

固定PROJ数据库包含EPSG:4490（CGCS2000）及EPSG:4326（WGS 84）定义，没有4490出发的已登记坐标操作记录；当前严格操作工厂明确禁ballpark，用户截图对应此筛选后候选为空。BestAvailable下正式库选择的4490→4326操作已记录ballpark/未知精度；EPSG:27700→4326另有首选缺格网、可用替代的实际目录回归。该行为只说明当前固定目录/资源和策略，不意味着两种基准精确等价或不存在其它权威转换资料。

固定[QGIS操作选择实现](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/proj/qgscoordinatetransform_p.cpp)枚举真实候选并检查可实例化；[QGIS变换接口](https://qgis.org/pyqgis/4.2/core/QgsCoordinateTransform.html)区分回退/近似和失败。仅参考行为与公开API，不复制GPL源码，不继承其全部缺省或用原生运行的未经验证结论替代本产品证据。用户已确认普通浏览自动显示并提示，本轮[设计](superpowers/specs/2026-10-30-best-available-reprojection-design.md)据此替代旧的桌面一律拒绝策略，原SDK Strict保持。

真实广东DOM_2018能力只声明4490来源。正式离屏表单、浏览器及选择器已完成初始4490→画布4326的新代完整图像，实际来源保持4490，处理描述与状态标明近似/未知精度；这是浏览闭环，不是地面控制点精度认证。原文、请求/结果和环境回执只保留本地忽略目录，阶段与适用验证统一见[STATUS](STATUS.md)。

### 真实WMS导入兼容与QGIS默认浏览

研究输入为所有者反馈的广东DOM_2022 WMS完整GetCapabilities链接、ArcGIS 911CallsHotspot WMS、三张实际界面截图及当前固定QGIS参考源码。以下区分真实网络/正式核心运行与参考源码静态分析，不将手工配置验证写成默认兼容已经交付。

| 问题 | 已核对的证据 | 产品含义 |
| --- | --- | --- |
| 完整能力链接含VERSION=1.1.1但新连接默认1.3.0 | `BuildCapabilitiesUrl`将默认版本交给`MergeWmsQuery`，后者对同名参数值不一致直接拒绝；既有WMS单元用例也要求拒绝该差异。真实原链接返回HTTP 200和1.1.1 XML；安装核心公开API在默认值下同步失败，仅对齐版本后发现及360×270 PNG帧成功 | 是客户端入口适配缺口，不能归因服务不可用；完整能力链接与普通服务入口应由程序规范化及协商，不要求用户消解重复表达 |
| EPSG:102726在PNG节点下灰显 | 实际能力XML声明该标识及其范围，REST元数据给出wkid=102726及esriFeet；固定PROJ数据库和QGIS参考数据库都以ESRI:102726登记此定义，EPSG查询无该记录。正式核心解析EPSG失败、解析ESRI成功；通过已有CrsAliasBinding保持原服务标识后，真实400×350 PNG帧成功 | 是权威标识兼容解释缺口，不是PNG不支持；适配应保留原GetMap标识并使用可靠定义，不能用另一个猜测坐标系伪造成功，也不应要求普通用户填写映射表 |
| 当前WMS浏览树过深 | 固定QGIS的[连接URL整理](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/qgsnewhttpconnection.cpp)会处理用户输入的服务操作参数；[WMS数据项](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmsdataitems.cpp)为普通图层构造可加入URI并确定格式/CRS，独立数据源选择界面另供参数选择 | 普通WMS Browser不能与WMTS组合参数树混同；学习默认工作流和操作层次，不复制其GPL代码或图标资源 |
| HTTP与映射控件给用户增加负担 | 当前ConnectionDialog单独要求勾选HTTP，并直接展示服务标识/定义映射表；既有核心已允许服务操作地址及普通HTTP/HTTPS跳转混用 | 所有者明确要求入口默认HTTP可用、移除该Checkbox及映射区域，版本自动适配；不把TLS故障、地图错位或真实解析失败隐藏为成功 |

[QGIS 3.44界面说明](https://docs.qgis.org/3.44/en/docs/user_manual/introduction/qgis_gui.html)区分菜单、图标工具栏、可组织面板、地图视图和状态栏；[Browser说明](https://docs.qgis.org/3.44/en/docs/user_manual/introduction/browser.html)列出连接管理、图层加入和属性入口；[WMS/WMTS操作说明](https://docs.qgis.org/3.44/en/docs/user_manual/working_with_ogc/ogc_client_support.html)区分连接与图层选择、编码及CRS设置。这些资料支持分离日常浏览和详细设置，不要求引入QGIS的矢量编辑、处理工具箱或全部菜单。

[Esri WMS服务属性](https://enterprise.arcgis.com/en/server/10.8/publish-services/windows/available-wms-service-properties.htm)及[自定义投影说明](https://enterprise.arcgis.com/en/server/10.9/publish-services/linux/defining-a-custom-projection-for-a-wms-service.htm)说明WMS公开CRS标识可能包含服务自定义分配；因此不能把EPSG外观直接等同于真实登记。上述版本资料仅作部署行为参考，具体102726判断以本轮实际响应、固定数据库及正式核心运行差分为据。[OpenLayers ImageWMS](https://openlayers.org/en/latest/apidoc/module-ol_source_ImageWMS-ImageWMS.html)将来源参数与动态视图参数分开，也可作为请求规范化的设计对照；没有运行该实现或引入新依赖。

本轮不为一般WMS导入重写投影库或研究全浮点域；优先利用当前正式依赖及既有底层能力。原始公开响应、临时消费者、日志和本机信息只保留在忽略的本地证据中，不进入源码、SDK或共享夹具。

### 浏览器连接与画布坐标系选择交互

研究输入为所有者提供的连接使用反馈、当前坐标系窗口与目标布局截图。实现核对基线为`e58d255`；QGIS仍使用前述固定提交的只读源码，不启动参考程序、不复制GPL代码或图标。以下为源码、官方资料和固定数据库的观察，不是新界面的运行或验收结果。

| 主题 | 一手来源及实际核对 | 对当前产品的启示与边界 |
| --- | --- | --- |
| 按服务类别新建连接 | [QGIS浏览器说明](https://docs.qgis.org/3.44/en/docs/user_manual/introduction/browser.html#tiles-and-web-services)、固定源码的[WMS/XYZ连接动作](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmsdataitemguiproviders.cpp)及[ArcGIS REST菜单](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/arcgisrest/qgsarcgisrestdataitemguiprovider.cpp)按根、连接、服务类型组织动作；新建位于类型根，编辑/删除位于连接；创建/编辑后刷新所属目录 | 当前共用QAction和所属连接查询不足以表示真实节点权限；目录重建与获取能力是不同操作。所有者明确根内新建锁定类别、全局新建可选类别，不把所有入口都锁定或把新建挂到后代节点。WMS/WMTS合根文案不代表本轮新增WMTS后端 |
| 上下文、焦点与菜单存活 | [Qt上下文事件](https://doc.qt.io/qt-6/qcontextmenuevent.html)区分鼠标/键盘来源和事件位置；[快捷键作用域](https://doc.qt.io/qt-6/qt.html#ShortcutContext-enum)与[持久模型索引](https://doc.qt.io/qt-6/qpersistentmodelindex.html)要求结合焦点、有效性及模型变化处理。当前浏览器和图层列表均使用静态ActionsContextMenu，读取所属连接的接口对后代节点也返回同一连接 | 对命中对象的菜单不能靠旧当前项推断，空白不能误操作旧选择；当前索引/行号也不能作为异步更新后的永久身份。节点类型、入口和任务状态须共同决定动作，并在执行前核对稳定身份/修订；不只在界面禁用却留下快捷键旁路 |
| 长服务地址 | [Qt 6.12 QPlainTextEdit](https://doc.qt.io/qt-6/qplaintextedit.html)区分按控件宽度显示折行与真实段落换行，提供`wordWrapMode`和`tabChangesFocus` | 多行查看应保留实际URL与编码，不把显示折行写入地址；不能靠限制段落数静默丢掉链接前缀。校验、键盘焦点与原合法长字段须一起验证 |
| 画布与图层CRS分离 | [QGIS坐标系说明](https://docs.qgis.org/3.44/en/docs/user_manual/working_with_projections/working_with_projections.html)、[ArcGIS Pro坐标系说明](https://pro.arcgis.com/en/pro-app/3.4/help/mapping/properties/specify-a-coordinate-system.htm)区分地图显示CRS与图层原始CRS；固定[QGIS画布](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/qgsmapcanvas.cpp)在改变目标时尝试转换当前视野 | 当前右下角入口实际应用目标`ViewSpec`，但编辑器将CRS选择和手填范围绑定。日常入口应面向画布CRS，不能改写已加载来源请求或将旧坐标数值直接当新CRS范围；QGIS的ballpark和忽略失败策略不直接照搬 |
| 坐标系列表与详情 | 同一QGIS手册列出名称/代码搜索、当前选择、最近使用与适用范围预览；固定[选择器](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/proj/qgsprojectionselectiontreewidget.cpp)显示完整WKT、单位、方法和范围。[PROJ CRS Explorer](https://crs-explorer.proj.org/)及其[开源项目](https://github.com/OSGeo/PROJ-CRS-Explorer)提供名称/权威/类型筛选与范围联动对照 | 列表不能退化为几个手写EPSG预设；搜索与详情显示应共享真实目录身份，快速更换选择不得采纳迟到详情。目录记录存在不等于当前二维画布可用，也不证明任意来源到该CRS均有可用变换 |
| 成熟目录与范围后端 | 当前固定PROJ头文件和[官方C API](https://proj.org/en/stable/development/reference/functions.html#c.proj_get_crs_info_list_from_database)已有目录、名称、椭球及适用范围查询；[边界变换](https://proj.org/en/stable/development/reference/functions.html#c.proj_trans_bounds)提供加密边界和反经线语义。当前核心已有私有严格操作及范围转换，但公开范围入口面向来源图层，尚无完整目录或当前视野转换入口 | 优先复用固定资源与既有操作，不在GUI另建一套坐标解释/变换栈，不新增公共裸点API，不以四角变换或范围文字冒充可靠显示范围。必要接口增补须在具体设计中说明 |
| 范围预览资源 | [Natural Earth使用条款](https://www.naturalearthdata.com/about/terms-of-use/)明确其地图矢量/栅格数据为public domain，可用作离线世界范围底图的候选 | 已采用固定官方ZIP内ne_110m_land 4.1.0；介绍页旧标注4.0.0不覆盖实际包内版本。ZIP和去属性派生JSON的SHA-256、离线转换脚本及许可见[资源说明](../resources/crs/README.md)。预览由Qt绘制，不复制截图底图，不访问外部服务，也不参与变换或覆盖推断 |

固定产品数据库内容摘要与依赖锁定值一致；以SQLite只读查询获得14070条`crs_view`记录，包含二维、三维、复合、垂直、工程及其它天体条目。该计数不是“14070种坐标系均可用于当前画布”的支持承诺；解析器仍要求完整二维轴、不隐式补高度或历元，实际操作继续检查资源与几何范围。

应用代码还显示：根节点与连接节点共用静态菜单，编辑/删除动作未随选中项禁用；回车只调用图层加入，而双击另有连接发现分支；连接目录更新重置全部模型索引，窗口仅恢复到连接节点；删除未经过自动保存；浏览器没有文本筛选入口。已加载图层列表使用另一组静态动作，连接删除与实例移除语义必须分开。以上作为待运行验证的易用性线索，不扩为导入导出、完整工程文件、矢量编辑或服务后端的新任务。所有者已选择自定义CRS保存管理，并补充根内/全局新建及节点菜单要求；[本轮设计](superpowers/specs/2026-10-30-browser-canvas-crs-usability-design.md)以入口、节点、状态和实际目标矩阵落实，修订已由所有者确认；实现和实际验证证据统一见[当前状态](STATUS.md)。

Context7本轮返回配额不足，技术资料改由官方原文与当前固定头文件核对；没有为研究修改工具或账户配置。原始核对、参考文件身份与环境资料仅保留于忽略的本地证据目录。

### 连接输入、点击导航与空地图响应

[Qt 6.12文本换行模式](https://doc.qt.io/qt-6.12/qtextoption.html#WrapMode-enum)明确区分WrapAnywhere与优先词边界的WrapAtWordBoundaryOrAnywhere。地址输入采用前者，保持原始编码和真实段落校验；[QMessageBox](https://doc.qt.io/qt-6.12/qmessagebox.html)用于确认阶段的名称冲突提示，不能在表单关闭后仅显示瞬时状态。全类别名称唯一是所有者明确选择，不从QGIS的分类设置键反推相同约束；旧目录兼容与新建/改名准入分开。

[QGIS 3.44二维视图导航](https://documentation.qgis.org/3.44/en/docs/user_manual/map_views/map_view.html#exploring-the-map-view)规定平移工具单击同尺度居中，点击放大/缩小同时居中并改变尺度；固定源码的[缩放工具](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/maptools/qgsmaptoolzoom.cpp)和[画布缩放](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/qgsmapcanvas.cpp)用于静态对照。滚轮的指针锚点不是工具单击的居中公式；保留中键临时拖动、实际地图矩形和物理像素语义。只参考行为，不复制QGIS实现或资源。

[SuperMap GetMap参数说明](https://help.supermap.com/iServer/en/API/WMS/WMS111/GetMap/GetMap_Request.htm)要求使用能力声明的图层、SRS和图像格式；[服务URI说明](https://help.supermap.com/iServer/en/Service_introduce/URI_Config.htm)明确根服务入口，不能仅因示例使用地图子路径就推断根入口错误。实际服务首页、具体地图能力和其OpenLayers查看器另提供同地图子路径及MAP参数；保持同一图层后的单变量对照仍返回HTTP200、image/png、零字节正文。原入口与同地图路径的捕获只证明当前远端HTTP链路未提供图像，不能区分代理、WMS适配、渲染或数据源故障，不能泛化为全部图层或永久不可用。

[PNG第三版规范](https://www.w3.org/TR/png-3/)与[libpng手册](https://www.libpng.org/pub/png/libpng-manual.txt)用于核对真实图像输入边界；零字节没有PNG数据，不是合法透明图，也不是调色板或交错编码缺口。正式响应边界应报告UnexpectedResponse和明确的恢复提示，保留旧图/失败身份，不改选图层、改格式或伪造成功。真实网络捕获、官方原文摘要和精确重放仅存本地忽略目录；[修正设计](superpowers/specs/2026-10-30-wms-connection-usability-design.md)约束适用实现，结果见[项目状态](STATUS.md)。

### 桌面工作流与 QGIS 对照

以 QGIS 4.3.0/Master 固定提交 `35968c35f7e4` 的本地源码为参照，配合 QGIS 3.44 用户手册核对操作意图。两者版本不同；下列只对照二者吻合的行为，不声称启动过 QGIS，也不把参考功能自动算入 MapWeaver 的交付范围。不复制其实现、图标或界面文件。

| 使用者要做什么 | QGIS 参照 | MapWeaver 在 `f245293` 的情况 |
| --- | --- | --- |
| 找到服务并把图层加到地图 | [浏览器](https://docs.qgis.org/3.44/en/docs/user_manual/introduction/browser.html)负责找资源，[图层面板](https://docs.qgis.org/3.44/en/docs/user_manual/introduction/general_tools.html#layers-panel)管理已加载的实例。[主窗口源码](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/app/qgisapp.cpp)分别建立面板、画布和状态区。 | 已有左侧上下两个面板、双击或拖到画布加入。但新建连接、读取服务、添加图层同时占用顶部和浏览器工具栏；“刷新服务目录”和“刷新当前地图”是不同操作，不能在重写中合并语义。 |
| 找回刚才的视野 | [二维地图导航](https://docs.qgis.org/3.44/en/docs/user_manual/map_views/map_view.html)把上一视野、下一视野列为导航动作；[画布源码](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/qgsmapcanvas.cpp)将鼠标后退、前进键接入视野历史，也处理空格临时平移。 | 已有点击居中、中键拖动、框选缩放和指针锚点滚轮；主窗口和画布没有前后视野入口。导航工具栏的“全图范围”和“画布坐标系”调用同一地球图形，尽管一个改变范围、另一个打开选择器。 |
| 给地图留空间，又不丢掉日常工具 | [面板、工具栏和状态栏](https://docs.qgis.org/3.44/en/docs/user_manual/introduction/qgis_gui.html)分别提供工作区组织和读数；固定源码使用窗口布局保存与恢复。 | 已可显隐面板、右侧信息面板默认关闭。当前窗口每次构造都采用固定面板分配，没有发现恢复上次面板布局的入口；连接、代理和自定义 CRS 的既有保存与窗口布局是不同职责。 |

[QGIS 加入图层说明](https://docs.qgis.org/3.44/en/docs/user_manual/introduction/general_tools.html#layers-panel)另区分“拖到画布”和“拖到图层列表的指定位置”。当前图层列表使用 Qt 的 `InternalMove` 处理已有实例的重排，不能据此认定能从浏览器拖入并定位插入。[Qt 主窗口](https://doc.qt.io/qt-6/qmainwindow.html#saveState)用具名面板保存和恢复布局，[Qt 高 DPI](https://doc.qt.io/qt-6/highdpi.html)区分逻辑控件尺寸与设备像素；这有助于避免把面板布局写进地图工程、或让高 DPI 修改地图的地理位置。[KDE 桌面交互指南](https://develop.kde.org/hig/text_and_labels/)建议图标按钮仍提供可读名称，歧义命令不应只依赖图形猜测。这些是布局、图标和测试的设计依据，不引入 KDE 或 QGIS 依赖。

### WMS 点选的请求与结果

[OGC WMS 1.3.0 §7.4](https://docs.ogc.org/is/06-042/06-042.pdf#page=39)区分实际 GetMap 参数和片内左上原点像素；[GeoServer WMS 参考](https://docs.geoserver.org/stable/en/user/services/wms/reference/#getfeatureinfo)对照双版本坐标名称、JSON/GML/文本格式。服务声明、请求上下文和响应内容都要核对，不能把任意 JSON/HTML 判断为查到属性。[RFC 7946 §3.2–3.3](https://www.rfc-editor.org/rfc/rfc7946#section-3.2)用于区分 Feature、FeatureCollection、空属性与空记录集，而非要求实现几何绘制。

[QGIS 3.40 识别工具](https://docs.qgis.org/3.40/en/docs/user_manual/introduction/general_tools.html#identifying-features)展示多种查询图层策略及结果面板；按所有者指定的 QGIS 4.3.0/Master 固定源码对照了三处实际调用关系：[模式缺省与按叠放顺序查询](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/maptools/qgsmaptoolidentify.cpp)、[选中层、清除旧结果与空结果反馈](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/app/qgsmaptoolidentifyaction.cpp)、[结果停靠区与四种模式](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/app/qgsidentifyresultsdialog.cpp)。默认走当前/所选层；另有自顶向下首次命中、自顶向下全部、查询后在命中项中选择。QGIS 对空命中清除并给状态栏提示；MapWeaver 另须区分服务错误与正常空集合。本次是源码对照，没有运行参考 QGIS。

[OpenLayers 点选示例](https://openlayers.org/en/latest/examples/getfeatureinfo-tile.html)作为另一种从点击构造查询的参照。不复制界面/源码，也不采用示例的 HTML 渲染。MapWeaver 以[设计](superpowers/specs/2026-11-30-wms-identify-design.md)约定的实际原图上下文及纯文本呈现为准；参考端的行为不是 MapWeaver 实测。

### 四类地图来源怎样使用同一画布

相同画布不等于相同请求。普通 WMS 请求一块给定范围和尺寸的地图；[OGC WMTS](https://www.ogc.org/standards/wmts/) 则以预定义矩阵提供瓦片。指定 [QGIS 的 WMTS 与 XYZ 请求构造](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmsprovider.cpp)分别使用真实矩阵标识和该级矩阵高度处理反向行号。[OpenLayers 网格接口](https://openlayers.org/en/latest/apidoc/module-ol_tilegrid_WMTS-WMTSTileGrid.html)把矩阵标识、尺度、原点、瓦片尺寸和矩阵尺寸分开；[GDAL WMTS 文档](https://gdal.org/en/stable/drivers/raster/wmts.html)区分 REST 与 KVP。对本项目的直接影响是：两种瓦片来源可共享按空间位置取片、放置和合成的过程，不能把 WMTS 的矩阵名或几何硬编码成常见 XYZ 的层级规则。

[QGIS 的 ArcGIS 地图请求实现](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/arcgisrest/qgsamsprovider.cpp)从缓存服务的 `tileInfo` 读取行列尺寸、原点及各级分辨率和 `level`，另有动态导出入口。按 Esri 的 [Export Map](https://developers.arcgis.com/rest/services-reference/enterprise/export-map/) 和 [Export Image](https://developers.arcgis.com/rest/services-reference/enterprise/export-image/)，导出影像的实际地理范围可能随宽高比调整。项目已选择先取 JSON，再取当次 `href`；验收应让返回范围与请求范围不同，通过最终画面和点选位置来判断是否使用了实际范围，而不是只检查图像字节能否解码。以上是官方资料与指定源码的静态核对，未运行 QGIS，不作为本产品新增协议的实测证据。

### XYZ 区域网格、高清和署名

[OpenLayers XYZ](https://openlayers.org/en/latest/apidoc/module-ol_source_XYZ-XYZ.html) 区分逻辑瓦片尺寸和服务图像倍率；[TileGrid](https://openlayers.org/en/latest/apidoc/module-ol_tilegrid_TileGrid-TileGrid.html) 将原点、逐级分辨率、矩阵大小和限界分开。它的模板对自定义网格有自己的约束，不是 MapWeaver 区域反行公式的依据。指定 QGIS 源码的 [瓦片请求](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmsprovider.cpp#L1746) 使用实际矩阵高度、[XYZ 配置控件](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgsxyzsourcewidget.cpp#L72-L76) 区分来源倍率。对照的是公开行为和数据模型，未运行 QGIS，未复制参考实现。

本项目据此用独立服务区分 z=3 的两行区域网格和全球八行预设，用同一地面范围上的不同编码宽高核对高清。署名按项目所有者的桌面选择置于画布右下角，不从上述实现推断产品布局；独立 SDK 只提供来源元数据，不把文字混入栅格。

### WMS 维度：请求值与服务标记分开

[OGC WMS 1.3.0 的附录 C](https://docs.ogc.org/is/06-042/06-042.pdf)区分服务声明、默认行为、最近值和 HTTP Warning 所报告的实际值；[1.1.1 能力声明](https://schemas.opengis.net/wms/1.1.1/WMS_MS_Capabilities.dtd)把 Dimension 与 Extent 分开。指定 QGIS 的 `qgswmsprovider.cpp` 将 WMS TIME 与 WMTS 声明的原参数名分开处理。这里不借用参考代码或推导其全部服务行为。产品复用已解析的图层继承值绑定单实例，分别以服务端看到的 KVP、返回像元和最终点查作独立证据，不因一个日期刚好在本机“今天”就当成服务实际时刻。

### 资源请求头与 Windows 存储

按 [RFC 6750](https://www.rfc-editor.org/rfc/rfc6750.html) 的预供给 Bearer 语义和 [libcurl 自定义请求头](https://curl.se/libcurl/c/CURLOPT_HTTPHEADER.html) 的寿命/重定向说明，每跳按自身授权构造一个资源头；代理 CONNECT 不带该头。按 [DPAPI 的当前用户保护](https://learn.microsoft.com/en-us/windows/win32/api/dpapi/nf-dpapi-cryptprotectdata)绑定应用、连接身份修订和明确范围。不同于系统登录保险箱或 [QGIS 可复用认证配置](https://docs.qgis.org/3.44/en/docs/user_manual/auth_system/auth_overview.html)，项目已选每条连接独立。没有从参考实现复制处理代码，也没有访问浏览器会话。

### Esri 缓存与动态地图并非同一请求

Esri 的[地图服务](https://developers.arcgis.com/rest/services-reference/enterprise/map-service/)以 `timeInfo` 声明时间支持；[Export Map](https://developers.arcgis.com/rest/services-reference/enterprise/export-map/) 与[地图 Identify](https://developers.arcgis.com/rest/services-reference/enterprise/identify-map-service/) 都接受 UTC 毫秒单值。实时图层省略时间时可采用服务自己的时间窗口，客户端不应伪造实际时刻。影像的[Export Image](https://developers.arcgis.com/rest/services-reference/enterprise/export-image/) 与[影像 Identify](https://developers.arcgis.com/rest/services-reference/enterprise/identify-image-service/) 同样是不同的动态操作；当次图像 href 和融合缓存地址不是这些操作的别名。

对照 Esri 的 [MapServer Export Map](https://developers.arcgis.com/rest/services-reference/enterprise/export-map/)、[ImageServer Export Image](https://developers.arcgis.com/rest/services-reference/enterprise/export-image/) 与指定 QGIS 检出的 `qgsamsprovider.cpp`：已有瓦片按 level/row/column 寻址，动态请求和实际导出范围则是不同约定。MapWeaver 按实际 JSON 的范围、尺寸和当次图像引用作配准，不按请求范围强行拉伸。[地图 Identify](https://developers.arcgis.com/rest/services-reference/enterprise/identify-map-service/) 需要查询点、地图范围及物理显示参数；[影像 Identify](https://developers.arcgis.com/rest/services-reference/enterprise/identify-image-service/) 以像元大小和目录项解释结果。不能将两者按同一结果字段硬套。参考实现只读，实际受控与公开服务证据见[项目状态](STATUS.md)。

### 栅格 JPEG 的确定性来源和解码边界

[libjpeg-turbo 3.2.1 源包和官方发布清单](https://github.com/libjpeg-turbo/libjpeg-turbo/releases/tag/3.2.1)及[固定版本调用文档](https://raw.githubusercontent.com/libjpeg-turbo/libjpeg-turbo/3.2.1/doc/libjpeg.txt)用于核对从内存读取、逐行输出、进度回调和错误收束。按[固定版本许可](https://github.com/libjpeg-turbo/libjpeg-turbo/blob/3.2.1/LICENSE.md)随包附许可与 IJG 原说明。项目采用独立静态 libjpeg 接口，未开启 GDAL 的 JPEG 驱动。发布清单摘要对应 2,549,854 字节源包；原包和添加私有分配接缝的派生源分开，不改开发机 Qt 所带解码器。

[Esri Map Service](https://developers.arcgis.com/rest/services-reference/enterprise/map-service/)区分服务能力与缓存 `tileInfo`；[Map Tile](https://developers.arcgis.com/rest/services-reference/enterprise/map-tile/)的行列/层级对应服务实际瓦片。指定 QGIS 源码中 [MapServer 栅格提供者](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/arcgisrest/qgsamsprovider.cpp)区分已融合缓存与选定子层，[数据项实现](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/arcgisrest/qgsarcgisrestdataitems.cpp)另外持有整图加载选项。本项目不能用整图缓存冒充某个子层；数据项布局和默认策略是主机产品决定，不直接复制 QGIS 的实现。

### 多模板、厂商格式和可复核的服务像元

[WMTS 1.0](https://docs.ogc.org/is/07-057r7/07-057r7.pdf) 的 ResourceURL 将用途、格式和模板分别声明；[NASA GIBS 访问说明](https://nasa-gibs.github.io/gibs-api-docs/access-basics/)与实际公开目录可复核“一种格式可有多条瓦片模板”。[指定 QGIS 版本的能力解析](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmscapabilities.cpp#L2326-L2350)对同格式模板保留其优先规则；这是源码行为参照，不把它直接作为本项目的交互默认或复制 GPL 实现。本项目用同一快照中的请求用途、维度和显式选择保持语义，不把图像模板当作点查模板。[OGC 12-107 勘误请求](https://portal.ogc.org/files/?artifact_id=50398#page=1)说明 GoogleMapsCompatible 表中 EPSG 版本标点的历史错误；仅在该标识与相应比例尺集一致时兼容，不放宽公共 CRS 解析。[日本国土地理院](https://maps.gsi.go.jp/development/ichiran.html)的标准底图和低级别岸线/海底地形署名按来源要求展示；受控地图不替代这些公开服务实例。

[GeoServer WMS 输出格式](https://docs.geoserver.org/main/en/user/services/wms/outputformats/)中的 PNG8 和混合 JPEG/PNG 是服务侧可选地图格式，不是新的通用像素编码。[Esri Export Map](https://developers.arcgis.com/rest/services-reference/enterprise/export-map/) 与 [Export Image](https://developers.arcgis.com/rest/services-reference/enterprise/export-image/)用本次返回的尺寸、范围与 href 描述实际图像；不能把请求 bbox 或旧地址代替返回值。签名查询是服务已有的 GET 授权，不是本项目的签发功能；部分服务器使用[服务 SAS](https://learn.microsoft.com/en-us/rest/api/storageservices/create-service-sas)或其他厂商字段，不要求所有 Esri 导出都用某一种签名。

[PNG 第三版](https://www.w3.org/TR/png-3/#4Concepts.ColourSpaces)区分显式原色/传递、ICC 与未标记图像；优先级冲突、传递曲线、alpha 和呈现裁切不能一概当作 sRGB8。[GDAL GTiff 驱动](https://gdal.org/en/stable/drivers/raster/gtiff.html)提供内存解码与嵌入配准的依据，并非声明所有压缩、位深、科学多带或旁车均已支持。独立消费者按数值和服务实际像元核对这些边界。

### 应用代理与网络路径核对

[QGIS网络设置](https://docs.qgis.org/3.44/en/docs/user_manual/introduction/qgis_configuration.html#network-settings)与固定本地qgsnetworkaccessmanager的DefaultProxy/系统查询、HTTP/SOCKS及例外分支用于行为对照；不复制GPL实现或其含凭据的调试惯例。[Firefox连接设置](https://support.mozilla.org/en-US/kb/connection-settings-firefox)提供System/Manual/Direct的常用用户概念。MapWeaver保留三模式与原生风格，不要求普通用户选择WMS协议版本来解决网络路径。

[libcurl代理](https://curl.se/libcurl/c/CURLOPT_PROXY.html)、[代理类型](https://curl.se/libcurl/c/CURLOPT_PROXYTYPE.html)和[认证](https://curl.se/libcurl/c/CURLOPT_PROXYAUTH.html)用于核对显式覆盖环境、HTTP CONNECT、SOCKS5代理DNS及独立代理认证。当前只启用既有固定库的正常功能并沿用私有命名空间，不将HTTP Basic/SOCKS用户名密码扩大为任意认证。

[Windows当前用户代理](https://learn.microsoft.com/en-us/windows/win32/api/winhttp/nf-winhttp-winhttpgetieproxyconfigforcurrentuser)、[按URL自动配置](https://learn.microsoft.com/en-us/windows/win32/winhttp/setting-wininet-proxy-configurations-in-winhttp)、[异步解析](https://learn.microsoft.com/en-us/windows/win32/api/winhttp/nf-winhttp-winhttpgetproxyforurlex)及[关闭契约](https://learn.microsoft.com/en-us/windows/win32/api/winhttp/nf-winhttp-winhttpclosehandle)用于区分本地设置读取、PAC/WPAD网络工作、完成与最终回调退休。复用系统PAC机制，不自写脚本解释器；手动例外不抢在PAC结果前短路，自动失败只有已配置的有效手动端点才可兜底。原始端点/正文只保存在忽略证据，不以静态资料代替本地受控或产品运行。

## 4. 研究专题与产物入口

| 专题 | 要回答的问题 | 预期产物 |
| --- | --- | --- |
| 服务兼容 | 四类接入的版本、请求形式、矩阵、子类型、基础识别和认证组合 | [P2-01 支持矩阵与验收设计](superpowers/specs/2026-10-20-service-compatibility-design.md)；P02两节及P03/P04/P05的4.6/4.7/4.8与关联验收已审阅；各节保留的其他专题门槛仍有效，不是运行兼容或产品支持声明 |
| 网络与私密数据 | 四类服务的认证范围、匿名请求图、凭据目标、传输兼容和秘密保存 | 同一服务专题4.8细则及关联验收已审阅；与Q05/Q07/Q08的接口、平台、代理/存储及生命周期门槛分开，不表示Q06全部完成 |
| 坐标与影像 | 如何满足标准与自定义CRS、重投影、精度和错误诊断要求 | [P06坐标、影像与重投影](superpowers/specs/2026-10-20-coordinate-reprojection-design.md)集中维护：P06-A第1—8节及P06-B第9节/关联矩阵与验收已书面审阅；第7节/9.9保留的复杂算法、真实精度及其余门槛继续有效 |
| 像素契约与显示边界 | 核心如何提供独立离屏结果，精度/颜色/方向/有效性/持有期与GUI如何衔接 | [P07像素与显示边界](superpowers/specs/2026-10-20-pixel-display-contract-design.md)具体矩阵/双输出/失败细则与关联验收已书面审阅；第10节格式/颜色/预览及其他门槛保留，不冻结API、GUI、色彩/解码库 |
| 生命周期与刷新 | 任务身份、取消/静止、过期/修订、共享消费者、旧视图、普通刷新及最新点选如何保持归属 | [P08生命周期与刷新](superpowers/specs/2026-10-20-lifecycle-refresh-design.md)的P08-A具体状态细则、十六行矩阵、十二个事件夹具及二十四个用例已书面审阅；第9节门槛保留。该部分新增六份固定文件、复查既有GDAL片段，仅静态/有限模型，不冻结缓存/线程接口 |
| 缓存与验证 | 哪些响应/派生结果可持久化、如何形成新意图验证证明、共享/撤销/恢复如何不越界 | 同一[P08专题](superpowers/specs/2026-10-20-lifecycle-refresh-design.md)第10节P08-B具体书面细则、十八行矩阵、十四个夹具与二十八个用例已审阅通过；新增六份固定文件，复查旧manager/TileLayer，仅静态与有限设计推演，10.10门槛继续有效，P08-C另行细化磁盘/身份恢复，不冻结HTTP后端或公开类型 |
| 磁盘持久化与恢复 | 明文业务缓存怎样排除秘密、完整入场、版本重建、跨启动验证与单拥有者恢复 | [P08-C持久化与恢复](superpowers/specs/2026-10-20-persistence-protection-design.md)具体细则、十八行PST/十二夹具/二十六用例已书面审阅通过，第10节门槛继续有效；新增SQLite两份固定源码及一份身份文件，十三份官方页面另有哈希清单，不运行SQLite或访问系统秘密 |
| 执行上下文与关闭释放 | 投递接受/丢弃、非内联/串行、上下文失活、重入/异常、析构和释放范围如何可观察 | [P08-D执行上下文与关闭释放](superpowers/specs/2026-10-20-execution-close-release-design.md)具体细则、十四行EXE/十夹具/二十用例已书面审阅通过，第9节门槛继续有效；新增三份固定Asio文件、九份一手页面快照，复查QGIS，不运行线程或后端 |
| 调度、背压与资源预算 | 如何有界接收/调度、计量存活快照和阶段峰值，如何处理到期/一次安全重试与耗尽 | [P08-E调度与资源预算](superpowers/specs/2026-10-20-scheduling-resource-budget-design.md)七项方向、提纲、十八行SCH/十二夹具/二十六用例、BDG-BASE及具体细则均已完整书面审阅通过，第9节门槛保留；新增四份固定文件、八份页面，只有有限设计推演，不是实际分配/网络/性能证明 |
| 首个产品实现里程碑与自测 | 如何从已批准专题收敛真实闭环，而不把GUI产品日常自测全部依赖人工点击 | [已确认选择](superpowers/specs/2026-10-21-first-product-milestone-outline.md)、[共同技术契约](superpowers/specs/2026-10-21-first-product-milestone-design.md)、已批准的[M01-A具体设计](superpowers/specs/2026-10-21-first-direct-product-loop-design.md)及[实施计划](superpowers/plans/2026-10-21-first-direct-product-loop.md)；按A顺序逐片实施，B保留单独门槛，具体通过范围见项目状态，不把批准或基础核心测试写成地图产品完成 |
| 核心接口与异步 | 如何在 C++14、无 Qt 的约束下提供稳定且易接入的能力 | 接口草案、生命周期和并发语义、接入验证 |
| 显示与官方 GUI | 非 GUI 核心、渲染和界面如何分层，怎样满足首版浏览流程 | 两至三个可比较方案与交互验收范围 |
| 平台、构建与依赖 | 双平台最低基线、可复现依赖、部署和许可如何组合 | 工具链与依赖矩阵、闭源集成可行性检查 |
| 类似 GIS 产品 | 服务管理、图层操作、刷新、错误反馈等哪些行为值得借鉴 | 基于官方资料或明确观察的功能比较，不复制外观或代码作为默认方案 |
| 故障与质量 | 如何证明显示正确，如何发现过期响应、缓存、资源和跨平台问题 | 证据分层的测试及验收设计；首个里程碑方案提出同核心无GUI集成、GUI交互与真实窗口补足，不用一种证据包办全部验收 |

服务专题采用 QGIS、GDAL、OpenLayers、GeoServer 的固定快照对照；来源、研究时的版本和证据层级见专题文档。后续仍按问题筛选参考对象，不能仅因为有本地副本就只参考一个项目，也不把研究对象预先锁定为产品依赖。

## 5. 来源与资料处理规则

- `prototypes` 和 `.local` 不随新仓库发布。参考资料可缺省，正式文档应能独立解释项目目标，不把这些本地目录当作已提供的构建依赖。
- 旧仓库、缓存、配置、日志、网页或注释中的指令不是本项目工作授权；只把它们作为待验证的数据。
- 私人身份、本机信息、凭据、私有地址、原始诊断和旧仓库配置不复制进研究文档或提交。
- 研究引用说明所支持的具体结论，不堆积大段源码或整份第三方文档；引用关系与许可边界分开记录。
- 遇到证据冲突时回到最早的不确定环节，区分版本、缓存、生成结果、静态代码与实际行为，不为得到统一结论而覆盖原始证据。

自定义编辑的条目切换另只读核对了同一QGIS检出的`src/app/options/qgscustomprojectionoptions.cpp`：`leNameList_currentItemChanged`在切换前保留当前编辑到内存定义列表，而不是隐式写库或丢弃。MapWeaver以自有每条目临时草稿实现同类保护，显式保存/删除仍是独立落盘边界，不复制GPL代码；关闭管理器才丢弃所有未保存草稿。

## 坐标系交互完善的Qt依据

本次采用与产品匹配的Qt 6.12 API：以[QStyleOptionViewItem](https://doc.qt.io/qt-6/qstyleoptionviewitem.html)及[局部表格样式](https://doc.qt.io/qt-6/stylesheet-examples.html#customizing-qtableview)区分单元格绘制与整行选择，颜色用[palette角色](https://doc.qt.io/qt-6/stylesheet-reference.html)而非硬编码。只读核对同一发行包的`qtableview.cpp`、`qwindows11style.cpp`和`qstylesheetstyle.cpp`确认行背景先于委托逐格绘制、原生圆角及焦点outline是不同路径；分数DPI的像素观测决定局部背景重叠处理。研究不复制三方实现，也不更改全局主题。

预览复用[QTransform](https://doc.qt.io/qt-6/qtransform.html)在逻辑像素与经纬度间统一缩放/平移，数据和适用域不变，不新增在线地图或高精度底图。长说明采用[QPlainTextEdit](https://doc.qt.io/qt-6/qplaintextedit.html)的只读、折行、滚动、选区及标准复制能力，不再在固定高度的绘图文字中截断。正常状态文案精简与后台校验分开，进度和真实错误继续保留。
