# 第三方依赖与资源声明

自有代码采用仓库根目录的MIT许可证，不覆盖第三方。这里仅记录实际接入的内容；已选但尚未接入的技术不能被写成已经随产品交付。

## 基础核心

基础值与运行时仅依赖标准C++及对应工具链/线程运行库；安装后的CMake包解析标准线程链接闭包。SDK没有Qt、Catch2或Python依赖；工具链运行库的部署仍须遵守相应平台许可。

## 测试专用依赖

| 名称 | 固定来源与校验 | 许可及边界 |
| --- | --- | --- |
| Catch2 3.16.1 | [维护者发布](https://github.com/catchorg/Catch2/releases/tag/v3.16.1)，两个amalgamated文件的预期长度/SHA-256见源码树`tests/dependencies/sources.lock.json`；标签解析到提交`08092139210881f01a34e60c5f2fd6afa0ea4024` | BSL-1.0，源码树`tests/dependencies/LICENSES/BSL-1.0.txt`核对[固定版本原文](https://github.com/catchorg/Catch2/blob/08092139210881f01a34e60c5f2fd6afa0ea4024/LICENSE.txt)；只进入独立测试依赖前缀，不安装到应用或CoreSdk |

后续产品批次实际接入Qt、网络、像素或坐标库时，必须同步补全其实际配置、源码/资源来源和完整许可材料，不能用本表替代尚未进行的审查。
