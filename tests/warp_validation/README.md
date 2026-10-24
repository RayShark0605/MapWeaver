# 有界Warp后端验证

这是独立测试工程，不是地图产品、公开SDK或另一套图像后端。范围由[批准设计](../../docs/superpowers/specs/2026-10-23-warp-backend-validation-design.md)和[实施计划](../../docs/superpowers/plans/2026-10-23-warp-backend-validation.md)约束；阶段、执行进度与未验范围仅见[项目状态](../../docs/STATUS.md)。

## 隔离与显式输入

测试入口不由正式顶层构建/CTest预设自动包含。验证源码、资源和脚本留本目录，原包、原始解压、派生、构建、安装及回执位于忽略的`.local/warp-validation/`，不回写已有产品或测试依赖前缀，不进入CoreSdk/Application。普通配置/构建不联网；只有明确调用`dependencies/Prepare.cmake`才可能获取固定源包。

锁源使用官方发布资产的长度/SHA-256，不使用自动生成源码压缩包或下载后自产摘要作为可信预期。`CheckCache`只验证已有缓存，缺缓存明确失败，不下载；坏缓存在解压/构建前失败。准备入口拒绝验证根外路径及与显式依赖前缀相交的输出位置。

准备子进程如需调用者已有代理，应由调用者显式传入该进程，不更改全局设置或正式Runtime网络策略；源URL、TLS验证和固定摘要不能因传输失败而改变。实际GDAL缓存中额外内部编解码库启用会在构建前拒绝；每次准备使用独立attempt回执，不覆盖先前失败日志。

`scripts/check_lock.py --self-test`执行真实准备入口的副作用检查，并验证`check_isolation.py`对输入内容变更的检测。合成文件和失败记录保留在验证树的`self-tests/`，不接触真实用户配置。隔离清单只读取明确给出的仓库内前缀及正式源码，不扫描用户目录。

## 命令

在仓库根、已加载MSVC x64环境的终端运行。先将`$pythonExecutable`设为调用者选择的Python3.12及以上绝对路径；不得把某个本机位置写回共享文件。所有原生`-D`参数整体引用，避免PowerShell拆分路径值。

```powershell
$validationRoot = Join-Path $PWD '.local/warp-validation'
$coreDependencyPrefix = Join-Path $PWD '.local/deps/product/Release'
$coreSdkPrefix = Join-Path $validationRoot 'core-sdk'
& $pythonExecutable -B tests/warp_validation/scripts/check_lock.py --self-test
& $pythonExecutable -B tests/warp_validation/scripts/check_isolation.py --capture "$validationRoot/evidence/initial-inputs.json" --prefix $coreDependencyPrefix --prefix (Join-Path $PWD '.local/deps/tests/Release')
cmake "-DMAPWEAVER_VALIDATION_ROOT=$validationRoot" "-DMAPWEAVER_CORE_DEPENDENCY_PREFIX=$coreDependencyPrefix" '-DMAPWEAVER_VALIDATION_VARIANT=Baseline' -P tests/warp_validation/dependencies/Prepare.cmake
cmake --install .local/build/win-core --prefix $coreSdkPrefix --component CoreSdk
cmake -S tests/warp_validation -B "$validationRoot/build/baseline" -G Ninja '-DCMAKE_BUILD_TYPE=Release' "-DPython3_EXECUTABLE=$pythonExecutable" "-DMAPWEAVER_VALIDATION_ROOT=$validationRoot" "-DMAPWEAVER_CORE_DEPENDENCY_PREFIX=$coreDependencyPrefix" "-DMAPWEAVER_CORE_SDK_PREFIX=$coreSdkPrefix" "-DMAPWEAVER_CORE_SOURCE_DIRECTORY=$PWD" "-DMAPWEAVER_TEST_DEPENDENCY_PREFIX=$PWD/.local/deps/tests/Release" '-DMAPWEAVER_VALIDATION_VARIANT=Baseline'
cmake --build "$validationRoot/build/baseline"
ctest --test-dir "$validationRoot/build/baseline" -L characterization --output-on-failure --no-tests=error
& $pythonExecutable -B tests/warp_validation/scripts/check_isolation.py --compare "$validationRoot/evidence/initial-inputs.json"
```

已有快照不能覆盖；新一轮验证使用新的明确回执文件名。原始日志、工具/配置、绝对路径、输入前缀身份等只留忽略目录。未适配和Adapted来源/构建/安装及证据分别保存，不能相互覆盖或串用。

