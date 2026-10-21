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

## 测试专用依赖

| 名称 | 固定来源与校验 | 许可及边界 |
| --- | --- | --- |
| Catch2 3.16.1 | [维护者发布](https://github.com/catchorg/Catch2/releases/tag/v3.16.1)，两个amalgamated文件的预期长度/SHA-256见源码树`tests/dependencies/sources.lock.json`；标签解析到提交`08092139210881f01a34e60c5f2fd6afa0ea4024` | BSL-1.0，源码树`tests/dependencies/LICENSES/BSL-1.0.txt`核对[固定版本原文](https://github.com/catchorg/Catch2/blob/08092139210881f01a34e60c5f2fd6afa0ea4024/LICENSE.txt)；只进入独立测试依赖前缀，不安装到应用或CoreSdk |

后续产品批次实际接入Qt、网络、像素及其他库时，必须同步补全其实际配置、源码/资源来源和完整许可材料，不能用本表替代尚未进行的审查。
