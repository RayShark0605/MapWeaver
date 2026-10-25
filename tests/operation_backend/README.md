# 严格操作私有资源后端验证

本工程是[资源前置计划](../../docs/superpowers/plans/2026-10-25-strict-operation-resource-backend.md)的独立入口，不加入正式Core/GUI的CMake或CTest，不改变原产品、SDK、GDAL核与宿主后端。实际阶段及已执行结果只由[项目状态](../../docs/STATUS.md)维护。

## 归档观察的含义

`dependencies/operation/ArchiveInventory.py`只读校验显式SHA-256与Microsoft ar/普通x64 COFF结构，输出逐成员、段、符号及原索引、辅助记录、weak别名、COMDAT关联、重定位和`.CRT$`引用。符号索引包括辅助记录占位，不能把过滤后的数组下标当原生索引。两个linker目录的成员偏移必须指向真实对象，其符号必须是该对象的实际外部定义。

返回固定`schemaVersion=1`、`kind=archive-observation`、`qualification=NotQualified`。`numStartupReferences`只统计实际`.CRT$`重定位，不等于已分类的拥有对象数；函数局部static、动态TLS、运行库隐藏分配、实际链接保留及执行可达性仍需后续源码/链接/运行证据。观察CLI退出0仅表示身份/结构清点成功，不能成为OR-01—OR-18、严格操作、数学证书或产品的Go。

输入上限为512MiB，所有成员/表/索引/段范围在读取前验证，重复成员、损坏边界、指向辅助记录的引用、weak/COMDAT环及不支持格式明确失败。当前bigobj、导入对象、LTO、ELF、旧行号表与未支持AMD64重定位不被静默放行；支持普通COFF不等于支持Linux/Debug。这里只规定准备工具的输入界，不是后端或进程RSS预算。

完整输出可能含原归档成员名、符号和辅助记录中的构建路径，**必须留在忽略的本地证据目录，不提交、不安装**。输入不被解包、改写或执行；输出独占创建，不覆盖原文件。后续命名空间适配应消费同一结构和原摘要，不复制另一份COFF解析器。

## 显式命令

以下变量由调用者设置为实际绝对路径；`$inventoryBuild`和`$observationFile`使用新建的忽略输出位置。`$expectedArchiveSha256`须来自已核验原始输入记录，不因当前文件改变而自动更新期望值。本模式只需显式Python3.12+和CMake3.28+，不查找或执行PROJ/GDAL/Qt/CoreSdk，不要求C++编译器。

```powershell
cmake -S tests/operation_backend -B $inventoryBuild -G Ninja -DCMAKE_BUILD_TYPE=Release "-DPython3_EXECUTABLE=$pythonExecutable"
ctest --test-dir $inventoryBuild -L operation_inventory --output-on-failure --no-tests=error
& $pythonExecutable -X utf8 -B -m unittest discover -s tests/operation_backend -p test_archive_inventory.py -v
& $pythonExecutable -X utf8 -B dependencies/operation/ArchiveInventory.py inspect --archive $originalArchive --sha256 $expectedArchiveSha256 --output $observationFile
```

内部unittest数量不叠加到外层CTest独立项数。夹具仅在临时目录生成微型ar/COFF字节，不提交本机原生对象；正向核对具名符号、weak目标、真实索引和启动重定位，负向核对输入拒绝与不覆盖行为。原始失败输出、固定真实库观察和后续修复结果分别保存，不能用合成夹具通过替代实际归档或运行库隔离。

## 原域、符号接缝及原生夹具

`MAPWEAVER_OPERATION_PRIMITIVES=ON`才启用原生测试。C++14的`OperationMemoryDomain`消费原`BudgetLedger`，真实块保留原域；同步`OperationScope`仅借用本次停止状态。物理块、头、对齐与具名预留记录开销先计量；跨域realloc不借第二账本，失败保留旧块；calloc清零及realloc复制后再次检查停止。当前对账记录开销的测试不替代其真实释放时序门槛。

