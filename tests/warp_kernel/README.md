# 受控重投影核验证

此工程独立编译同一`src/warp/`候选实现，不将GDAL接入正式Core/GUI。旧`tests/warp_validation/`的原件、单文件VSI补丁和No-Go报告保持不变；本工程通过也不能改写它们。

## 责任边界

- 固定GDAL3.13.3原包9982976字节，SHA-256 `a3348c2102dd91962290007d7c293b467bb1b0cd89f086f24bb97b9b653a9804`；发布提交`c8b4c45fca87d3e6fbf80e7a7898b8a661ad0edc`。
- `dependencies/warp/Prepare.cmake`只在独立B输出根建立具名原始/派生/构建/安装；显式消费已核验原包，不下载、不覆盖产品或旧验证前缀。`patch.lock.json`逐文件固定原始与派生摘要；原始许可证随候选保留。
- 当前派生只触及已批准责任表中的`alg/gdalwarpkernel.cpp`。受控接缝在自有`KernelHooks`，并非进程级CPL/VSI allocator或error-handler替换。未活动路径保留原CPL行为；未知fatal不被降级为可恢复错误。
- 资格化对象仅为同步Float32、四平面、独立mask、显式单线程最近邻、双线性及显式仿射权重的目标面积路径。严格操作/数值证书、真实PROJ转换拥有期、非线性积分、自动采样分类、源需求和正式帧发布另有门槛，不能因本测试通过而宣布完整B可用。
- 私有数值采用固定Boost1.92.0纯C++后端，源包199030664字节，摘要见产品锁；`dependencies/numeric/Prepare.cmake`单独准备实际头文件闭包及原BSL许可。只读已安装头逐文件核验，拒绝清单外头文件；不从宿主Boost回落，不修改上游，不导出Boost类型或提升C++14。
- `KernelRequest`拥有者保留交错RGBA输入/目标缓冲，桥另计量planar源、目标、有效性哨兵和交错候选。原生scratch与部分构造均从原账本分配，真实free后退额；固定线程栈由调用者工作域负责，不声称进程RSS逐字节硬上限。
- 变换有SourceToTarget角点探测及TargetToSource采样，两方向必须应用同一已选操作。成功却返回非有限坐标是TransformFailure，不成为自然透明；逐点明确不可计算与整体变换失败分开。
- 原生清理及源/目标平面释放后再作最终成功门控、复制候选。成功线性化后不倒退成失败；最后候选块仍保留至同步返回，正式核心的StopRecord/绝对deadline发布门控不可省略。
- 核内存域状态与预留记录是不同物理存储；状态由项目控制的单块强引用拥有，最后真实delete状态后才退出其原租约。门面复制不申请新状态，块和栈守卫保持原属；不把状态析构、数据块free或账本记录free互相替代。

## 固定核的可达责任表

| 入口/前置条件 | 所选执行路径的资源、错误和升级复核点 |
| --- | --- |
| `GDALWarpKernel`构造/析构 | 空vector与数值/借用指针，不创建dataset/驱动/PROJ操作；栈由外层工作域负责 |
| `Validate`及`PerformWarp` | 桥不提供EXCLUDED_VALUES，故tuple/vector物化不可达；显式尺度和受控1/0参数避开默认尺度采样及locale数字解析。Float32、四band、独立统一mask、无NoData/密度/垂向位移；面积另验证完整provider及实际源格身份后走真实新分派 |
| `GWKRun`、`GWKGenericMonoThread` | 记录真实函数路径，进入前/原进度检查；`psThreadData=nullptr`走同步分支，不创建线程池拥有对象/map空树。活动域debug不进入CPL全局配置/TLS，非活动调用保留原行为 |
| `GWKNearestThread<float>` | 四个坐标/逐点成功数组；分配失败先清理已成功数组再退出，不继续解引用NULL；按行及每64像元检查停止 |
| `GWKRealCaseThread`及`GWKResampleCreate/DeleteWrkStruct` | 四个坐标数组及七个工作结构/数组；零初始化、每级失败和部分清理都受控。即使固定双线性四邻公式暂时未用全部scratch，也计量它实际创建的块，不省略真实拥有期 |
| 角点/逐点/像素数值helper | 正/逆均调用同一回调；活动精确分支采用严格半开索引，不epsilon吸附、夹边或边缘近似重试。角点失败也不借邻点补无效中心。四点权重/累加保留GDAL执行，缺邻点为零、不重归一、不重复乘P/A。无NoData元数据且活动域避开NoData多band字符串修补；成功非有限坐标在桥界面拒绝，不进入共享NaN日志标志 |
| `GWKControlledAreaThread`及`AffineAreaKernel` | 新面积算法，不冒充原GDAL average。`PerformWarp→GWKRun`实际执行；核逐项读取源mask/四平面，调用精确乘加/最后舍入，再写目标平面；provider不拥有源图像指针。逐像元retire和外层RAII保持原账本/回调至真实清理；不重置整次调用配额或期限 |
| 错误/原生free | 活动非fatal错误只记有界类型，不调全局错误handler；未知fatal仍按原行为失败，不能签发任意恢复。块内节点/原free回调在真实free前一直保留；查表不读取外来地址前缀，不自动“清扫”后端遗留块制造归零 |

