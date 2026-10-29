# 构建、安装与验证

## 边界

核心是C++14静态库，官方GUI单独使用C++17和动态Qt。常规构建只使用调用者明确指定、事先准备的依赖，不联网下载、不借用其他GIS安装。本文是操作入口，不是平台通过声明；当前结果、失败和未验组合统一见仓库的项目状态。

首批工具链基线为Windows 11 x64/MSVC 2022、Ubuntu 24.04 LTS x86_64/GCC 13，CMake 3.28+/Ninja。Release与Debug使用各自依赖前缀和独立构建/安装目录；Windows分别使用动态CRT `/MD`、`/MDd`，不能混用。没有准备Debug依赖时不得把Release库改名或改为C++17来绕过错误。Linux入口存在不等于已在Linux构建或运行。

## 显式准备依赖

在源码根目录运行。Windows先在当前终端加载MSVC x64开发环境，不修改全局PATH；下列尖括号必须替换为已有工具的绝对路径。

```powershell
cmake -DMAPWEAVER_DEPENDENCY_GROUP=crs -DMAPWEAVER_CONFIGURATION=Release -P dependencies/Prepare.cmake
cmake -DMAPWEAVER_DEPENDENCY_GROUP=network -DMAPWEAVER_CONFIGURATION=Release "-DMAPWEAVER_PERL_EXECUTABLE=<native-perl-absolute-path>" "-DMAPWEAVER_NM_EXECUTABLE=<gnu-nm-absolute-path>" "-DMAPWEAVER_NASM_EXECUTABLE=<nasm-absolute-path>" -P dependencies/Prepare.cmake
cmake -DMAPWEAVER_DEPENDENCY_GROUP=wms -DMAPWEAVER_CONFIGURATION=Release -P dependencies/Prepare.cmake
cmake -DMAPWEAVER_DEPENDENCY_GROUP=pixels -DMAPWEAVER_CONFIGURATION=Release -P dependencies/Prepare.cmake
cmake -DMAPWEAVER_DEPENDENCY_GROUP=warp -DMAPWEAVER_CONFIGURATION=Release -P dependencies/Prepare.cmake
cmake -DMAPWEAVER_DEPENDENCY_GROUP=gui -DMAPWEAVER_CONFIGURATION=Release -P dependencies/Prepare.cmake
```

仅SDK不需要最后一条。固定源与资源身份由`dependencies/sources.lock.json`维护；失败不换版本、不自行生成“可信预期哈希”。原包、派生源码、构建和发布前缀分开保存在忽略目录。Qt内部可选zstd压缩显式关闭，使用已有bundled zlib，不自动引入宿主额外动态库；Windows SDK ICU属于已选系统平台依赖。Qt源码准备仍需要上游构建工具；它与普通产品构建关闭测试后不需要Python/QtTest是不同边界。Linux网络准备须显式提供`MAPWEAVER_OPENSSL_TARGET`及`MAPWEAVER_OBJCOPY_EXECUTABLE`，不用Windows的NASM参数。

GDAL准备复用固定源及既有窄核适配，默认在独立忽略目录构建，再发布头/静态库到产品前缀；也可显式给出`MAPWEAVER_KERNEL_ROOT`复用身份匹配的已有准备。`MAPWEAVER_DEPENDENCY_INSTALL_PREFIX`可为各准备组选择独立绝对输出前缀，需先在同前缀准备其前置库；不会为不同GDAL库或头文件覆盖已有内容。当前warp准备只验Release，Debug不会静默混用Release库。普通产品配置只消费显式前缀，不依赖研究目录的隐含库。

## 不带测试的正式构建

```powershell
cmake -S . -B build/core-release -G Ninja -DCMAKE_BUILD_TYPE=Release "-DMAPWEAVER_DEPENDENCY_PREFIX=$PWD/.local/deps/product/Release" -DMAPWEAVER_BUILD_GUI=OFF -DMAPWEAVER_BUILD_TESTS=OFF -DMAPWEAVER_BUILD_EXAMPLES=OFF
cmake --build build/core-release
cmake --install build/core-release --prefix out/sdk-release --component CoreSdk

cmake -S . -B build/gui-release -G Ninja -DCMAKE_BUILD_TYPE=Release "-DMAPWEAVER_DEPENDENCY_PREFIX=$PWD/.local/deps/product/Release" -DMAPWEAVER_BUILD_GUI=ON -DMAPWEAVER_BUILD_TESTS=OFF -DMAPWEAVER_BUILD_EXAMPLES=OFF
cmake --build build/gui-release
cmake --install build/gui-release --prefix out/application-release --component Application
```