`NamespaceArchives.py`复用只读解析结果，只改显式映射的外部名称，保留原索引、weak目标、COMDAT、辅助记录及重定位，重新生成两个归档索引；未知对象、未分类符号、未允许指令或覆盖输出均拒绝。直接入口为`rewrite --archive <original> --sha256 <digest> --mapping <policy> --output <new-archive> --receipt <new-json>`；具体命令以`--help`为准。原件与派生必须分开，工具成功仍返回`NotQualified`。

`support/prepare_native_fixture.py`的分类表**仅适用于本工程两个自有编译单元**，不允许拿来批量放行PROJ/CRT。实际C++17夹具包含`string`、`vector`、`shared_ptr`、标量/数组/对齐/有尺寸/nothrow与构造失败delete，以及C分配导入地址槽；C++14宿主独立交错运行。重命名通用STL模板而保留明确的异常RTTI/展开ABI，抛出型new桥保持C++链接，不能因`extern C`触发`/EHc`的无异常假设。

`_Xlength_error`、`__std_exception_copy`、`__std_exception_destroy`在原检查点是显式`runtime-owned-deferred`入口。当前独立候选尝试了私有文本分配/复制/销毁及length_error接缝；映射清单中没有deferred项**仍不等于准入**，实际跨宿主按值捕获已经暴露拥有协议不配对，完整suite保持No-Go。文本计量/拒额/停止和引用捕获的窄GREEN不能抵消原生失败。`_Avx2WmemEnabledWeakValue`按实际UCRT声明及`.bss`分类为平台分派原语，不伪称不可变影像常量。完整PROJ启动对象、局部static、文本、数据库及运行库拥有路径须另行闭合。

封闭异常边界的设计方向已选择，具体范围、旧反例保留及新门槛见[待审具体稿](../../docs/superpowers/specs/2026-10-25-operation-exception-boundary-design.md)。具体稿批准前，不改变当前失败用例的标签/通过条件，不启用后续静态代；这些自有测试的抛出函数指针不是正式产品接口。

### 干净的原生重放

先建立同配置MSVC x64动态CRT子进程环境。`$sourceRoot`为当前源码根；显式`$coreSdkPrefix`、`$testDependencyPrefix`是已验证的CoreSdk/Catch2输入，不自动准备或改写。`$rawBuild`、`$privateDirectory`、`$operationBuild`须为新的忽略输出目录。路径使用绝对路径，CMake参数使用明确的`PATH/FILEPATH`类型，避免未定型反斜杠转义。

```powershell
cmake -S tests/operation_backend -B $rawBuild -G Ninja -DCMAKE_BUILD_TYPE=Release -DMAPWEAVER_OPERATION_PRIMITIVES=ON -DMAPWEAVER_OPERATION_UNADAPTED_FIXTURE=ON "-DPython3_EXECUTABLE:FILEPATH=$pythonExecutable" "-DMAPWEAVER_CORE_SDK_PREFIX:PATH=$coreSdkPrefix" "-DMAPWEAVER_TEST_DEPENDENCY_PREFIX:PATH=$testDependencyPrefix"
cmake --build $rawBuild --target operation_native_original --parallel 2
$originalFixture = Join-Path $rawBuild 'operation_native_original.lib'
& $pythonExecutable -X utf8 -B tests/operation_backend/support/prepare_native_fixture.py prepare --source-root $sourceRoot --original $originalFixture --compile-commands (Join-Path $rawBuild 'compile_commands.json') --output-directory $privateDirectory
cmake -S tests/operation_backend -B $operationBuild -G Ninja -DCMAKE_BUILD_TYPE=Release -DMAPWEAVER_OPERATION_PRIMITIVES=ON -DMAPWEAVER_OPERATION_UNADAPTED_FIXTURE=OFF "-DPython3_EXECUTABLE:FILEPATH=$pythonExecutable" "-DMAPWEAVER_CORE_SDK_PREFIX:PATH=$coreSdkPrefix" "-DMAPWEAVER_TEST_DEPENDENCY_PREFIX:PATH=$testDependencyPrefix" "-DMAPWEAVER_OPERATION_ORIGINAL_ARCHIVE:FILEPATH=$originalFixture" "-DMAPWEAVER_OPERATION_PRIVATE_ARCHIVE:FILEPATH=$privateDirectory/private.lib" "-DMAPWEAVER_OPERATION_PRIVATE_RECEIPT:FILEPATH=$privateDirectory/receipt.json"
cmake --build $operationBuild --parallel 2
ctest --test-dir $operationBuild --output-on-failure --no-tests=error
```