该表只解释固定前置条件，不是全GDAL分配清单；任何新增选项、模式、数据类型、方法或升级版本均须重审。所选调用路径的工作块与部分构造故障在真实进程验证，C++观察器和静态可达证明各补其一，不能互相冒充。

## 显式命令

在已加载MSVC x64环境的终端设置绝对路径变量，不能依赖历史前缀/工具搜索回落。`$kernelRoot`和`$numericRoot`须为本仓库`.local/p3-m01-b/`下各自独占子目录，且与原包缓存分离；`$gdalArchive`和`$boostArchive`指向固定原包；CoreSdk及产品/测试前缀是只读输入，测试根不得覆盖它们。

```powershell
cmake "-DMAPWEAVER_KERNEL_ROOT=$kernelRoot" "-DMAPWEAVER_CORE_DEPENDENCY_PREFIX=$coreDependencyPrefix" "-DMAPWEAVER_KERNEL_ARCHIVE=$gdalArchive" -DMAPWEAVER_KERNEL_ACTION=Prepare -P dependencies/warp/Prepare.cmake
cmake "-DMAPWEAVER_NUMERIC_ROOT=$numericRoot" "-DMAPWEAVER_CORE_DEPENDENCY_PREFIX=$coreDependencyPrefix" "-DMAPWEAVER_NUMERIC_ARCHIVE=$boostArchive" -DMAPWEAVER_NUMERIC_ACTION=Prepare -P dependencies/numeric/Prepare.cmake
cmake -S tests/warp_kernel -B "$kernelBuild" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DMAPWEAVER_KERNEL_ROOT=$kernelRoot" "-DMAPWEAVER_CORE_DEPENDENCY_PREFIX=$coreDependencyPrefix" "-DMAPWEAVER_CORE_SDK_PREFIX=$coreSdkPrefix" "-DMAPWEAVER_CORE_SOURCE_DIRECTORY=$sourceDirectory" "-DMAPWEAVER_TEST_DEPENDENCY_PREFIX=$testDependencyPrefix" "-DMAPWEAVER_KERNEL_ARCHIVE=$gdalArchive" "-DMAPWEAVER_NUMERIC_ROOT=$numericRoot" "-DMAPWEAVER_NUMERIC_ARCHIVE=$boostArchive" "-DPython3_EXECUTABLE=$pythonExecutable"
cmake --build "$kernelBuild" --parallel 2
ctest --test-dir "$kernelBuild" --output-on-failure --no-tests=error
```

普通configure只`CheckCache`，不下载/解压/构建依赖；每次Prepare另取新attempt，不复写既有具名原始/派生。`accepted-kernel.json`仅表示准备身份，并明确`runtimeQualified:false`。configure固定GDAL包目录，并检查实际导入库等于候选回执，不能让旧`GDAL_DIR`缓存决定执行对象。回执/patch/接缝头是configure依赖，避免新Prepare后仅build仍保留旧库；私有接缝头变更使旧准备失效，须重新准备。

## 分层验证与失败保留

