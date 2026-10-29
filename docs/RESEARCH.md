# MapWeaver 参考研究

## 1. 研究方法

研究以[项目章程](PROJECT_CHARTER.md)和[需求基线](REQUIREMENTS.md)为边界，先提出需要回答的问题，再选择参考对象；不以“通读一个大型项目”或“找到相似类名”代替结论。

每项研究记录问题、来源、版本或提交、证据类型、可借鉴点、限制及需要所有者决定的事项。先证明一条具体行为或数据路径，再扩展相邻问题；仅有源码或 README 时明确标为静态线索，不宣称已经运行验证。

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
| 同文件，`QgsWMSItemBase::createUri()`、`QgsWMSLayerItem`、`QgsWMSLayerCollectionItem` | 普通WMS Browser保留真实图层层级，可请求的命名父层与纯分组不同；并非所有加载参数逐级树选。该路径取首个样式/空缺省，CRS倾向项目CRS否则首个，格式按连接设置/能力候选；3.44的格式选择位置和策略不同，不能笼统称各版完全相同。主人明确要求的WMS参数树是MapWeaver适配要求，不照搬自动策略 |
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

本项目按所有者明确选择省略单值参数层级，借鉴WMTS Browser压缩无歧义分支的交互；省略层级不等于遗漏实际加载参数，完整来源摘要仍须包含这些唯一值，不以M01仅支持某格式为由隐藏其他真实候选。针对本地与4.2.0七份对应文件逐行对照，数据项树/URI、Source Select参数读取、Browser MIME等本次关注逻辑一致；所见差异是能力下载安全阈值参数，不据此扩大成全仓行为一致。四份固定版本数据项文件和六份4.2补充源码另有忽略的字节/长度/哈希清单，本地文件有独立只读状态/关键哈希快照。研究不复制其GPL实现进入本项目自有MIT源码。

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

### 3.13 Qt窗口、连接目录及构建隔离