Adapted准备只把同一原包的新副本交给`ApplyInstrumentation.cmake`，仅在验证树内具名`derived-*`根应用固定身份的单文件相对patch；原包与Baseline不变。应用前后逐字节核验，后续准备拒绝不同轮次身份。patch按LF保留；局部属性只允许unified-diff语法必需的空上下文行，内部新增行仍由`git apply --whitespace=error-all`检查。应用时仅该Git子进程关闭自动换行转换，不改用户/仓库配置。

该唯一patch只接管派生库具名VSI malloc/calloc/realloc/free及所验Windows对齐分配入口，当前线程决定新块域，已有块重分配/释放查询原拥有者。索引只属于验证进程，不替换宿主全局allocator；未见真实free的初始化块保留原账本，不靠进程级cleanup或销毁观察门面伪造归零。索引/STL/PROJ/SQLite/系统等未覆盖开销持续标未证，不能把这部分计量称作总预算保证。

## 结果解释

`characterization`只代表验证程序及具名行为观察，`contract`才对照本项目严格要求；两者不能混报。默认库行为符合源码预测也不等于目标像元面积、有效性或预算要求通过；数学真值与源码预测不能代填运行输出。正常透明、独立无效、源外边界、部分覆盖、失败和停止分别记录。

已证明范围、未满足范围、未覆盖分配/不可中断区段必须分列。完整B的通用源窗口/曲边积分、公开接口和GUI接线不在本片，不因测试桥运行成功而宣称产品已支持客户端重投影。固定GDAL源码的原始许可和最小派生差异保留来源，不能复制QGIS GPL代码进入本工程。

`report`只检查报告逻辑；`fault`串行启动三个具名独立故障进程，保存原退出和超时。发生fatal或未证时驱动返回2、CTest仍非零，不用预期失败吸收。即使同组另两个注入后像素正确，也不为中间访问违例签发可恢复OOM保证。

生命周期测试用transformer、已固定的pre-chunk和桥清理三个事件屏障，输出只在终态决定后提交；候选像素的租约随真实存活保留。`isQuiescent`只说明本次同步桥不再访问输入/候选，外层worker仍须真实join后才能Destroy。DeadlineExceeded是明确原因注入，不是自动墙钟计时器或正式会话截止期限接线；未覆盖的打包/原生调用/核内及清理区段继续列未证。

双操作用例仅直接观察取消、输出和Core共存，未读取真实双操作各自账本及销毁期间的退额；串行切换分配域的原语用例不能替代该证明。报告因此不因Adapted变体或共存用例成功而将V07晋级，两个变体都保留为未证。

## 完整重放与报告

先完成上面的Baseline准备/配置。Adapted使用另一份全新构建目录，不能复制Baseline缓存或在原目录切换变体：

```powershell
cmake '-DMAPWEAVER_VALIDATION_VARIANT=Adapted' "-DMAPWEAVER_VALIDATION_ROOT=$validationRoot" "-DMAPWEAVER_CORE_DEPENDENCY_PREFIX=$coreDependencyPrefix" -P tests/warp_validation/dependencies/Prepare.cmake
cmake -S tests/warp_validation -B "$validationRoot/build/adapted" -G Ninja '-DCMAKE_BUILD_TYPE=Release' '-DMAPWEAVER_VALIDATION_VARIANT=Adapted' "-DPython3_EXECUTABLE=$pythonExecutable" "-DMAPWEAVER_VALIDATION_ROOT=$validationRoot" "-DMAPWEAVER_CORE_DEPENDENCY_PREFIX=$coreDependencyPrefix" "-DMAPWEAVER_CORE_SDK_PREFIX=$coreSdkPrefix" "-DMAPWEAVER_CORE_SOURCE_DIRECTORY=$PWD" "-DMAPWEAVER_TEST_DEPENDENCY_PREFIX=$PWD/.local/deps/tests/Release"
```

原输入快照只在第一次初始化时创建，之后仅比较，不能覆盖旧快照消除差异。`run_validation.py`直接对固定发布包中的文件计算期望摘要，核原解压、Baseline和唯一派生、实际驱动/CRT配置、静态库/许可与原前缀，不依赖人工创建的源码哈希清单。需要合法更新产品基线时先处理对应批准边界，而不是自动重置快照。

V08需要本轮真实产品证据；没有提供时列`Unproven`，不能只凭一个`verified:true`晋级。下面记录原生退出、日志、关闭测试配置与新轨迹；每次用新的具名目录，失败即停止，旧输出不覆盖。仍在显式MSVC环境、仓库根运行：