- `check_preparation.py --self-test --archive`验证禁止覆盖输入、固定摘要、CheckCache不得隐式准备、显式原包及接缝身份。Python内部用例数不加到外层CTest数。
- `KernelRawObservation`是真实2×3低级核刻画；`MAPWEAVER_KERNEL_PROBE_ONLY=ON`及显式`MAPWEAVER_KERNEL_OBSERVATION_PREFIX`只建立调查程序，正常刻画仍退出No-Go/2。`run_observation.py`的驱动退出0仅表示观察与指定次数吻合。
- `MAPWEAVER_KERNEL_MEMORY_ONLY=ON`只测原账本分配原语，不冒充真实核、双域或采样准入。
- `MAPWEAVER_KERNEL_EXACT_ONLY=ON`独立验证已准备数值头、精确构造/舍入、仿射权重及Fraction扫描带真值，不查找GDAL、不执行原生面积核；不能代替正常模式。数值原包边界、候选副本篡改和真实工作块故障分别验证，内部Python用例/语料条数不累加到CTest独立项数。
- 准入测试观察真实核路径及原生分配；非均匀源、非恒等回调、mask、两账本并发、真实拒额/取消、逆创建/销毁、Core实际任务前/中/后及原生清理屏障分别核对。观测到的每个停止检查点逐项拒发；宽行另核对每64像元检查，单独核对实际变换次数和坐标有限性检查，不能把额外变换门控误算成像元循环覆盖。
- 测试专用`NewObserver`只在独立可执行程序覆写C++ new；具名窗口内仅排除已经先计量的provider自身控制块，GDAL与桥不被排除。不进入产品/SDK，也不宣称它能观测全部C/OS内部分配。
- `run_faults.py`先运行实际成功基线，按真实分配数逐点启动独立原生子进程。每次必须退出0、精确拒在所选ordinal、返回ResourceExhausted、不修改调用者输出且真实清理退额。访问违例/fatal、超时、错误JSON和错误状态都保留为失败，不设置WILL_FAIL/skip或吞掉退出码。每轮独立保留身份、stdout/stderr和summary。
- 面积核在独立CTest进程内遍历所选真实分配故障和停止ordinal，任意崩溃令整项失败；另验证实际清理屏障、双域、原绝对期限、行填充、独立覆盖、最终舍入和跨像元总操作配额。不是声称该循环为每个ordinal创建了子进程，也不外推到未到达的后端路径。

通过的数值、独立项数及当前恢复入口只在[项目状态](../../docs/STATUS.md)维护；本页规定如何验证，不另维护当前阶段。Windows Release、C++14消费者/C++17桥、动态CRT是当前取证组合，其他平台/配置不能由此推断通过。

## 核状态物理释放观察

Windows独立程序`kernel_state_retirement`只链接当前显式CoreSdk和同一`KernelMemory.cpp`，使用C++14，不链接GDAL/Qt。构造窗口记录两个实际C++块，并核对目标状态地址确实位于最后那块存储中；对象布局/分配形状变化或未到达屏障退出3，不能当成通过。另一线程最后free状态前/后分别建立事件屏障，直接核对原账本、下一笔全额入场和真实free/join。

```powershell
& (Join-Path $kernelBuild 'kernel_state_retirement.exe')
& (Join-Path $kernelBuild 'kernel_state_retirement.exe') --after-free-control
& (Join-Path $kernelBuild 'kernel_state_retirement.exe') --copies
& (Join-Path $kernelBuild 'kernel_state_retirement.exe') --allocation-failures
ctest --test-dir $kernelBuild -L kernel_state --output-on-failure --no-tests=error
```

`--copies`核对复制/移动/自赋值实际零新增分配、原属及被覆盖域归还；构造故障在实际记录/状态new中重入读账本后分别拒绝，核对回滚和后续足额入场。free后控制组允许保守晚退，不以worker尚未返回时未归零判失败。原生契约失败退出2，CTest不设WILL_FAIL/skip；测试观察器不进入产品。MEMORY_ONLY和正常核模式均注册这组观察，EXACT_ONLY/PROBE_ONLY不据此获得资源证明。具体边界见[核状态设计](../../docs/superpowers/specs/2026-10-25-kernel-state-physical-retirement-design.md)。

`--reject-observation-control`在真实状态构造后主动拒绝观察，原生必须退出3并输出具名标记；它不是后端成功。单独的`kernel_observation.RejectedObservationIsNotSuccess`以子进程核对原退出及标记，未支持参数、超时、fatal或0均不能通过。拒绝时先撤销尚未启用的free屏障，避免当前线程在析构中等待尚不存在的worker；该诊断驱动数量与原生资格分开。