CoreSdk不查找Qt、Catch2、Python或Perl。GUI关闭测试后只需要产品Qt，不查QtTest/Catch2/Python/Perl。准备依赖阶段的工具需求不传入使用者。示例可通过`MAPWEAVER_BUILD_EXAMPLES=ON`随源码构建，或从移位后的SDK独立构建，见同目录`SDK.md`。

Application入口为`bin/MapWeaver`，Windows带`.exe`。默认固定资源位置是程序相邻的`../share/mapweaver`；`--resources <absolute-directory>`显式覆盖，`--config <file>`选择连接目录。测试/试用时使用独立配置路径，避免读取或改写真实用户目录。关闭须等待程序自身完成异步收束，不以强杀代替退出验证。

## 测试依赖与全量验证

```powershell
cmake -DMAPWEAVER_CONFIGURATION=Release -P tests/dependencies/Prepare.cmake
$bootstrap = (Get-Content .local/deps/network-Release-bootstrap.txt -Raw).Trim()
cmake -DMAPWEAVER_TEST_DEPENDENCY_GROUP=network -DMAPWEAVER_CONFIGURATION=Release "-DMAPWEAVER_NETWORK_BOOTSTRAP=$bootstrap" -P tests/dependencies/Prepare.cmake
cmake -DMAPWEAVER_TEST_DEPENDENCY_GROUP=gui -DMAPWEAVER_CONFIGURATION=Release -P tests/dependencies/Prepare.cmake
cmake --preset win-core "-DPython3_EXECUTABLE=<python-3.12-or-later-absolute-path>" "-DMAPWEAVER_TEST_PERL=<native-perl-absolute-path>"
cmake --build --preset win-core
ctest --preset win-core --output-on-failure --no-tests=error
cmake --preset win-gui "-DPython3_EXECUTABLE=<python-3.12-or-later-absolute-path>" "-DMAPWEAVER_TEST_PERL=<native-perl-absolute-path>"
cmake --build --preset win-gui
ctest --preset win-gui --output-on-failure --no-tests=error
```

对应Linux预设为`linux-core`和`linux-gui`，执行前仍需对应平台的实际依赖。测试Python、Catch2、QtTest、宿主HTTPS参考库和证书工具只在测试前缀；测试临时信任根不安装到系统。`product_loop`测试使用生产控件、安装后资源/Qt运行库及明确测试平台插件，不是已安装正式进程的原生输入证明；后者按仓库`tests/manual/windows-product-loop.md`另行执行。回执按构建、SDK、控件、独立进程、原生输入、DPI/字体分别标识，未运行不得汇总为通过。

## 安装清单与发布限制

| 组件 | 包含 | 不包含 |
| --- | --- | --- |
| CoreSdk | 公开头文件、静态核心及具名静态链接闭包、CMake导出、固定资源、构建/SDK说明、正常示例源码和许可 | Qt、测试源码/运行库、证书私钥、工具及原始日志 |
| Application | 正式程序、Qt Core/Gui/Widgets动态库、对应原生平台插件、固定资源、说明和完整许可/对应Qt源码 | QtTest、Catch2、测试平台插件、测试夹具、私钥及准备工具 |

固定资源为`proj.db`、`crs-resources.txt`、`ca.pem`、`network-resources.txt`；资源目录显式定位且身份核验，不搜索宿主PROJ/系统CA，不运行时下载格网。Qt对应源包、原始许可和通用重建/替换说明在`share/licenses/MapWeaver/qt6-base`。上游源码包自身包含的自测源码不等于向产品安装测试运行时。动态链接不是完整发布义务自动满足的保证。

本批次不自动打包或安装系统VC运行库、不承诺任意宿主版本ABI；运行环境依赖、Linux系统库、安装器/签名及正式发布组合仍须逐项核验。缺失依赖、失败输出和第三方警告应保留，不通过禁警告、伪造资源或修改验收阈值掩盖。