```powershell
$runId = [guid]::NewGuid().ToString('N')
$productEvidence = Join-Path $validationRoot "evidence/product-$runId"
$productBuild = Join-Path $validationRoot "product-no-tests-$runId"
$productTrace = Join-Path $productEvidence 'no-tests-trace.jsonl'
New-Item $productEvidence -ItemType Directory | Out-Null
$steps = @()
foreach ($preset in @('win-core', 'win-gui'))
{
    cmake --build --preset $preset *> "$productEvidence/task-6-$preset-build.log"
    $steps += @{step="$preset-build"; exit=$LASTEXITCODE}
    if ($LASTEXITCODE -ne 0) { throw "产品构建失败，保留原日志：$preset" }
    ctest --preset $preset --output-on-failure --no-tests=error *> "$productEvidence/task-6-$preset-tests.log"
    $steps += @{step="$preset-tests"; exit=$LASTEXITCODE}
    if ($LASTEXITCODE -ne 0) { throw "产品测试失败，保留原日志：$preset" }
}
cmake -S . -B $productBuild -G Ninja '-DCMAKE_BUILD_TYPE=Release' '-DMAPWEAVER_BUILD_GUI=ON' '-DMAPWEAVER_BUILD_TESTS=OFF' '-DMAPWEAVER_BUILD_EXAMPLES=OFF' "-DMAPWEAVER_DEPENDENCY_PREFIX=$coreDependencyPrefix" --trace-format=json-v1 "--trace-redirect=$productTrace" *> "$productEvidence/task-6-product-no-tests-configure.log"
$steps += @{step='product-no-tests-configure'; exit=$LASTEXITCODE}
if ($LASTEXITCODE -ne 0) { throw '关闭测试的新配置失败' }
cmake --build $productBuild --parallel 2 *> "$productEvidence/task-6-product-no-tests-build.log"
$steps += @{step='product-no-tests-build'; exit=$LASTEXITCODE}
if ($LASTEXITCODE -ne 0) { throw '关闭测试的产品构建失败' }
$snapshot = Get-Content "$validationRoot/evidence/initial-inputs.json" -Raw | ConvertFrom-Json
$receipt = @{schemaVersion=1; steps=$steps; products=$snapshot.products; buildDirectory=[IO.Path]::GetRelativePath($validationRoot,$productBuild).Replace('\','/'); trace=[IO.Path]::GetRelativePath($validationRoot,$productTrace).Replace('\','/')}
$receipt | ConvertTo-Json -Depth 8 | Set-Content "$productEvidence/product-run.json" -Encoding utf8
```

最后执行两个独立驱动，`--product-evidence`指向上述本轮回执：

```powershell
foreach ($variant in @('baseline', 'adapted'))
{
    & $pythonExecutable -B tests/warp_validation/scripts/run_validation.py --build "$validationRoot/build/$variant" --evidence "$validationRoot/evidence/$variant" --product-evidence "$productEvidence/product-run.json"
    if ($LASTEXITCODE -notin @(0, 2)) { throw "验证驱动或回执损坏：$variant" }
}
& $pythonExecutable -B tests/warp_validation/scripts/check_isolation.py --compare "$validationRoot/evidence/initial-inputs.json"
```

驱动每次建立新的`run-*`，只对已核定的独立验证构建目录执行clean-first重编译；不清理源、依赖或历史证据。它分别保留四类CTest原退出、JUnit、真实数值与具名故障进程记录，核对用例缺失/重复/skip、变体串用、数值与退出矛盾、fatal/超时被误报、运行期间输入或二进制变更。结果绑定Git HEAD加测试源码摘要、五个可执行文件、实际编译/导入、CMake/CTest/Python/编译器及固定输入摘要；工作区候选与之后提交不能凭空互换身份。生成`report.json`和`report.md`，不会使用源码预测填充运行值。

- `0`：八组的严格门槛全部有证据满足；不是正式产品或全部平台通过。
- `2`：存在`Unsatisfied`或`Unproven`，调查正常结束但后端仍是No-Go；不能改成全通过。
- `3`：构建/工具/身份、原件、输入或报告有损坏/矛盾，本轮证据不能接受。

两项`report`分别包含故障分类及聚合/身份/隔离的内部单元检查，不叠加为后端独立验证数。当前分层结果、八组矩阵、未证项及完整B下一步仅由[项目状态](../../docs/STATUS.md)维护，技术反例见[研究记录](../../docs/RESEARCH.md#34-通用二维warp路线的定向比较)。