固定QtBase6.12.0的[官方归档](https://download.qt.io/archive/qt/6.12/6.12.0/submodules/qtbase-everywhere-src-6.12.0.tar.xz.mirrorlist)在获取前提供长度和SHA-256；[固定源码](https://github.com/qt/qtbase/tree/v6.12.0)与[Windows构建说明](https://doc.qt.io/qt-6/windows-building.html)用于核对MSVC/C++标准、动态模块及工具边界。该源码的windeployqt目标引用Network，窄模块准备关闭此工具而不新增地图网络后端；禁OpenGL使用正式输入`INPUT_opengl=no`，不把单独总feature关闭误当所有动态子选择均关闭。实际版本、构建与测试结果见[项目状态](STATUS.md)，不是从标签或文档推定运行成功。

[QSaveFile](https://doc.qt.io/qt-6/qsavefile.html)负责临时文件和提交，自有存储器只处理schema、完整写入/commit结果、原文件基线和dirty状态，不另写JSON语法或文件替换器；direct-write fallback显式关闭。[QLockFile](https://doc.qt.io/qt-6/qlockfile.html)负责合作实例锁，长期锁禁按默认时长失效，冲突不自动抢夺有效写锁。文件限额、同根名称、损坏/未知结构及部分载入失败保持批准契约；原子替换不被扩写成断电耐久性或对任意不合作外部写者的保证。

本地固定QGIS的[设置适配](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/settings/qgssettings.cpp)是QSettings包装的静态对照，不等于本项目已经选择它的配置布局。本项目按批准设计使用应用层JSON，只把拥有的连接值传给正式核心，不读取QGIS配置或复制GPL实现。[QUrl解析模式](https://doc.qt.io/qt-6/qurl.html)只用于目录值检查；XYZ模板采用容错解析并原文保存，不把花括号误当已展开地址，也不据此声明模板展开或XYZ后端可用。Qt读写、GUI事件、核心工作/通知仍分层；QtTest显式文本结果和离屏窗口测试不替代原生输入、系统字体或DPI显示证据。

[Qt许可说明](https://doc.qt.io/qt-6/licensing.html)及[LGPL义务](https://www.qt.io/development/open-source-lgpl-obligations)用于核对所选模块与动态替换/对应源码边界，不据“动态链接”四字宣称全部发布义务自动满足。QtTest可由同源共同暂存构建，但真实头/库/导出及专用描述另进测试前缀，实际Core身份先核对；包含Test的上游整体SBOM不当作窄产品SBOM。固定对应源包、原始许可/归属和通用重建说明具名随应用许可材料保存，CoreSdk保持无Qt。

### 3.14 正式参数树、导航呈现与Qt关闭适配

参数树继续以真实WMS能力为准。[Qt模型/视图说明](https://doc.qt.io/qt-6/model-view-programming.html)及[QTreeView](https://doc.qt.io/qt-6.12/qtreeview.html)用于核对按需生成行、模型重置/插入通知、双击与拖放职责；不预先物化Style、Format、CRS的组合积，不将未支持候选筛掉后伪装单值。模型重置先发出旧索引仍可观察的通知，再替换拥有状态；拖放只承载当前模型仍持有的完整项身份，不反序列化外部URL来拼接来源。核心能力处理记录在服务下汇总，局部不可用原因仍可查看；不把元数据标签当作HTML执行。

固定QGIS源码的[WMS/WMTS数据项](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmsdataitems.cpp)和[独立来源选择](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/providers/wms/qgswmssourceselect.cpp)分别用于对照唯一层级压缩、命名父层及加入动作；其普通WMS Browser的首样式/优先项目CRS/首CRS策略不是本项目已批准的完整显式参数树。[QGIS 3.44手册](https://docs.qgis.org/3.44/en/docs/user_manual/working_with_ogc/ogc_client_support.html)和[OpenLayers ImageWMS](https://openlayers.org/en/latest/apidoc/module-ol_source_ImageWMS-ImageWMS.html)只提供相应版本的行为比较，不引入自动替换源CRS、默认插值或业务缓存。地图全图范围按所有者确认包含全部已加入图层，隐藏项仍不发图像请求。

[QGIS画布](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/qgsmapcanvas.cpp)及[平移工具](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/gui/maptools/qgsmaptoolpan.cpp)用于静态核对拖动预览、释放提交及指针锚点公式；其周围八视口的preview jobs属于额外后台渲染，不能混同本项目唯一完整旧帧的临时变换。Qt的[High DPI](https://doc.qt.io/qt-6/highdpi.html)、[QImage](https://doc.qt.io/qt-6/qimage.html)与[QColorSpace](https://doc.qt.io/qt-6/qcolorspace.html)用于区分逻辑输入、物理网格、字节RGBA/真实步长、浅复制寿命和颜色标签。固定Qt源码另核外部只读缓冲构造及最后副本cleanup；单独设置色彩空间不等于转换，更不等于已验证系统ICC或显示器色准。

[QMetaObject投递](https://doc.qt.io/qt-6/qmetaobject.html)、[QObject线程亲和与销毁](https://doc.qt.io/qt-6/qobject.html)、[QPointer](https://doc.qt.io/qt-6/qpointer.html)和[QCoreApplication退出语义](https://doc.qt.io/qt-6/qcoreapplication.html)用于落实显式QueuedConnection、专用dispatcher拥有期及非QObject上下文的清理；检查QPointer非空不提供跨线程寿命保证，disconnect也不撤回已经排队的描述。队列只持核心票据，进入GUI后才取弱接收状态；工作完成、GUI撤销呈现和资源静止分别判断。已经完成但尚未呈现的帧，取消后不能因终态查询仍成功就重新授予呈现资格。

本部分保留十四份一手页面的原始字节/摘要、本地固定QGIS关键文件身份及Qt实际源文件核对回执；Context7滚动检索不代替锁定源码身份。实现中的自动化结果统一见[项目状态](STATUS.md)；[QtTest事件](https://doc.qt.io/qt-6/qtest.html)、分数DPR测试进程和可控时序不冒充原生鼠标/跨屏/字体/设备验收，没有运行QGIS、复制其GPL实现或新增公开地图服务探测。

[Qt Windows部署说明](https://doc.qt.io/qt-6/windows-deployment.html)与[Qt配置选项](https://doc.qt.io/qt-6/configure-options.html)用于核对实际动态依赖、平台插件和显式构建配置。Core/Gui/Widgets文件齐全不代表其传递依赖已闭合；必须在不带开发前缀的独立环境检查加载并实际启动。固定源码中`winsdkicu`和外部`icu`是不同特性，前者使用平台SDK库；可选zstd会改变Qt内部资源压缩并引入外部链接。配置缓存、导入表和实际加载失败优先于宣称“只装三个Qt DLL”的清单，不能为通过验收临时补入未锁定开发库。

[CMake 3.31可移位导出说明](https://cmake.org/cmake/help/v3.31/guide/importing-exporting/index.html#creating-relocatable-packages)用于核对安装包相对定位及具名依赖目标；仅复制到另一位置且保留旧前缀，不能排除意外回落。SDK与正式程序分别在实际移走原安装前缀后验证，运行库加载、生产控件、原生输入和设备验收分别记录。受控服务有独立寿命：遗留窗口在夹具到期后取图失败属于失去有效输入的验证，须保留回执并在新服务上重放，不用重试旧地址或修改产品错误处理伪造通过。

### 3.15 仿射目标面积的精确算术与构造

固定[Boost1.92.0源码发布资产](https://archives.boost.io/release/1.92.0/source/boost_1_92_0.tar.bz2)及[发布者元数据](https://archives.boost.io/release/1.92.0/source/boost_1_92_0.tar.bz2.json)，按发布者长度/SHA-256先核对再解包；身份见产品源码锁。Multiprecision的[固定版本说明](https://github.com/boostorg/multiprecision/blob/boost-1.92.0/README.md)与[cpp_int后端说明](https://www.boost.org/doc/libs/1_92_0/libs/multiprecision/doc/html/boost_multiprecision/tut/ints/cpp_int.html)用于核对C++14、自定义allocator、动态位数及有理数适配；实际检查回到锁定源码的`cpp_int.hpp`和`rational_adaptor.hpp`。`MaxBits`不是内存预算，默认`cpp_rational`也不是本项目已计量类型；私有整数/有理数类型须分别通过位数、操作、物理块、原账本及deadline约束。

[CGAL关于谓词与构造的说明](https://www.cgal.org/FAQ.html)区分精确判号与新交点表示：后者的舍入会影响后续几何判断。结合[Shewchuk精确算术边界](https://www.cs.cmu.edu/~quake/triangle.exact.html)，本组件在有限二进制输入的半平面分类、交点和面积全过程采用有界有理数，不用固定epsilon吸附，也不把近似结果随意扩一ulp称为可靠外包。CGAL和Triangle仅作算法边界研究，不引入其源码、库或外部数值后端。

本地固定QGIS的[`qgsrasterprojector.cpp`](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/raster/qgsrasterprojector.cpp#L137-L162)明确区分Approximate/Exact分支，并保留对称Web Mercator中三点会漏检非线性、增加控制点的工程处理。此静态观察支持“有限采样不自动成为全区域证书”，不据此否定或声称实测QGIS，也不复制GPL代码或把控制网近似引入本首版。

私有准备器只将实际编译依赖闭包内的未修改头文件及原许可复制到具名候选前缀，普通构建不下载；当前C++14编译组合不代表其他平台的头闭包。精确几何权重与最终P/A、Float32舍入仍分开验证；仿射常量Jacobian使源交叠面积比等于目标测度比，不能将此结论套到非线性PROJ。新增依赖范围见[已认可补充](superpowers/specs/2026-10-24-affine-exact-arithmetic-addendum.md)，实际运行层级与下一步仅在[项目状态](STATUS.md)维护。

### 3.16 严格操作后端的资源与数值准入

固定PROJ9.9.0的[公开函数](https://proj.org/en/stable/development/reference/functions.html)、[`ctx.cpp`](https://github.com/OSGeo/PROJ/blob/9.9.0/src/ctx.cpp)、[`malloc.cpp`](https://github.com/OSGeo/PROJ/blob/9.9.0/src/malloc.cpp)用于核对上下文与真实C/C++对象；文件/网络/VFS接口不是普通堆的逐上下文接缝。独立的显式投影及已验证数据库/VFS正逆观察只证明当前原生分配没有自动绑定观察账本，不是A入场绕过、全部内存峰值或后端无法修复的结论。旧解析路径的保守预留没有完整增长界时，不能扩大常数称硬预算。

[SQLite内存接口](https://sqlite.org/c3ref/mem_methods.html)和[配置生命周期](https://sqlite.org/c3ref/c_config_covering_index_scan.html#sqliteconfigmalloc)说明替代allocator作用于整个SQLite实例并受初始化阶段约束；不能随便改现有共享实例或shutdown其他使用者。[UCRT浮点说明](https://learn.microsoft.com/en-us/cpp/c-runtime-library/floating-point-support?view=msvc-170)不是无条件±1ULP定理；固定PROJ投影中的超越函数仍要有实际算术/余项或后端误差依据。私有整数/有理数依赖不自动解决这些问题，也不允许用有限点对照签发区域证书。

固定Windows Release归档的只读COFF清点发现13个PROJ编译单元有315份启动初始化指针，`static.cpp`内的工厂对象也确有堆拥有期；这不是315个已分类对象、所有局部static/TLS目录或跨平台数量。私有C入口/PROJ命名空间不能自动隔离通用STL COMDAT；上游[符号生成脚本](https://github.com/OSGeo/PROJ/blob/9.9.0/scripts/create_proj_symbol_rename.sh)只提供起点。实际归档的stream/locale及异常文本导入还要求追踪动态运行库内的拥有资源，不能只替换本库new。

固定`iso19111/internal.cpp`区分Windows stream与SQLite格式化并保留精度处理，不能无证切换分支。内部C++17的无locale、调用者缓冲数字转换可参考[Microsoft charconv说明](https://learn.microsoft.com/en-us/cpp/standard-library/charconv-functions?view=msvc-170)，但须保持原词法/精度并验证实际工具链，不把格式转换等同投影误差证明。SQLite[OS_OTHER配置](https://sqlite.org/compile.html#os_other)允许完全显式的VFS；固定amalgamation在该配置下也会默认NOOP mutex，THREADSAFE=1不是已装真实锁的证明，须显式配置互斥方法并实测。查询[progress handler](https://sqlite.org/c3ref/progress_handler.html)可覆盖step及部分prepare，不代表所有native区段可中断。

新增维护边界见[范围补充](superpowers/specs/2026-10-24-strict-operation-resource-admission-addendum.md)及[完整资源后端设计](superpowers/specs/2026-10-24-strict-operation-resource-backend-design.md)；推荐显式代租约持有共享不可变初始化，最后真实拥有者退出后清理。具体数值、原失败、当前是否已获准及下一步只在[项目状态](STATUS.md)维护。不将研究或设计当作实施许可/完整B通过，不改旧报告。

### 3.17 私有操作归档与初始化清点

访问日2026-10-25。本片为既已批准的资源路线补充可重放观察，不重选后端或把归档清点当拥有期证明。

| 一手资料 | 用途与边界 |
| --- | --- |
| [Microsoft PE/COFF格式](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format)的Archive、Symbols、Auxiliary、Relocations部分 | 核对两个linker成员的不同字节序、长名、原符号索引和辅助记录、weak目标、COMDAT关联及重定位溢出。工具逐范围/引用验证，不跳过未知对象后生成成功清单；文档本身也不保证穷尽全部扩展 |
| [Microsoft CRT初始化](https://learn.microsoft.com/en-us/cpp/c-runtime-library/crt-initialization?view=msvc-170) | `.CRT$XCU`包含编译器生成的动态初始化引用；仅此表不能证明局部static/TLS、实际链接保留或堆拥有闭包。清点结果只是后续逐源目录的入口 |
| LLVM固定`llvmorg-21.1.0`的[COFF结构](https://github.com/llvm/llvm-project/blob/llvmorg-21.1.0/llvm/include/llvm/Object/COFF.h)、[读取实现](https://github.com/llvm/llvm-project/blob/llvmorg-21.1.0/llvm/lib/Object/COFFObjectFile.cpp)及[工具说明](https://llvm.org/docs/CommandGuide/llvm-readobj.html) | 定向比较符号/aux宽度、段关联和扩展重定位计数，区别结构边界检查与链接/执行判断；只研究，不引入LLVM运行时或复制其实现，滚动工具说明不充作固定版本运行证据 |
| [SQLite互斥方法](https://sqlite.org/c3ref/mutex_methods.html)、[分配方法](https://sqlite.org/c3ref/mem_methods.html)与[查询进度](https://sqlite.org/c3ref/progress_handler.html) | 再核全实例初始化/收尾、真实锁和原分配协议，以及prepare/step回调覆盖的限制；这些接口不能补足C++运行库隐藏堆或任意原生区段的停止证明 |
| 固定本地QGIS的[上下文实现](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/proj/qgsprojutils.cpp#L34-L70) | 按线程持有上下文，并在destroy前移除本线程相关缓存。借鉴拥有/清理次序，不继承Qt线程存储、全局缓存或把线程上下文当原任务预算域；没有运行、修改或复制QGIS |

独立只读工具的输出始终`NotQualified`，原归档摘要、逐成员/符号/启动引用及错误原件在忽略输出保留。实际315条初始化引用已逐名称与前序清单核对，但不是315个已分类拥有对象；57,350份PROJ外部定义包含跨对象重复，不能当独立API数量。合成微型COFF、原真实归档及正式回归分别统计；完整C++符号隔离、动态运行库拥有路径和显式代仍是后续硬门。执行命令及语义见[独立验证说明](../tests/operation_backend/README.md)，当前结果只在[项目状态](STATUS.md)维护。

### 3.18 原域分配、异常ABI与物理退额

访问日2026-10-25。[Microsoft new/delete说明](https://learn.microsoft.com/en-us/cpp/cpp/new-and-delete-operators?view=msvc-170)用于核对普通/数组/nothrow与构造失败协议；实际自有夹具另覆盖有尺寸及对齐入口，不从一项malloc替换推导全部C++分配透明。[异常处理模型](https://learn.microsoft.com/en-us/cpp/build/reference/eh-exception-handling-model?view=msvc-170)明确`/EHsc`中的`/EHc`假设C链接函数不抛异常。实际抛出型new桥曾因此产生C4297；改为真实C++链接及精确符号映射后保留原编译选项，而不是压警告或改异常模型。

上述归档格式依据现用于实际自有native夹具的外部定义/引用、weak、COMDAT及原重定位索引保持，并与真实link map的宿主/私有模板并列核对。C分配直接导入及地址槽分别验证；异常RTTI/展开保持可捕获，不等于异常文本/运行库内部堆已计入。`_Xlength_error`、`__std_exception_copy`、`__std_exception_destroy`在原检查点显式保留为`runtime-owned-deferred`；后续候选映射了它们，但真实跨域异常拥有兼容失败，不能借空deferred清单或夹具子集成功放行PROJ。UCRT的`_Avx2WmemEnabledWeakValue`按实际声明及`.bss`是平台分派状态，不能误记不可变影像常量。

[Microsoft make_shared说明](https://learn.microsoft.com/en-us/cpp/standard-library/memory-functions?view=msvc-170#make_shared)区分对象与共享拥有存储，并允许一次物理申请。实际固定工具链头及独立程序进一步确认：最后强引用先销毁对象，再释放控制存储。项目原`AllocationRecord`在对象析构中退账，所以“析构已执行”不等于“已计费的记录存储已free”。free前屏障与仅移动到free后的控制组确认了此时序差异；不据此宣称泄漏、任意OOM或进程RSS超限。

修正需要控制真实释放与原账本扣减的先后，并保持复制共享、独占拆分、失败回滚和跨线程最后释放；增大常数不改变该顺序。候选和兼容边界见[共享账本设计](superpowers/specs/2026-10-25-ledger-physical-retirement-design.md)，重放见[独立工程](../tests/operation_backend/README.md)。具体大小/次数、已执行平台与当前准入只记[STATUS](STATUS.md)；源解释服从实际观察，不用标准库的一般说明覆盖受测实现。

进一步沿同一释放链观察发现，修正账本记录本身不自动修正持有租约的其他共享存储。修正前[核内存域](../src/warp/KernelMemory.cpp)将域租约放在`make_shared`状态成员中；状态对象析构会释放该租约，而状态与控制块的共同存储在后续deallocate才释放。新账本下的free前/后单变量屏障区分了这两个时点，不能拿记录free或原生数据块free替代状态存储free。已批修正采用项目控制的单块强引用状态，栈上租约跨越状态真实delete；块及临时守卫保持原状态，最后释放不依赖当前请求者。该窄观察不是所有核心共享对象的审计，也不否定既有数值测试。

[Microsoft STL实现](https://github.com/microsoft/STL/blob/main/stl/inc/memory)的强引用析构与弱引用控制块释放次序是定位入口，滚动Context7结果不替代实际固定工具链头及原生观察。[C++ Core Guidelines CP.22](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#Rconc-unknown)支持避免持锁调用未知代码，但是否存在分配器重入死锁仍须由真实new入口读账本的失败探针判定。[Boost.SmartPtr的intrusive_ref_counter说明](https://www.boost.org/doc/libs/1_92_0/libs/smart_ptr/doc/html/smart_ptr.html#intrusive_ref_counter)提供内嵌强引用的设计对照，本片不因此引入或复制Boost.SmartPtr。核状态的限定维护方案见[补充设计](superpowers/specs/2026-10-25-kernel-state-physical-retirement-design.md)，范围选择与具体稿审批分开。

本地固定QGIS的`src/core/proj/qgsprojutils.cpp`在销毁PROJ上下文前先移除属于当前线程的坐标/CRS缓存，再实际调用context destroy；它有助于核对依赖清理次序，但线程局部缓存不是本项目原账本/最后物理free的证明，不复制其代码或改变本项目代租约路线。另核对固定版本的[freeProj清理](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/proj/qgscoordinatetransform_p.cpp#L549-L577)：它会创建临时context并重新关联遗留PJ再销毁，清理动作本身不能直接当作本项目的零分配/缺额安全证据。QString错误收集及PROJ errno也不能替代CRT异常文本计量或C接缝故障封闭。

### 3.19 异常文本拥有与跨域捕获反例

访问日2026-10-25。在线查阅[Microsoft exception类](https://learn.microsoft.com/en-us/cpp/standard-library/exception-class?view=msvc-170)、[runtime_error类](https://learn.microsoft.com/en-us/cpp/standard-library/runtime-error-class?view=msvc-170)、当前[C++异常契约草案](https://eel.is/c++draft/exception)，并将Microsoft STL的[xthrow.cpp](https://github.com/microsoft/STL/blob/b6f01e438b68ee497f9c08313e49d12bb2f0d8e0/stl/src/xthrow.cpp)及[stdexcept](https://github.com/microsoft/STL/blob/b6f01e438b68ee497f9c08313e49d12bb2f0d8e0/stl/inc/stdexcept)固定到同一具名提交。Context7只定位标准库/运行库层次，不替代当前实际头、对象与原生运行。草案的新constexpr签名不被套为本项目C++14要求。

工具链实际`vcruntime_exception.h`和`std_exception.cpp`表明：标准异常的数据含文本指针及拥有标志，普通拥有文本的copy会调用CRT malloc，destroy调用CRT free；借用常量路径不同。实际`frame.cpp`又区分引用catch与值catch，后者从抛出侧元信息选择copy函数。相同类型名/RTTI并不能保证两份隔离拥有协议在catch复制及析构时配对。在线[copy](https://learn.microsoft.com/en-us/windows/win32/memory/stdexceptioncopy)/[destroy](https://learn.microsoft.com/en-us/windows/win32/memory/stdexceptiondestroy)页面只作符号定位，其中enclave适用范围和copy页面的exception_ptr说明不能代替本工具链行为。另对照[LLVM固定stdexcept实现](https://github.com/llvm/llvm-project/blob/llvmorg-21.1.0/libcxx/src/support/runtime/stdexcept_default.ipp)的复制/拥有组织，不引入libc++或把其ABI套到MSVC。

自有候选的三个私有接缝使长文本、复制/赋值、逐点拒额和停止取得窄RED→GREEN；同一完整测试随后加入双向按值catch，两方向出现访问违例/堆损坏，而未适配对照与引用控制通过。源码解释与实际差分相符，但没有证明任意异常互通实现都不可能。候选未接入正式产品，不能称为A回归或以正式A通过抵消其No-Go；实际数字与原退出只在[STATUS](STATUS.md)维护。

所有者据此选择先形成[封闭异常边界具体稿](superpowers/specs/2026-10-25-operation-exception-boundary-design.md)：保留公共接口和预算，私有异常在内部完成拥有/销毁，边界仅传既有状态/有界诊断。具体稿随后已获所有者明确认可，接受面拆分、宿主回调封闭及EX门槛按原任务2自审步骤实施；具体批准仍不替代实际准入。原生故障及旧测试保留，不以把裸异常改成引用捕获、移除失败或包一层noexcept声称修复。源包/工具链原文只作只读研究，不复制标准库实现或改宿主运行库。

封闭原语把private内的throw/catch值对象与宿主自身控制分开；原生入口经同域catch销毁异常后读取首失败/最后停止，诊断只写固定有界文本。宿主allocate callback的异常必须先在C++14侧封闭；原缺该保护的真实终止与修正后返回状态分别保留。无失败返回槽的free/retain/release仍只接受已审阅自有非抛出实现，不把任意违反协议的callback隐藏分配或未完成清理称为可恢复。

本次实际编译增加GS展开/安全cookie引用。依据[Microsoft GS说明](https://learn.microsoft.com/en-us/cpp/build/reference/gs-buffer-security-check?view=msvc-170)及[cookie初始化说明](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/security-init-cookie?view=msvc-170)，结合实际链接的`gshandlereh4`、`amdsecgs`及`gs_cookie`对象，将其逐项归为语言展开/平台保护原语；不关闭GS，不把可变cookie当不可变影像常量。未知指令顺序先拒绝，再按实际固定对象核对，不用通配std放行。

缺失catch的隔离源变体先被正常准备器拒绝新增`__std_terminate`；仅在负向副本加入该具名保留后，真实普通工作控制通过、错误路径发生原生终止，证明noexcept单独不构成封闭。该诊断工具返回0不意味着变体可恢复，也不计入后端通过数。接受/观察两套源和模式身份、真实释放屏障及原单调期限的结果见[STATUS](STATUS.md)；不将本片推为真实PROJ全量资源、任何指令OOM或其他平台通过。

### 3.20 内部noexcept查询与可恢复资源边界

访问日2026-10-25。定向核对固定PROJ提交的[`coordinatesystem.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/iso19111/coordinatesystem.cpp)、[`internal.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/iso19111/internal.cpp)和[`io.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/iso19111/io.cpp)，新取得的原文均与固定原包对应文件逐字节相同。`AxisDirection::valueOf()`及`RangeMeaning::valueOf()`的不抛出查询，实际通过`tolower()`复制完整字符串；长输入有临时堆申请。只将静态registry换成Getter或接管new，不能自行保证该内部区段在拒额时安全返回。

独立观察先取得两处直接查询的正确返回，再在同一程序拒绝唯一32B申请，均原生终止。另取实际可成功解析的Cartesian工程WKT，以真实link map/栈定位到轴查询申请，再只改变拒绝序号：查询点终止，而邻近普通申请失败能进入外层catch。具体输入、次数及原退出见[范围影响说明](superpowers/specs/2026-10-25-operation-noexcept-lookup-scope.md)与[STATUS](STATUS.md)。原polar夹具的普通解析失败和旧配置拆参/链接错误各自保留，不混成运行成功或算法RED；观察器只在单独测试进程，不修改正式A的allocator。

[Microsoft异常规格说明](https://learn.microsoft.com/en-us/cpp/cpp/exception-specifications-throw-cpp?view=msvc-170)支持这一失败机制：异常若已越过内部noexcept，外层捕获不能使程序恢复。Context7的PROJ滚动索引只用于定位AxisDirection/错误状态概念，结论回到固定源码及实际原生输出；不从文档说明推出所有OOM、所有方法或正式产品均有相同故障。必要查询实现适配超出单纯静态引用转换，范围选择与具体设计批准须分开。

所有者已选择最小范围并认可[具体补充](superpowers/specs/2026-10-25-operation-noexcept-lookup-design.md)，NL门槛补入原资源任务3。两处查询采用原registry的只读视图，比较完整长度并逐字节即时折叠ASCII，不复制字符串，不使用会改变零字节/locale含义的C字符串比较。固定原包的新原始/派生完整源码仅该文件不同，两套相同配置实际构建/安装并独立链接观察；原语义/原拒额失败与派生窄GREEN分别保留。原始启动拥有、真正私有SQLite、就绪注册集合和全部故障闭包并未因此满足，当前准备回执明确不具资源资格，实际次数与结果只在STATUS维护。

新归档进一步按启动指针定位具体初始化符号并由同工具链解名，另列函数局部guard/TLS/atexit线索。原表13个单元之外，`phi2.cpp`和`projections/gnom.cpp`有数值POD的局部初始化guard，`sqlite3_utils.cpp`还有logger单例；不能只凭guard存在推成拥有堆，也不能只数315个启动指针就宣布目录完整。原/派生同一`gridshift.cpp`匿名命名空间的编译器限定名存在差异，原始符号及相同源摘要/解名分别保留；不通过归一化抹掉身份核对，不把该对照当所有静态对象已分类。

[只读源码关联器](../dependencies/operation/SourceDirectory.py)把启动定义追到固定原包及实际包含头，保留精确UTF-8字节span与原始符号；独立同配置编译探针另得类型大小、对齐和平凡特征。`ParamMapping`包含指针、整数和枚举，存在动态启动注册并不等于具有拥有型构造；反过来，平凡静态原始指针也可能指向后续动态拥有块。因此归档观察新增数据符号及完整CRT/TLS节，节尺寸/对齐与C++对象布局分开，不将数据符号数当拥有对象数。[Microsoft COFF格式](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format)的节/符号偏移只提供二进制位置依据；具体拥有性仍回到源码及运行。

固定源码的[初始化缓存](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/initcache.cpp)以常量初始化的指针和计数保存后续分配链，[信息接口](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/info.cpp)保存动态searchpath，[锁入口](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/mutex.cpp)另有全局recursive_mutex。这些不是315启动指针的完整代表；“当前未观察到调用”不能将其标为静态不可达，也不能由POD或无启动堆推导所有权已闭合。后续须核对实际接缝的可达引用、修改/清理与原资源禁止条件，不能自动扩大上游适配责任表。

[Microsoft局部静态初始化说明](https://learn.microsoft.com/en-us/cpp/build/reference/zc-threadsafeinit-thread-safe-local-static-initialization?view=msvc-170)还明确区分初始化互斥与后续使用同步，并说明守卫依赖UCRT/TLS；本片不通过关闭线程安全选项消除线索。[PROJ上下文接口](https://proj.org/en/stable/development/reference/functions.html#threading-contexts)及Context7只提供公开语义定位，不能替代固定`ctx.cpp`的默认上下文克隆、局部缓存和真实销毁分析。

同时复核[SQLite初始化/关闭](https://sqlite.org/c3ref/initialize.html)及[真实mutex方法](https://sqlite.org/c3ref/mutex_methods.html)：有效shutdown要求全部连接/资源先结束，且不能并发调用；mutex初始化/销毁有真实回调寿命。滚动页面不替代固定amalgamation，尤其不能从OS_OTHER/THREADSAFE推导锁已就绪。本地固定QGIS的上下文创建、当前线程缓存移除和销毁只作清理顺序对照，不提供本项目的预算或失败恢复证书。

数值文本的后续实际对照进一步显示，固定原流转换与`charconv`并非在任意宿主舍入环境下等价：最近舍入控制相同，而向负无穷/向零解析与向正无穷格式化已有位模式或文本差异。[Microsoft charconv说明](https://learn.microsoft.com/en-us/cpp/standard-library/charconv-functions?view=msvc-170)明确其不敏感于运行时舍入模式，与观察吻合。固定慢解析还接纳十六进制；原短字符串快路径的特殊结果须保留，不能顺带改语法。具体输入、原生退出、原格式化吞下申请失败的观察及范围选择见[影响说明](superpowers/specs/2026-10-25-operation-numeric-rounding-scope.md)。匹配工具链头的`num_get/strtod`只读追踪用于解释，不复制或预先放行CRT拥有资源；不通过临时改宿主舍入、仅支持默认模式或换成SQLite格式化绕过原契约。


### 3.21 数值文本字段归约与CRT拥有边界

访问日2026-10-26。重新取得固定PROJ的[`internal.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/iso19111/internal.cpp)，与原包逐字节相同；核对Microsoft STL固定提交的[`xlocnum`](https://github.com/microsoft/STL/blob/b6f01e438b68ee497f9c08313e49d12bb2f0d8e0/stl/inc/xlocnum)与[`charconv`](https://github.com/microsoft/STL/blob/b6f01e438b68ee497f9c08313e49d12bb2f0d8e0/stl/inc/charconv)，并回到实际匹配工具链头和真实原库对照。在线固定提交不是本机运行库逐字节来源证明，不能据相似代码放行CRT。

原classic流不是只把小数点映射后调用strtod；它还将数字字段归约为有限有效数字与调整后的指数。因此`空格+0.+6000个0+1e6001`在原PROJ成功为1，而候选原文直交CRT失败。十六进制及反方向抵消分别复现，原生正常No-Go与崩溃/驱动错误分开；补齐原double慢字段的有界系数、尾部标记及先抵消后限界，属于[已授权数值文本补充](superpowers/specs/2026-10-25-operation-numeric-text-design.md)的原值保持，不扩通用parser或复制标准库。原短快路径未变。新增大词法空间、有效位边界、四模式与高精度、再解析比较是有限差分证据，不是任意输入/平台证明；准确次数、RED→GREEN及完整回归只记STATUS。

[Microsoft strtod说明](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/strtod-strtod-l-wcstod-wcstod-l?view=msvc-170)明确LC_NUMERIC与errno/范围失败；[localeconv说明](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/localeconv?view=msvc-170)又涉及线程局部locale状态。新的整数系数加指数不需要locale小数点，已去掉组件的localeconv导入，但**strtod、errno及运行库内部PTD/locale更新仍须审计**。实际文本对象只见具名分配、strtod/errno/舍入读取、内存/扫描原语和只读charconv表，无stream/locale拥有接口及启动节；这不是整个动态CRT无拥有堆、无锁或全部失败可恢复的证明。随SDK提供的UCRT源只能解释路径，未与当前动态库建立完整实现身份，不用静态搜索或有限零new观察签发OR-09/17。

另比较[Ryu作者工程说明](https://github.com/ulfjack/ryu)中shortest与指定精度转换的区分、平台NaN与旧MSVC差异，以及[SQLite printf](https://sqlite.org/printf.html)的独立格式化规则。它们说明“采用同一种数值算法/输出可往返”不能替代原general/舍入/失败语义；本片不引入Ryu、double-conversion、Boost.Charconv或SQLite格式化替代。论文出版页访问被拒，未阅读正文，不将工程摘要当论文证明。

本地固定QGIS的[`qgsDoubleToString`](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/qgis.h)采用Qt定点输出、去尾零并消除负零；[`qgsPermissiveToDouble`](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/qgis.cpp)移除当前locale分组符。它们适用于不同的界面/序列化需求，不能作为本项目保留PROJ general、负零、严格完整字段及无Qt核心的等价实现。QGIS只读、身份/工作树保持，未复制或运行其代码。

### 3.22 非启动缓存、符号引用与清理边界

访问日2026-10-26。按固定PROJ原包核对[`init.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/init.cpp)、[`initcache.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/initcache.cpp)、[`info.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/info.cpp)、[`mutex.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/mutex.cpp)、[`malloc.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/malloc.cpp)、ctx/内部头及apps辅助实现，原始字节与源码包绑定，不修改参考树。

`get_init`先查询全局init缓存，再处理文件或数据库分支。当特定EPSG/IGNF条件及allow标志允许时，它可通过proj_create、序列化及参数列表物化得到定义，最终仍调用缓存插入。因此“禁止普通文件读取”不能单独证明initcache不可达；allow条件、实际输入及私有入口尚须共同证明，本片没有运行该分支。四个常量初始化的计数/指针实际保存后续动态链；复制、增长与插入中的assert在已核对的Release定义下不构成可恢复拒额协议，且插入会先改容量状态。这是必须处理或证明不可达的源级资源风险，不是本轮已复现原生崩溃。

[`proj_cleanup`官方语义](https://proj.org/en/stable/development/reference/functions.html#c.proj_cleanup)明确针对全局资源、在全部PJ/context释放之后使用；固定malloc.cpp还会访问默认上下文并清理init/格网/SQLite/info缓存。ctx析构的局部清理不能替代它，反过来也不能在一个Runtime退出时调用全局cleanup破坏仍存活的同伴。B仍须只清理自己的副本/代，并保持首原账本至最后真实拥有者释放。

固定归档实际包含`apps/projinfo_lib.cpp`辅助对象，`proj_info`的原始重定位来自该对象；目录名或BUILD_APPS等配置名不能替代归档/最终链接证据。默认上下文引用又超出原启动单元，须逐实际引用替换/约束，不能只改最外层create。准确计数、原对象身份和当前验证范围见STATUS，不将源代码可见、归档存在、最终保留、调用可达与实际执行混为一层。

新的[SymbolReferences只读工具](../dependencies/operation/SymbolReferences.py)只消费既有COFF解析结果，保留原名/索引/弱别名及逐节重定位。同名局部定义或同地址别名不被合并成拥有对象，编译器thunk不被按短名归一化。可执行节标志不证明引用是call，数据/调试引用和无入边也不提供不可达证明。所有目标继续标Unproven/Unclassified，输出NotQualified/completeDirectory=false，不作为完整资源目录或accepted后端输入。

此前独立CRT探针的后续版本在链接后被安全工具删除，启动记录是文件不存在；没有成功的Fiber/关闭debug heap对照。早期默认调试会话观察到的底层重入与重复释放地址不等于多份独立payload，更不能推成全部CRT无拥有堆。后续接续保留原处置及未提交源码，只做静态核对；不恢复、换名规避、加白或修改安全设置，也不预判为误报。NT-06、真实后端故障/停止及完整目录门槛保持未证。

### 3.23 类型拥有图、晚初始化与清理中的首次构造

访问日2026-10-26。固定源码的[ISO19111静态对象](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/iso19111/static.cpp)与原数据符号、既有实际类型布局逐项对应。原完整符号/对象索引保留，不能用短名将不同类的registry合并；同一节标为writable也不代表每个字段都可变或拥有堆。具体观察数量及回执范围由STATUS维护。本节的“目标责任”是原设计内的适配依据，**不是已实现目录或新的准入分类**；只读工具原输出仍保留Unclassified/Unproven。

| 对象族 | 已核实的拥有边或语义约束 | 目标责任及尚须证明的部分 |
| --- | --- | --- |
| ParamMapping及文字/数值表 | 固定结构是指针、整数及枚举，实际类型可平凡复制/析构；动态初始化指针不是拥有型构造的充分条件 | POD/图像数据；保留字段值、指针来源、初始化依赖及实际引用，不按节尺寸估算对象 |
| 固定字符串、CodeList及单位 | CodeList直接保存string；UnitOfMeasure即使文本为空仍构造Private；Measure又包含单位值 | 代内不可变；对象、Private、字符串容量和构造临时块均须归原域，不能按短字符串/const判零堆 |
| NameSpace、Extent、基准与预定义CRS图 | BaseObject有Private及内部weak引用；名字/标识/轴/域和共享控制记录还有下层拥有。NameSpace构造GLOBAL用的是单参数LocalName，而非回读GLOBAL的带scope构造 | 按实际依赖构造、逆实际完成顺序退代；不能仅以最外层shared_ptr大小代表完整闭包。canonicalBoundCRS已核实改在浅克隆对象上，不凭该setter认定预定义原对象被修改 |
| 空shared_ptr、PropertyMap、WKT哨兵 | 空指针不等于分配了目标；但PropertyMap构造Private，null_node也实际持有空WKTNode及其Private。isNull比较的是智能指针包装对象的地址，而非pointee | 分开记录空句柄与真实空对象；Getter必须保留包装对象的同代引用/地址，不能返回拷贝替代 |
| WKT常量向量、方向/range注册表、固定S2映射 | WKT宏构造同时向向量写入；有名方向构造函数为private且填充相应map。初始化中的写入与Ready后查找是两个阶段 | 代内不可变；依赖容器先就绪，全部注册完成后整体发布。成功构造一个枚举对象不等于全部registry已Ready |
| 已知格网及网络缓存 | 字符串键、map/set、LRU及内部mutex实际可保留/增长；禁IO不消除这些原启动构造 | 上下文可变，或由完整入口/最终链接/运行证据证明不可达；不可让业务增长落到首共享代的账本 |

PROJ的[原始RFC 2](https://proj.org/en/stable/community/rfc/rfc-2.html#a-few-design-principles)区分不可变模型和可变formatter/database/factory，这有助于确定方向，但不是固定版本的资源闭包证明；实际Private、setter、浅克隆及控制记录仍逐源核对，不把“不变”解释为“不拥有”。

启动目录之外还须包含以下责任：

| 固定源入口 | 不能漏掉的事实 | 适配约束 |
| --- | --- | --- |
| [oputils.cpp](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/iso19111/operation/oputils.cpp)的areEquivalentParameters | 局部static set由固定别名组、canonicalizeName及字符串拼接建立，带独立守卫；不是启动表中的nullExtent | 原词义保留，固定集合须在代发布前完整建立；失败回滚并允许新代重试，不能在Ready后的首业务查询才向首账本增长 |
| [filemanager.cpp](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/filemanager.cpp)的relative-share path | 局部static string保存首次带ctx的查找结果；返回空值也会完成初始化。file_finder返回空指针会继续其他搜索分支；底层open拒绝也不能反推上游没有构造路径/读取环境 | 显式资源配置必须在首次查找前生效，并实际阻断不适用分支；不从“没有打开文件”推断没有全局状态。编译期布尔开关/文字指针只见读取，不因writable标志冒称动态缓存 |
| ctx/default、initcache/info与SQLiteHandleCache | 显式context析构不是这些原全局对象的销毁；SQLite句柄LRU和锁还有独立函数局部守卫 | B使用自己的上下文/连接/清理责任，不借A全局缓存，不在任意Runtime关闭时清理同伴 |
| [sqlite3_utils.cpp](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/sqlite3_utils.cpp)的InstallSqliteLogger | 空结构的构造会根据环境调用sqlite3_config；无payload成员不等于没有配置副作用 | 私有SQLite初始化归本代，不能以结构小/没有new略过；原默认VFS和ostringstream路线也不能冒充本项目受控字节VFS |
| geodesic/phi2/gnom、DMS与生成parser的局部POD | 标量、固定数组或阈值守卫不同于可变长拥有块；有的首次计算还涉及libm、舍入或可变格式配置 | 单列初始化/线程/停止与数值兼容责任，不将guard都计为拥有对象，也不为消除guard擅改公式、常量或首次舍入语义 |
| 编译器/运行库数据 | 原归档还有stdio选项、CRT分派状态及应用辅助对象的codecvt facet指针/转换状态 | spelling分组仅为候选定位；逐实际声明/导入/最终链接确认，不能把所有标准库或只读节统一放行 |

一个新的实际反证来自原[factory.cpp](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/iso19111/factory.cpp)：pj_clear_sqlite_cache通过SQLiteHandleCache::get().clear()工作，get本身含函数局部static。因此“仅调用清理”也可能首次构造拥有型容器；clear清空元素不等于销毁容器的固定拥有块。新的[独立观察](../tests/operation_backend/observation/CleanupObservation.cpp)用固定原库实际验证冷/热清理及清理返回后的已观察块，原库真实失败保留，不以WILL_FAIL或报告驱动0漂绿。实际link map把清理/Get指向原factory对象、普通new指向自有观察对象；没有修改上游、正式A或宿主。

观察仅替换自身单线程测试进程的普通scalar/array new及对应delete，固定记录表溢出即失败，记录在真实free之后退掉；没有调试器、Fiber、地址回显、系统钩子或C/CRT内部堆覆盖。请求payload、已观察未释放块、预算物理块和整个进程RSS不是同一个量；没有注入OOM，也没有据此推断已修好B清理或证明其他原生路径可恢复。该观察与先前被拦截的CRT探针是独立源码/入口，后者及其安全处置保持不变。

[C++17工作草案的局部static规则](https://timsong-cpp.github.io/cppwp/n4659/stmt.dcl)区分构造抛出后的重试与正常完成；返回空路径不是构造失败。清理函数若经Getter首次构造对象，热路径不再申请也不能代证冷路径或物理退完。B必须按显式完成记录只销毁实际拥有者，不以调用原全局cleanup代替目录析构；原cleanup还不能覆盖这些全部C++静态对象。

固定[QGIS的QgsProjContext](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/proj/qgsprojutils.cpp)在Windows使用QThreadStorage，销毁时先移除对应线程的变换/CRS缓存再销毁context；固定[GDAL的线程context持有者](https://github.com/OSGeo/gdal/blob/v3.13.3/ogr/ogr_proj_p.cpp)也先清缓存再destroy，并另有TLS清理。这些实现支持“被引用对象先退出、context最后退出”的检查方向，但其线程/应用缓存拥有期不等于本项目首原账本/最后真实租约，不直接采用Qt/TLS持久拥有或调用其清理函数。QGIS仅静态只读研究，不复制、编译或运行。

### 3.24 数据库连接交接与异常窗口

访问日2026-10-26。继续按固定PROJ原包核对[factory.cpp](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/iso19111/factory.cpp)的`SQLiteHandle::open`、全局句柄缓存、`DatabaseContext::Private::open/closeDB`及辅助库处理。原缓存键由路径和VFS名称组成，并不包含上下文身份；Private先结束自己的缓存语句再退出共享句柄，不能由一个上下文析构推断全局缓存不再持有连接。SQLite已经打开后，紧接的`new SQLiteHandle`若失败也尚无C++拥有者负责关闭。独立原库观察与单文件派生分别记录正常查询、具名失败、实际关闭及后续重试，准确数量/退出见STATUS；不把正常共享策略称为正式A回归。

[SQLite打开接口](https://sqlite.org/c3ref/open.html)要求即使打开返回错误也处理可能留下的连接；[关闭接口](https://sqlite.org/c3ref/close.html)又区分未结束语句使`sqlite3_close`返回BUSY，以及`close_v2`只进入等待子对象退出的zombie状态。因此本切片不把调用cleanup、返回OK或只读元数据正确当物理释放，而从受控只读字节VFS观察实际主库`xClose`，同时保留普通查询和首方退出后同伴查询控制。[VFS方法契约](https://sqlite.org/c3ref/io_methods.html)还允许在xOpen报错但已设置pMethods时调用xClose，观察器拒绝打开时先置空，避免将失败回调误记成成功连接。主库xClose仍不是全部SQLite/CRT堆或预算退额证明。

新派生在成功打开后立即由栈上`unique_ptr`临时持有连接，C++对象构造成功后才交接；随后`shared_ptr`控制记录失败按[C++17构造异常协议](https://timsong-cpp.github.io/cppwp/n4659/util.smartptr.shared.const)删除已交接对象。两个实际申请点及同进程重试分别验证，不能仅从RAII拼写推导安全。去掉全局缓存后，每个DatabaseContext独立持有连接，清理不经懒Getter首次物化；辅助库仅由显式输入决定。准备使用独立profile，不混合查询候选、不修改原A前缀或宿主SQLite配置/环境，完整资源后端仍未准入。

本轮重新只读核对固定本地[QGIS context销毁次序](https://github.com/qgis/QGIS/blob/35968c35f7e47eb1718465a21624bcf821e7348e/src/core/proj/qgsprojutils.cpp)及[GDAL线程context缓存](https://github.com/OSGeo/gdal/blob/v3.13.3/ogr/ogr_proj_p.cpp)，并查阅[PROJ VFS接口](https://proj.org/en/stable/development/reference/functions.html#c.proj_context_set_sqlite3_vfs_name)、[SQLite初始化](https://sqlite.org/c3ref/initialize.html)、[互斥方法](https://sqlite.org/c3ref/mutex_methods.html)和[OS_OTHER配置](https://sqlite.org/compile.html#os_other)。它们支持按依赖次序收束的研究方向，但没有提供本项目原账本、显式代、真实锁或完整CRT闭包的现成保证。Context7仅定位官方接口，判定仍以锁包、实际编译/链接和运行观察为准；未运行QGIS、复制参考代码或引入新依赖，也不新增论文结论。

### 3.25 私有SQLite初始化、真实互斥与固定字节VFS

访问日2026-10-26。固定SQLite 3.54.1 amalgamation逐字节来自锁定包，本项目仅通过独立C99包装单元和自有C++17桥提供回调，不改查询/存储引擎源码。[内存方法](https://www.sqlite.org/c3ref/mem_methods.html)要求malloc/realloc/free/size/roundup协议一致，允许用故障分配器检验恢复；原域桥在原账本预留实际块、头和填充，free/realloc由旧块原提供者负责，不因当前Scope切换而迁移。[互斥方法](https://www.sqlite.org/c3ref/mutex_methods.html)又禁止在静态锁分配或锁初始化中反过来申请SQLite内存，因此十二把静态锁和配置状态先放入显式代；动态递归锁使用原域块，实际使用Windows原语而不是空操作。

[OS_OTHER及ZERO_MALLOC配置](https://www.sqlite.org/compile.html)不能只看THREADSAFE标记：固定源在未安装真实回调时允许NOOP mutex路线。独立原配置控制实际观察到跨线程try错误地成功；另一个控制表明，仅提供返回OK的os_init、又不提供下层默认VFS，内建memdb初始化仍会失败。组件显式安装真实mem/mutex方法，使用ZERO_MALLOC禁止默认CRT堆回落，并用OMIT_DESERIALIZE去掉未使用的内建memdb VFS依赖；不是去掉SQL查询、progress或localtime来制造零导入。自定义编译组合仍须实际测试，不能从上游一般保证外推。

固定源的`sqlite3_vfs_register(...,0)`在尚无VFS时也会把首个注册项设为默认；只给每个上下文取不同名称并不足以禁止默认名回落。显式代先注册始终拒绝的默认VFS，随后才注册独立连接的只读字节VFS；只接受固定身份的主库名、拒绝写入/辅助路径/未知VFS，不使用磁盘回落。但同名库或`:memory:`仍能通过SQL附加，不能用错文件名的拒绝测试代签ATTACH禁止；复核中这两个变体实际成功且database_list为3。连接发布前用[SQLITE_LIMIT_ATTACHED](https://www.sqlite.org/c3ref/c_limit_attached.html)设为0并读取核对，随后重测三种附加和最终仅主库状态。资源输入仅借用已由C++14层验证的不可变字节，连接在最终xClose、注销VFS之后才release资源与代，不把输出文件关闭等同全部CRT/OS物理堆闭合。

[初始化/退出契约](https://www.sqlite.org/c3ref/initialize.html)要求shutdown前结束连接和其他资源，而且shutdown自身不具备并发安全保证；组件仅在本私有显式代最后租约退出时收束，不能调用宿主或正式A的config/shutdown。[progress契约](https://www.sqlite.org/c3ref/progress_handler.html)的指令间隔为近似值，组件每1000条VM指令查询当前同步Scope，不捕获首任务StopRecord。void互斥enter不能因停止而假装成功，测试必须证明它实际持锁、退出后再保留原停止原因；这不是任意系统锁等待的绝对期限证明。

源码身份分别绑定到四个实际COFF成员中的独立摘要符号与字节，不能让单个新C标记替旧C++成员签配；私有派生逐符号改名并保留明确分类的桥/平台入口，还检查实际改写对象与链接来源。准备、编译身份和运行结果须分别核对。当前受测Windows组合仍导入`_localtime64_s`，其CRT/PTD拥有与停止边界保留为deferred；[InitializeCriticalSectionEx](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-initializecriticalsectionex)的调用者存储也不证明系统内部资源/争用等待已全部受原账本与绝对期限约束。独立SQLite子目录不是完整PROJ初始化目录，不安装、不接入正式Core/GUI、不签发完整资源后端或B准入。

### 3.26 数值候选与固定运行库兼容判定

访问日2026-10-26。继续核对[Microsoft strtod](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/strtod-strtod-l-wcstod-wcstod-l?view=msvc-170)、[errno](https://learn.microsoft.com/en-us/cpp/c-runtime-library/errno-doserrno-sys-errlist-and-sys-nerr?view=msvc-170)及[线程locale](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/configthreadlocale?view=msvc-170)。所读UCRT源的`_errno`经线程状态获取、慢路径分配及线程/FLS退出清理；`strtod`还有locale更新分支。当前DLL的离线导出入口与源文件分别绑定身份，但SDK原文不是该动态库的完整逐字节来源证明；不复用停用探针、注入CRT堆故障或据此声称已复现宿主崩溃。整数系数没有小数点，不能单凭这一点豁免PTD拥有责任。

所有者已授权[私有有界数值解释](superpowers/specs/2026-10-26-operation-numeric-conversion-design.md)补充，自行审计后实施。[Microsoft charconv](https://learn.microsoft.com/en-us/cpp/standard-library/charconv-functions?view=msvc-170)的无分配、无异常、无locale及不敏感于运行时舍入模式，适合作最近候选，不直接保证与原PROJ/CRT等价。[fegetround契约](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/fegetround-fesetround2?view=msvc-170)只用于只读获取模式；测试中的切换与期限门留在独立调用者，不进入产品。候选通过精确十进制/二进制比较、按位相邻调整及固定原兼容判定保持结果；原快路径、768位归约及上游解析/投影公式不动。

原库扩展对照暴露的细节不是新算法可自行修正的错误：十六进制系数在原路径先去尾零，次正规进位结果还受原积累宽度影响；例如`0xffffffffffffff1p-1082`最近舍入原位模式为`0030000000000000`，不能拿数学最近值`0010000000000000`替换。另有整数部分后过远的小数被忽略，以及单字分母/多字被除数的零余数标记；`-1.5`在原慢路径向负无穷可得到`bff8000000000001`，精确值比较本身不足以复刻。实际原库是判据，UCRT源用于解释原分支，不复制其除法、存储布局或运行库实现。完整边界、原始RED及本轮对照数量由STATUS维护。

数学阈值由独立整数恒等式形成，比较工作区固定；位宽辅助只计算最多768位系数及10^1100的位数，不引入通用大整数引擎。真实候选归档仅检查两个数值对象的实际导入及启动段，原strtod/errno归档被同门拒绝，未知导入仍拒绝；它不替代所有CRT、模板/COMDAT隔离或真实PROJ接线。忽略副本移除具名位宽循环停止检查会使实际C++14行为测试失败，脚本验证该RED不是后端通过；正常对象逐实际停止点和真实单调期限另测。

另阅读[fast_float作者工程](https://github.com/fastfloat/fast_float)与[Ryu作者工程](https://github.com/ulfjack/ryu)的转换契约，并查阅Lemire[论文摘要](https://arxiv.org/abs/2101.11408)：最近偶数、最短往返和指定精度不是当前原CRT四模式及错误策略的同一个契约。此次未通读论文正文，不引用其性能数据作为本项目证据，不增加这些库或复制代码。本地固定QGIS上下文的线程持有/清理顺序仅作只读对照，不能解开本项目原账本或文本兼容问题。SQLite[localtime裁剪选项](https://www.sqlite.org/compile.html#omit_localtime)会改变函数修饰符语义，本片没有启用它来制造零导入；SQLite时区、系统锁及完整PROJ目录仍是独立门槛。

### 3.27 具名局部guard的原二进制与源定义

访问日2026-10-26。重新查阅Microsoft[局部static初始化](https://learn.microsoft.com/en-us/cpp/build/reference/zc-threadsafeinit-thread-safe-local-static-initialization?view=msvc-170)、[CRT初始化](https://learn.microsoft.com/en-us/cpp/c-runtime-library/crt-initialization?view=msvc-170)与[PE/COFF说明](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format)。局部static的首次初始化可调用UCRT并使用TLS；只有初始化同步不代表后续可变对象访问或退出拥有期已安全。`.CRT$XCU`启动清单不能取代局部guard目录，也不通过关闭线程安全编译选项消掉证据。

同一固定PROJ归档的七个函数作用域有九个具名`$TSS`guard和九个局部static；复用原解析器将十八个原符号/八十三条重定位与七份固定原文件关联。原名、对象摘要、符号索引和匿名限定名保留；多guard函数仅分到函数作用域，不按编号猜测对象配对。源类型/初始化式是逐字节锚点，词法函数名检查不是C++语义解析、布局、依赖或运行证明。

| 原定义 | 对目录责任的解释，不是已实施分类 |
| --- | --- |
| `oputils.cpp`的`setEquivalentParameters` | const set仍有节点和字符串拥有者；构造helper及同代依赖须继续闭合 |
| `factory.cpp`的`gSQLiteHandleCache` | LRU、shared_ptr和mutex可增长；原数据库窄派生已去除此缓存，不能据原静态类型让它常驻首账本 |
| `filemanager.cpp`的relative-share `path` | 首次调用用当时context检查目录后保存字符串；禁用网络不证明路径/缓存不可达 |
| `ctx.cpp`的`default_context` | `createDefault`、复制及全局寿命不同于直接空context与当前Scope绑定 |
| `sqlite3_utils.cpp`的`installSqliteLogger` | 空类仍可检查环境并配置SQLite日志；不能按没有拥有成员免除初始化副作用 |
| `gnom.cpp`及`phi2.cpp`的四个double | POD也有动态初始化guard和数值/舍入依赖；不改原公式或以字面量猜测其值 |

新关联是此前手工线索的可复核工具化，不把这些局部对象的发现重新包装为首次研究。输出始终NotQualified，完整static/TLS/guard/CRT、所有引用、析构及Ready/bootstrap尚未由此闭合。QGIS固定源码的context/缓存退出顺序再次只读核对，未复制、构建或运行其代码；其清理会创建临时context的限制保持。

### 3.28 原生参数前缀与错误状态的另一条CRT链

固定[`strtod.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/strtod.cpp)、[`param.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/param.cpp)、[`init.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/init.cpp)及[`ctx.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/ctx.cpp)与实际原成员/导入对应：`pj_param → pj_atof → pj_strtod`仍经locale/CRT，context错误设置/重置还写系统errno。NC的组件零导入不覆盖此链。单位比值消费者使用结束指针继续解析，直接用完整字段的`valid=false`协议替换会改变合法输入。

访问日2026-10-27，进一步核对固定[`src/internal.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/internal.cpp)的`proj_context_errno_set()`：它是前述高层错误函数的实际低层调用点，非零时还会再次写系统errno；不是`src/iso19111/internal.cpp`的数值文本函数。原/派生实际map分别把三个高层函数绑定到ctx对象、低层setter绑定到根internal对象，归档另有同名ISO19111成员，不能按basename误认身份。只改ctx两处时，原十一项资源观察从2通过9失败变为10通过1失败，宿主哨兵仍被该低层写入改变；增加低层直接调用后，十四项中仍有三项失败。上述中间派生及原非零退出保留，不将准备器0或局部GREEN写成资源通过。

按同一已授权错误状态必要接缝自审后，独立profile准确限定ctx及根internal两文件、三函数；低层非零写入私有槽，低层直接清0仅清context，高层reset才同时清私有槽。正常set、零值不清、reset旧值和restore返回0保持；缺Scope、无效内层、原失败或入场停止不触碰context，不从其int返回值猜操作成功。十四项原库为3通过11失败，独立派生14/14；实际C++14调用者通过同一原Scope进入C++17对象，没有新增TLS或公开接口。两个根对象只移除各自`__imp__errno`、各增加两个既有POD导入，生命周期节保持；其他new、默认context、guard/TLS、异常、文件、CRT/OS导入仍逐项未证，不因该差分获得准入。

资料交叉核对的边界如下：

| 一手资料或固定实现 | 本片可采用及不能推导的内容 |
| --- | --- |
| [PROJ错误接口](https://proj.org/en/stable/development/reference/functions.html#error-reporting)、[错误处理](https://proj.org/en/stable/development/errorhandling.html)与固定9.9.0头/源 | reset/restore的使用意图可作契约说明；滚动文档及Context7摘要仍有void签名，实际固定头/源和C++14编译均为int，签名/返回值以固定实际实现和运行对照为准 |
| [Microsoft errno](https://learn.microsoft.com/en-us/cpp/c-runtime-library/errno-doserrno-sys-errlist-and-sys-nerr?view=msvc-170)、[strtod](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/strtod-strtod-l-wcstod-wcstod-l?view=msvc-170)及[charconv](https://learn.microsoft.com/en-us/cpp/standard-library/charconv-functions?view=msvc-170) | errno是函数形式的运行库状态入口，strtod前缀/结束指针/范围及locale需分别维持；charconv的无申请和不响应运行时舍入不能代证原CRT四模式等价，也不采用保存/恢复宿主errno作为资源修复 |
| [GDAL错误处理](https://gdal.org/en/stable/api/error_handling.html)及固定QGIS坐标变换调用 | 按线程获取诊断、调用前reset及检查非有限可作职责对照；Fatal会终止，错误handler或外层catch不保证恢复。QGIS有限加密点的bounds也不是本项目区域证书；未复制、修改、构建或运行参考实现 |
| [Lemire 2021论文](https://arxiv.org/abs/2101.11408v9)、[Mushtak/Lemire后续论文](https://arxiv.org/abs/2212.06644)及[fast_float](https://github.com/fastfloat/fast_float) | 最近binary64转换及候选/词法分层帮助比较责任；不能据最近舍入算法替换原CRT前缀、极小失败、四模式或DMS协议，不引入新依赖或复制数值实现 |

十二份具名网页/固定源原文另存忽略证据并记录摘要，其中三份PROJ源与锁包逐字节一致；官方滚动页面仍只是访问日资料，不代签当前DLL源码或运行。NE观察的bootstrap/析构仍使用未全量适配原库，不是实际B代、预算硬上限或OR-17停止覆盖。原前缀、DMS、locale、文件系统errno消费及整个CRT拥有仍分别保留后续门槛。

普通C++14原库调用者仅增加`+to_meter=1/2`，同一输入的投影输出真实为原来的两倍；两种定义正/逆状态均0，非法纬度100°分别取得错误2049及非有限坐标，原生均0。实际map与原归档绑定，没有CRT堆/线程状态拦截、故障注入、调试或Fiber探针。这里支持原参数与错误分支实际存在，不证明隐藏拥有堆、故障恢复、区域误差或资源Go。

[范围影响说明](superpowers/specs/2026-10-26-operation-native-parameter-error-scope.md)与[具体设计](superpowers/specs/2026-10-26-operation-native-parameter-error-design.md)将原生参数前缀/角度调用和错误状态分别设门。自审选择在已有Scope中保存固定整数而非第二条TLS栈；C++17只走已有风格的POD接口，不能让未改CRT转换与私有错误消费方混用后宣布通过。原前缀词法、范围结果、locale及真实接线仍须独立差分；不复制运行库、不改宿主全局状态或以更准确的数学值替换原行为。

### 3.29 前缀/角度契约与DMS小数点例外

访问日2026-10-27，继续核对固定[`dmstor.cpp`](https://github.com/OSGeo/PROJ/blob/1df2be61c0e4732aa1326126113776b291ae7657/src/dmstor.cpp)、原`strtod.cpp`、真实对象及普通C++14调用。`dmstor_ctx`的局部`proj_strtod`遇到`d/D`先临时截断，**直接调用CRT strtod**，而其余路径转交`pj_strtod`；前者并不继承后者的ASCII小数点替换。滚动[PROJ角度接口](https://proj.org/en/stable/development/reference/functions.html#various)只说明DMS到弧度和返回结束位置，不能用该概述抹掉实际分支。

仅在独立观察子进程启用测试线程locale，保持LC_CTYPE及其他变量不变，真实原库得到：

| 输入与观察 | C locale | 小数逗号locale |
| --- | --- | --- |
| `pj_strtod("12.5d")` | 12.5，结束偏移4 | 同左 |
| `pj_strtod("12,5d")` | 12，结束偏移2 | 同左 |
| `dmstor_ctx("12.5d")` | 12.5°，偏移5 | 12°，偏移2 |
| `dmstor_ctx("12,5d")` | 12°，偏移2 | 12.5°，偏移5 |
| `+proj=merc +ellps=WGS84 +lon_0=12.5d`，输入14.25°/34.125°的横坐标 | `194809.10888822883 m` | `250468.85428486552 m` |

两种投影调用均正常创建、错误0，不是失败回退或显示四舍五入差异；无`d`的`+lon_0=12.5`控制在两个locale结果相同。[Microsoft strtod](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/strtod-strtod-l-wcstod-wcstod-l?view=msvc-170)的LC_NUMERIC/结束指针说明解释该差异；[`_configthreadlocale`](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/configthreadlocale?view=msvc-170)用于隔离测试线程，不把测试所设locale推广为产品会修改宿主设置。

所有者已明确选择仅B私有角度统一ASCII小数点，精确例外见[NE第4.1节](superpowers/specs/2026-10-26-operation-native-parameter-error-design.md#41-dms小数点语义的明确例外)。原历史结果另留，不改成新预期掩盖差异。独立profile只将DMS局部函数的一次直接转换转交原`pj_strtod`；固定原/派生完整树仅`src/dmstor.cpp`不同，原DMS临时截断/恢复、顺序/符号、63字节工作窗口和投影公式保持。原八项中三项不满足新契约，派生八项全通过；真实前缀、四模式范围、DMS边界、参数管线与双线程分别计，重复不增加独立数。该DMS对象只移除`__imp_strtod`，剩余前缀/locale/CRT和完整目录仍未证；不能把导入少一项当无CRT后端。

前缀原始结果另表明NC完整字段原语不能直接复用：不完整指数返回已转换的前缀及原结束位置；无转换不改变既有errno；`nan(payload)`、`nan(snan)`与`nan(ind)`保留各自位模式；极小值可返回0及ERANGE，溢出返回有符号无穷及ERANGE，而不是完整字段的`valid=false/value=0`。四模式下`5e-324`与十六进制半最小次正规各有不同位模式/范围指示，非零次正规不一律设置ERANGE。这些只是固定Windows组合的具名控制，不是全部前缀或其他平台真值已穷尽。

本片同时查阅[GDAL CPL数值接口](https://gdal.org/en/stable/api/cpl.html)、[fast_float实现说明](https://github.com/fastfloat/fast_float)与[Lemire论文摘要](https://arxiv.org/abs/2101.11408v9)：ASCII词法/locale与最近舍入转换是不同责任，最近值算法不能代签原范围、NaN位模式、结束指针及DMS协议；不增加依赖或复制数值引擎。固定QGIS源码仅只读比较其错误重置及C-locale输入约束，不复制、构建或运行，旧保存`setlocale`的局部实现也不作为本项目修改宿主locale的授权。原文、访问结果及摘要另存忽略证据，网页/论文不代签当前DLL拥有和停止覆盖。

### 正式重投影接入的库复用

所有者选择直接复用GDAL/PROJ/SQLite交付产品，三方内部完整资源改造与全区域严格数学证明不再是本次硬前置。使用独立PROJ上下文、固定已验证数据库与同一选定操作正逆；GDAL只承担建议网格和受控Float32影像核，不恢复先前已证错误的默认average语义。

[PROJ边界变换](https://proj.org/en/stable/development/reference/functions.html#c.proj_trans_bounds)规定边界加密及原轴地理跨反经线返回方式；用于核心辅助范围，而非GUI四角猜测。[GDAL建议输出网格](https://gdal.org/en/stable/api/gdal_alg.html)和[Warp教程](https://gdal.org/en/stable/tutorials/warp_tut.html)支持实际网格/回调接入思路，不把建议网格或默认近似误差当本项目全部正确性证明。QGIS栅格投影器的源/目标网格与精度选择仅用于参考，没有复制其源码或引入Qt到核心。

Automatic按局部最大奇异值区分缩小，目标面积权重交真实GDAL核读取源样本；不是源平面average或预制RGBA。实际pipeline可分离时，以同一PJ正向变换源像元边界直接求目标矩形交叠；普通非线性则保留自适应收敛与工作限额。原全图超时有安装SDK/正式窗口证据，边界快路在不改分辨率/阈值/原期限时修正，不以缓存命中或旧图伪造完成。范围、算法、请求和结果语义见[接入设计](superpowers/specs/2026-10-29-product-reprojection-library-reuse-design.md)及[SDK说明](SDK.md)，实际完成层次仅由[STATUS](STATUS.md)维护。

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