每步检查真实退出码，失败后不继续消费旧候选。准备回执绑定原/派生归档、实际编译命令、映射和所列源码/工具摘要；CMake重配置核对身份，源码过期明确失败。`check_native_link.py`再核对实际weak/COMDAT、导入库及link map中的宿主/私有模板；不能用这项结构检查替代真实块归属、跨线程清理或双向异常测试。

### 异常文本及跨域失败重放

`PrivateExceptionTextCopiesAndAssignmentAreCharged`在真实异常文本存活时读原账本，`LengthErrorPayloadUsesPrivateOwnerWhileCaught`从真实字符串长度错误进入运行路径；复制/赋值申请失败必须反映在原Scope，不能因标准异常构造返回或catch完成就判成功。长文本、缺Scope和原停止控制与此分开。

以下两项直接运行原生程序，预期的契约是安全完成；当前候选实际非零，因此是未通过，不能设WILL_FAIL或只报告脚本退出。两方向分开启动，避免第一处故障掩盖另一方向。未适配对照和引用捕获控制只用于归因，不是后端通过数。

```powershell
& (Join-Path $operationBuild 'operation_isolation_tests.exe') OwnedStandardExceptionValueCatchKeepsAllocatorPairing -c host-to-private
& (Join-Path $operationBuild 'operation_isolation_tests.exe') OwnedStandardExceptionValueCatchKeepsAllocatorPairing -c private-to-host
ctest --test-dir $operationBuild -R 'OwnedExceptionValueCatch|OwnedStandardExceptionReference' --output-on-failure --no-tests=error
cmake --build $rawBuild --target operation_isolation_tests --parallel 2
ctest --test-dir $rawBuild -R 'OwnedExceptionValueCatch|OwnedStandardExceptionReference' --output-on-failure --no-tests=error
```

未适配对照没有私有异常文本计量；其捕获成功只说明故障与本候选的拥有协议隔离有关，不弥补原预算缺口。全量失败与未来封闭异常设计的验证必须分层保留，不能通过删除旧反例宣布已修复裸异常互通。

### 元数据退额观察不能跳过

Windows独立程序`operation_lease_retirement`只在创建操作域时观察具名C++分配，释放线程在目标地址的真实`free`前建立事件屏障；主线程同时读原账本、尝试下一笔全额预留，然后放行并join。`--after-free-control`只改变屏障在free之后，排除把正常已释放窗口误报为问题。观察到的分配对象不符合预期时退出3（未证/观察失败），契约不满足退出2；测试不设`WILL_FAIL`或skip。

```powershell
& (Join-Path $operationBuild 'operation_lease_retirement.exe')
& (Join-Path $operationBuild 'operation_lease_retirement.exe') --after-free-control
& (Join-Path $operationBuild 'operation_lease_retirement.exe') --reserve-allocation-failure
& (Join-Path $operationBuild 'operation_lease_retirement.exe') --split-allocation-failure
ctest --test-dir $operationBuild -L operation_retirement --output-on-failure --no-tests=error
```

观察器的全局new/delete仅在独立测试可执行文件中，不进入Core/SDK/产品。两个allocation-failure入口在实际new中重入只读账本后抛出，分别验证原锁外预留回滚及拆分前父状态保持；挂起/超时不能当可恢复失败。free门槛针对已计费预留记录的物理存储，不自动覆盖持有它的其他共享状态，也不宣称观测了全部堆或进程RSS。原A回归与下列诊断子集均不能掩盖完整suite中的失败：

```powershell
ctest --test-dir $operationBuild -LE operation_retirement --output-on-failure --no-tests=error
```

最后一条仅用于定位原语/隔离已经覆盖的行为，**不是准入命令**。必须同时保留并报告完整suite原退出和元数据门槛。共享账本的已批修正见[真实释放设计](../../docs/superpowers/specs/2026-10-25-ledger-physical-retirement-design.md)；新SDK必须显式指定且不能覆盖原件，门槛不满足时不进入依赖它的静态代/真实后端步骤。
