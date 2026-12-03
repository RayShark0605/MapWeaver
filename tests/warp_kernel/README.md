# 在用GDAL低级核的独立回归

此工程是安装后 SDK 的 C++14 私有接缝调用者：直接使用 SDK 中的 `KernelBridge`、`KernelHooks`、`KernelMemory` 和 GDAL，不从工作树另编一套桥或另链一份同名 GDAL。它验证实际核的分配、停止、寿命和普通最近邻/双线性；完整目标面积积分、Automatic、非线性映射和 GUI 仍由[正式产品测试](../../docs/BUILDING.md)覆盖。

旧默认Warp对照工程、私有操作后端、Boost精确面积、区间证明及其原始库观测/专用准备器已退役；本工程不再查找Boost或构建旧面积提供器。历史No-Go只解释原默认Warp路径，不改写为当前受控核不可用。

## 显式准备与运行

先按[构建说明](../../docs/BUILDING.md)准备 Release 依赖并安装同一构建的 CoreSdk；下列变量均使用绝对路径。`$kernelRoot` 是本仓库 `.local/p3-m01-b/` 下独立的证据子目录，不与产品依赖、SDK 安装或测试构建重叠。普通 configure 仅读取已有归档、收据和 SDK，不下载或构建 GDAL。

```powershell
New-Item -ItemType Directory -Path $kernelRoot -Force | Out-Null
cmake -S tests/warp_kernel -B "$kernelBuild" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DMAPWEAVER_KERNEL_ROOT=$kernelRoot" "-DMAPWEAVER_CORE_DEPENDENCY_PREFIX=$coreDependencyPrefix" "-DMAPWEAVER_CORE_SDK_PREFIX=$coreSdkPrefix" "-DMAPWEAVER_CORE_SOURCE_DIRECTORY=$sourceDirectory" "-DMAPWEAVER_TEST_DEPENDENCY_PREFIX=$testDependencyPrefix" "-DMAPWEAVER_KERNEL_ARCHIVE=$gdalArchive" "-DPython3_EXECUTABLE=$pythonExecutable"
cmake --build "$kernelBuild" --parallel 2
ctest --test-dir "$kernelBuild" --output-on-failure --no-tests=error
```

- **现行产品（MEM＋GTiff）。** configure 核对固定 GDAL 原包与锁清单，用制备端同一规则复核 `share/mapweaver-backend-private/gtiff-build.json`、配方、补丁、私有接缝头、随包声明和归档。SDK 实际链接的 GDAL 摘要还必须等于该收据；不再为此测试制备 MEM-only 库。
- **历史 MEM-only。** 仅在对应的历史依赖前缀无 GTiff 收据、已有 `$kernelRoot/accepted-kernel.json` 且其受验证的库与旧 SDK 内 GDAL 摘要一致时，才可测试那一组合；不同的 SDK 明确拒绝，不混链、不用旧收据证明现行产品通过。单有任何一种收据均非运行通过。
- **证据。** `admission-identity.json` 列出实际 SDK Core、桥、GDAL、原包和适用收据；原生分配故障报告记录它们的 SHA-256。`MAPWEAVER_KERNEL_MEMORY_ONLY=ON` 仅执行原账本分配和 Windows 物理释放观察，不等于真实核回归通过。

## 保留的验证

- 真实核分配及拒额、非均匀源与非恒等回调、有效性mask、两原账本并发、取消/绝对期限及清理屏障。
- 最近邻的半开边界、无效中心不能借邻居，以及双线性缺失邻居保持零贡献。
- 原生分配故障驱动按真实基线逐点创建子进程，要求准确状态、未发布输出和真实退额；fatal、超时或坏JSON都算失败，不设置WILL_FAIL/skip。
- 测试专用 `NewObserver` 只在独立测试程序中使用，不进入产品或SDK，不宣称观测全部C/OS申请。
- Windows核状态测试核对实际free前后的原账本、跨线程最后释放、复制/移动和构造失败回滚。观察未成立时的专用退出必须由控制测试识别，不能算后端成功。

构建、自动测试、实际产品运行及平台验收分开报告。独立核回归不能代替完整产品测试，也不把历史测试计数搬作当前通过结果；准确阶段与验证范围仅由[项目状态](../../docs/STATUS.md)维护。
