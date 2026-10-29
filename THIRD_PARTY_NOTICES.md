# 第三方依赖与资源声明

自有代码采用仓库根目录的MIT许可证，不覆盖第三方。这里仅记录实际接入的内容；已选但尚未接入的技术不能被写成已经随产品交付。

## 核心与CRS依赖

基础值与运行时使用标准C++及对应工具链/线程运行库；CRS后端静态接入下表内容。安装后的CMake包从自身安装布局解析PROJ/SQLite静态库及必要系统链接项，不向调用者传递PROJ的C++17编译要求。SDK没有Qt、Catch2或Python依赖；工具链运行库的部署仍须遵守相应平台许可。

| 名称 | 固定来源与配置 | 许可及交付边界 |
| --- | --- | --- |
| PROJ 9.9.0及数据库 | [OSGeo发布](https://github.com/OSGeo/PROJ/releases/tag/9.9.0)，源包预期长度/SHA-256见`dependencies/sources.lock.json`；静态、关闭网络/TIFF/应用/自测/隐式资源路径，使用包内JSON。数据库由同包SQL及锁定SQLite生成，内容身份独立固定 | [X/MIT](https://proj.org/en/stable/about.html#license)，完整包内条款见[PROJ-COPYING](dependencies/LICENSES/PROJ-COPYING.txt)。`dependencies/crs/PatchProj.cmake`仅在独立派生树禁用环境辅助库回落、使私有VFS句柄随上下文释放；原包不变，不宣称与未修改上游二进制相同 |
| PROJ内置nlohmann/json 3.9.1 | 与PROJ源包同源固定；原头文件SHA-256为`1c6a0b5ff46e5967201646728e22df59185c84191f99e056c0194b4ab46160a4`；仅内部JSON使用，不暴露到公开接口 | MIT，原版权及完整许可在[内置组件声明](dependencies/LICENSES/PROJ-BUNDLED-NOTICES.txt)；不擅自换为系统JSON或其他版本 |
| PROJ内置nn、LRUCache11及geodesic | 同一PROJ包内`include/proj/nn.hpp`、`include/proj/internal/lru_cache.hpp`及`src/geodesic.c`，随PROJ编译，不作为另行下载的库 | nn为Apache-2.0，附[完整条款](dependencies/LICENSES/Apache-2.0.txt)；LRUCache11为ISC式条款，geodesic为MIT/X11。原始公开版权/许可块均保留在内置组件声明，不因项目隐私规则删改上游合法声明 |
| SQLite 3.54.1 | [官方amalgamation](https://sqlite.org/download.html)，预期长度及**SHA3-256**见产品锁；静态、线程安全、禁任意扩展/映射文件，临时工作仅内存。sqlite3工具仅用于显式准备，不进CoreSdk | [公共领域声明](https://sqlite.org/copyright.html)，包内[原始声明](dependencies/LICENSES/SQLite-DEDICATION.txt)保留；这里只支撑PROJ数据库，不启用地图业务缓存 |

上述文本随CoreSdk安装到`share/licenses/MapWeaver/third-party/`；固定数据库及资源清单安装到`share/mapweaver/`。资源摘要是内容身份，不是防伪签名。后续完整应用、其他依赖、补充资源及平台分发仍需分别核对，不能把本表当作全部产品许可组合已完成。

B资源研究中的PROJ独立观察派生与上述正式CRS产物分开。`dependencies/operation/PatchProj.cmake`及对应manifest分别限定查询、数据库寿命、context错误状态和DMS小数点profile；DMS仅将具名局部函数的一次CRT调用转交原PROJ前缀函数，明确是修改版，不冒称未修改上游，也不表示已经交付私有重投影后端。所有原版权及许可块保留，不复制QGIS代码或引入新的数值依赖。

## 私有重投影候选数值依赖

Boost.Multiprecision1.92.0的纯C++整数/有理数后端来自[固定官方源包](https://archives.boost.io/release/1.92.0/source/boost_1_92_0.tar.bz2)；发布者元数据、长度/SHA-256见产品源码锁。只在私有C++14数值实现使用，自定义allocator不修改上游源文件或宿主全局分配器；不采用GMP/MPFR、Boost.Geometry/CGAL，不增加DLL或将Boost类型/头路径导出到公开SDK。

完整原始[Boost Software License 1.0](dependencies/LICENSES/Boost-LICENSE_1_0.txt)与每份所选原头文件中的版权/许可声明保留。独立候选准备器复制编译实际需要的未修改头文件闭包及许可，逐文件摘要核对，拒绝缺失、篡改或清单外头文件；不把整份Boost树安装成产品。这里只声明已使用的私有候选，不声称已经进入正式CoreSdk/Application；正式接入及移位安装须按后续任务补齐相同许可与静态闭包核验。

## 匿名HTTP/TLS依赖与信任资源

| 名称 | 固定来源与配置 | 许可及交付边界 |
| --- | --- | --- |
| curl 8.23.0 | [维护者发布](https://github.com/curl/curl/releases/tag/curl-8_23_0)，预期长度/SHA-256见产品锁；静态、HTTP/HTTPS及HTTP/1.1、线程解析、固定OpenSSL，禁代理/认证/Cookie/netrc/DoH和隐式配置 | curl许可，包内完整文本见[curl-COPYING](dependencies/LICENSES/curl-COPYING.txt)。[私有适配](dependencies/network/PatchCurl.cmake)在单独派生树约束线程栈/真实join、逐请求DNS拥有者和环境密钥日志；随后仅改静态对象的私有符号名称，不冒充未修改上游二进制 |
| OpenSSL 3.5.9 | [维护者发布](https://github.com/openssl/openssl/releases/tag/openssl-3.5.9)，静态、无DSO/模块/engine/legacy/自动配置，固定构建；库的私有全局初始化和分配状态通过静态符号隔离，不接管宿主未加前缀的OpenSSL | Apache-2.0，实际包内[完整文本](dependencies/LICENSES/OpenSSL-LICENSE.txt)。原始源码不改；[对象名称适配](dependencies/network/NamespaceArchives.pl)及Windows COFF辅助记录保留器随本仓库提供，不引入新DLL。不能据此保证任意宿主版本/工具链均已兼容 |
| zlib 1.3.2 | [官方源包](https://zlib.net/)，静态，用于私有HTTP流式解码及libpng像素解压，均通过受控分配回调；不启用curl自动正文解压 | zlib许可，实际包内[完整文本](dependencies/LICENSES/zlib-LICENSE.txt)；不修改源包，不安装其测试或命令行工具 |
| Mozilla CA 2026-10-20 | [固定PEM](https://curl.se/ca/cacert-2026-10-20.pem)，原样随`ca.pem`交付，源包锁固定200116字节及SHA-256；旁置清单是内容完整性检查，不是防伪签名 | [CA来源及许可说明](https://curl.se/docs/caextract.html)、[MPL-2.0完整条款](dependencies/LICENSES/MPL-2.0.txt)。未修改的PEM本身就是随包提供的可读源形式；相同固定文件可从上述来源取得。不得删除其来源说明，也不能把这份CA集合等同于浏览器全部名称约束/撤销策略 |

上述完整许可文本同样随CoreSdk安装；产品资源仅有具名PEM/清单，不安装OpenSSL命令行、便携Perl、NASM、binutils、测试证书/密钥或整个准备前缀。工具只用于显式准备，分别保留官方便携包内许可，不是SDK运行依赖。普通配置/构建不联网下载。

## WMS能力XML依赖

Expat 2.9.0来自[维护者固定发布](https://github.com/libexpat/libexpat/releases/tag/R_2_9_0)，源包长度与发布者SHA-256在获取前固定于产品锁。采用C99静态库、动态MSVC CRT及UTF-8源码解释，开启命名空间与可控实体接口，关闭工具、示例、测试、文档构建及可选模糊测试；不修改上游源码。实际包内[MIT完整许可](dependencies/LICENSES/Expat-COPYING.txt)随CoreSdk安装，SDK导出静态链接闭包，不安装Expat工具或测试资料。

XML语法/编码/命名空间由Expat处理，自有适配层负责WMS版本/继承/来源、项目预算和停止策略。采用解析器级分配回调，不替宿主设置库级allocator；外部DTD标识不授权读取外部资源。只接纳WMS1.1.1的`VendorSpecificCapabilities EMPTY`内部声明并记录诊断；自定义实体、其他内部模型、ATTLIST及notation仍拒绝。该配置及所执行Windows接入不等于完整XML/WMS规范认证或任意宿主版本兼容。

## PNG像素依赖

libpng 1.6.59来自[维护者发布](https://sourceforge.net/projects/libpng/files/libpng16/1.6.59/)，获取前按[官方发布页](https://www.libpng.org/pub/png/libpng.html)固定1074540字节及SHA-256，准确清单见`dependencies/sources.lock.json`。采用静态库、同配置动态MSVC CRT及既有固定zlib；关闭共享库、工具及上游测试，只从显式前缀链接，不借用GUI或宿主图片插件。源包不修改，包内[原始许可](dependencies/LICENSES/libpng-LICENSE.txt)与固定标签原文逐字节核对并随CoreSdk安装。

PNG结构/CRC、过滤、Adam7和样本读取由libpng处理；自有C叶子通过其元数据/分配/错误接口保留主颜色解释、取消与预算，`longjmp`不越过C++拥有对象。当前只接静态8位RGB/RGBA及可解释sRGB，不表示任意PNG、ICC或其他格式已经实现。完整首版仍保留JPEG、WebP、GIF、TIFF/GeoTIFF和BMP目标，后续逐项接入及核验，不由本片选择替代它们的后端。

## GDAL重投影依赖

GDAL 3.13.3固定源包身份见`dependencies/sources.lock.json`，来自[维护者发布](https://github.com/OSGeo/gdal/releases/tag/v3.13.3)。正式私有C++17后端复用已有窄核派生：`dependencies/warp/Kernel.patch`与具名接缝只适配所用核的采样、有效性、停止和分配协议，不将修改版冒称未修改上游；PROJ/SQLite按普通正式依赖使用，不接入完整资源研究后端或数值证明器。实际配置关闭插件、可选驱动及独立网络/外部codec，静态闭包随CoreSdk导出，不向核心调用者传播GDAL头或C++17要求。

固定原包完整[GDAL/OGR许可及内置归属](dependencies/LICENSES/GDAL-LICENSE.txt)逐字节保留并随安装交付；该文本覆盖的上游范围比当前启用部分更广，不冒称最小SBOM。现有核保持原版权和许可，QGIS只作参考、不复制其GPL实现。产品使用与旧严格资源/数学契约的接受是两件事，后者未证不能写成通过。

## 正式应用Qt依赖

QtBase 6.12.0来自[官方发布归档及摘要](https://download.qt.io/archive/qt/6.12/6.12.0/submodules/qtbase-everywhere-src-6.12.0.tar.xz.mirrorlist)，获取前固定51220268字节及SHA-256，准确身份见产品锁。应用动态链接Core/Gui/Widgets，Windows采用同配置动态CRT和原生平台插件；不引入Qt Network、Quick/WebEngine或Qt OpenGL模块。源包不修改，独立派生构建目录仅供准备；`INPUT_opengl=no`关闭相关动态选择，`windeployqt`因依赖Network而不进入窄模块构建。

所选模块采用LGPL-3.0许可选项，原始Qt许可、相关内置组件版权/许可与归属资料、完整未修改对应源包、无原构建路径的重建及动态库替换说明由准备器具名生成，并随Application安装到`share/licenses/MapWeaver/qt6-base/`。公开依据见[Qt许可](https://doc.qt.io/qt-6/licensing.html)及[LGPL义务](https://www.qt.io/development/open-source-lgpl-obligations)。该原始QtBase资料集合范围比选中的运行模块更广，不伪称精简后的产品SBOM；完整上游源码中的自测不等于安装本项目测试或QtTest运行库。MapWeaver自有MIT不覆盖或限制这些第三方权利，未对Qt共享库增加运行时哈希锁定。

Qt构建工具及测试模块与正式运行时分开；工具的GPL与Qt例外按原始文本保留，不安装到Application或CoreSdk。CoreSdk仍只导出无Qt的核心静态闭包，不附Qt目标/头文件或Qt对应源码。当前具名安装验证不是任意平台/模块/正式发布组合的全范围许可认证。

## 测试专用依赖

| 名称 | 固定来源与校验 | 许可及边界 |
| --- | --- | --- |
| Catch2 3.16.1 | [维护者发布](https://github.com/catchorg/Catch2/releases/tag/v3.16.1)，两个amalgamated文件的预期长度/SHA-256见源码树`tests/dependencies/sources.lock.json`；标签解析到提交`08092139210881f01a34e60c5f2fd6afa0ea4024` | BSL-1.0，源码树`tests/dependencies/LICENSES/BSL-1.0.txt`核对[固定版本原文](https://github.com/catchorg/Catch2/blob/08092139210881f01a34e60c5f2fd6afa0ea4024/LICENSE.txt)；只进入独立测试依赖前缀，不安装到应用或CoreSdk |
| QtTest 6.12.0 | 同一已校验QtBase源包与构建暂存；测试准备器核对真实Core库SHA-256后只发布Test头/库/CMake及其专用元数据 | 按同源Qt许可选择，仅在测试前缀使用；实际GUI测试为C++17，QtTest DLL与同版本/配置Core DLL一起验证，不进入Application运行时或CoreSdk |

后续产品批次实际接入其他图像格式、Qt附加模块及其他库时，必须同步补全其实际配置、源码/资源来源和完整许可材料，不能用本表替代尚未进行的审查。
