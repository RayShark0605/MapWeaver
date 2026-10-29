# 在用GDAL低级核的独立回归

此工程编译正式产品同一份 `KernelBridge`、`KernelHooks` 和 `KernelMemory`，验证当前受控GDAL核的分配、停止、寿命及普通最近邻/双线性语义。它不实现另一套重投影产品；完整目标面积积分、Automatic、非线性映射、SDK和GUI由正式产品测试覆盖，见[构建说明](../../docs/BUILDING.md)。

旧默认Warp对照工程、私有操作后端、Boost精确面积、区间证明及其原始库观测/专用准备器已退役；本工程不再查找Boost或构建旧面积提供器。历史No-Go只解释原默认Warp路径，不改写为当前受控核不可用。

## 显式准备与运行

所有变量由调用者提供为独立位置；不把构建输出覆盖到源码、依赖或SDK前缀。使用已准备的固定GDAL原包和产品依赖，`Prepare`是显式动作；普通configure只核对候选缓存，不下载或构建三方库。

```powershell
cmake "-DMAPWEAVER_KERNEL_ROOT=$kernelRoot" "-DMAPWEAVER_CORE_DEPENDENCY_PREFIX=$coreDependencyPrefix" "-DMAPWEAVER_KERNEL_ARCHIVE=$gdalArchive" -DMAPWEAVER_KERNEL_ACTION=Prepare -P dependencies/warp/Prepare.cmake
cmake -S tests/warp_kernel -B "$kernelBuild" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DMAPWEAVER_KERNEL_ROOT=$kernelRoot" "-DMAPWEAVER_CORE_DEPENDENCY_PREFIX=$coreDependencyPrefix" "-DMAPWEAVER_CORE_SDK_PREFIX=$coreSdkPrefix" "-DMAPWEAVER_CORE_SOURCE_DIRECTORY=$sourceDirectory" "-DMAPWEAVER_TEST_DEPENDENCY_PREFIX=$testDependencyPrefix" "-DMAPWEAVER_KERNEL_ARCHIVE=$gdalArchive" "-DPython3_EXECUTABLE=$pythonExecutable"
cmake --build "$kernelBuild" --parallel 2
ctest --test-dir "$kernelBuild" --output-on-failure --no-tests=error
```

`accepted-kernel.json`只证明候选准备身份。configure核对实际导入库、固定原包及patch/接缝身份，不能拿旧缓存或另一份库冒充。`MAPWEAVER_KERNEL_MEMORY_ONLY=ON`仅执行原账本分配和Windows物理释放观察，不等于真实核回归通过。

## 保留的验证

- 真实核分配及拒额、非均匀源与非恒等回调、有效性mask、两原账本并发、取消/绝对期限及清理屏障。
- 最近邻的半开边界、无效中心不能借邻居，以及双线性缺失邻居保持零贡献。
- 原生分配故障驱动按真实基线逐点创建子进程，要求准确状态、未发布输出和真实退额；fatal、超时或坏JSON都算失败，不设置WILL_FAIL/skip。
- 测试专用 `NewObserver` 只在独立测试程序中使用，不进入产品或SDK，不宣称观测全部C/OS申请。
- Windows核状态测试核对实际free前后的原账本、跨线程最后释放、复制/移动和构造失败回滚。观察未成立时的专用退出必须由控制测试识别，不能算后端成功。

构建、自动测试、实际产品运行及平台验收分开报告。独立核回归不能代替完整产品测试，也不把历史测试计数搬作当前通过结果；准确阶段与验证范围仅由[项目状态](../../docs/STATUS.md)维护。
