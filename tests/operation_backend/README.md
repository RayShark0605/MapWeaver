# 严格操作私有资源后端验证

本工程是[资源前置计划](../../docs/superpowers/plans/2026-10-25-strict-operation-resource-backend.md)的独立入口，不加入正式Core/GUI的CMake或CTest，不改变原产品、SDK、GDAL核与宿主后端。实际阶段及已执行结果只由[项目状态](../../docs/STATUS.md)维护。

## 归档观察的含义

`dependencies/operation/ArchiveInventory.py`只读校验显式SHA-256与Microsoft ar/普通x64 COFF结构，输出逐成员、段、符号及原索引、辅助记录、weak别名、COMDAT关联、重定位和`.CRT$`引用。符号索引包括辅助记录占位，不能把过滤后的数组下标当原生索引。两个linker目录的成员偏移必须指向真实对象，其符号必须是该对象的实际外部定义。

返回固定`schemaVersion=1`、`kind=archive-observation`、`qualification=NotQualified`。`numStartupReferences`只统计实际`.CRT$`重定位，不等于已分类的拥有对象数；函数局部static、动态TLS、运行库隐藏分配、实际链接保留及执行可达性仍需后续源码/链接/运行证据。观察CLI退出0仅表示身份/结构清点成功，不能成为OR-01—OR-18、严格操作、数学证书或产品的Go。

`storageDefinitions`另列可见的外部/局部数据符号，包括没有启动注册的原始指针及未知用户段；不按名字把它们当作POD或不可达。`sectionNumBytes/sectionAlignment`只描述节，**不是对象大小、对齐、容量或预算**；别名、同节多个对象及尾部padding均保留。完整`lifetimeSections`同时记录无重定位的CRT/TLS节，`lifetimeImports`保留守卫、TLS及析构注册线索。无文件载荷的零填充extent不被物化或伪造文件摘要，其`dataSha256`为null。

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

### 固定原包的启动定义关联

`SourceDirectory.py`消费同一只读归档解析器，使用调用者显式提供的MSVC `undname`关联实际启动符号与源码定义。读取的每个原始文件先与锁定PROJ包逐字节比较；记录精确UTF-8字节span、原定义/类型表达式、源/对象/原始符号和工具摘要。声明歧义、缺失、损坏括号、错包或被读取文件的改动均拒绝，不以短成员名后缀、注释或字符串里的伪声明猜测；没有启动目标的库不产生这类关联成功文件。WKT宏仅识别固定调用形式；形变模型定义来自真实包含头，不假装都写在其编译单元正文中。

这不是通用C++语义解析器，不求值初始化式，不证明所有声明/引用、size/alignment、依赖、拥有类别或执行不可达；输出固定`NotQualified/completeDirectory=false`。解名只用于源码定位，原始符号及归档/对象摘要仍保留，不把匿名限定名归一化作为二进制身份通过。编译器布局探针与源锚点清点是两份不同证据。

`$originalSourceRoot`必须是固定原包的原解压而非查询派生树，`$sourceObservationFile`为新的忽略证据路径；本命令不修改原包、源码或归档，不安装或自动搜索解名工具：

```powershell
& $pythonExecutable -X utf8 -B dependencies/operation/SourceDirectory.py --source-root $originalSourceRoot --source-package $projArchive --archive $originalArchive --sha256 $expectedArchiveSha256 --undname $undnameExecutable --output $sourceObservationFile
```

### 局部guard对应的固定原包定义

同一`SourceDirectory.py`增加显式`--guarded-locals`模式，仍消费唯一的COFF解析结构，不解析或执行机器指令。它从实际MSVC `$TSS`数据符号出发，保留成员摘要、原索引、完整原名及匿名限定名，以同一函数/块作用域收集具名局部static；被读取原文件先与固定源包逐字节比较，再记录定义/类型原文、UTF-8字节span和词法函数头。复用`SymbolReferences.py`保留这些原符号的真实引用，不按短名跨对象合并。

```powershell
& $pythonExecutable -X utf8 -B dependencies/operation/SourceDirectory.py --guarded-locals --source-root $originalSourceRoot --source-package $projArchive --archive $originalArchive --sha256 $expectedArchiveSha256 --undname $undnameExecutable --output $localStaticObservationFile
```

输出为`operation-guarded-local-source-observation/NotQualified/completeDirectory=false`。`guardAssociation=FunctionScopeOnly`不推定守卫序号与对象的一一配对；函数头只是具名词法锚点，不是编译器名字空间/重载语义证明。没有具名guard、缺同作用域对象、缺/歧义定义、未知解名形式、错包/错源/错摘要或已有输出均拒绝。非拥有的数值POD也可能有动态初始化guard；logger的配置副作用不能按`sizeof`或空类当作无责任。该模式不覆盖所有局部static、TLS、析构、隐藏缓存及拥有闭包，不生成Ready registry或accepted后端。

`operation_inventory.GuardedLocalDefinitions`包含微型源/原字节测试，验证注释/raw字符串、UTF-8、函数作用域、原索引、跨对象同名、匿名限定名和多个guard不猜配对。内部unittest数量不叠加到外层CTest/PROJ验收数；完整固定原归档与真实CLI负向另保留本地证据。

### 非启动符号的只读引用观察

`SymbolReferences.py`复用同一`ArchiveInventory`结果，按调用者给出的**完整原始符号名**记录定义、未定义声明、弱别名及逐节重定位；不解析机器指令、不链接或执行归档对象。保留对象摘要、原符号索引、节索引、偏移和重定位类型，辅助记录不导致索引重排；同名局部符号、同地址别名及weak目标仍分别保留，不替最终链接器选择定义。

请求最多512个不重复目标，各名称最多4096字符；未知或不完整目标、错误摘要、相对路径及已有输出均拒绝。以下变量均由调用者显式提供；目标可以重复指定`--symbol`，不能用解名后的短名称、前缀或编译器thunk子串替代原身份：

```powershell
& $pythonExecutable -X utf8 -B dependencies/operation/SymbolReferences.py --archive $originalArchive --sha256 $expectedArchiveSha256 --symbol "$rawOriginalSymbol" --output $symbolReferenceObservation
```

结果固定为`symbol-reference-observation/NotQualified/completeDirectory=false`。可执行节中的重定位不等于调用或运行，数据/调试/启动引用也不应混成执行次数；没有入边不证明不可达，符号数和节大小不证明拥有对象数或对象布局。逐目标`executionReachability=Unproven`、`ownershipClassification=Unclassified`明确保留，完整源码/实际接缝/最终链接与运行证据仍须另外闭合。原输出可能含原成员名和环境资料，只留忽略证据目录，不安装或提交。

`operation_inventory.SymbolReferences`只运行Python微型ar/COFF字节测试，包含真实CLI退出、不覆盖、原索引、跨对象同名、代码/数据/调试节与weak控制；不链接或启动任何本机探针。普通纯观察配置不查找C++编译器、CoreSdk、PROJ或GUI。

### 原库清理的独立反证

`observation/cleanup`是另外显式配置的原库观察，不进入正式Core、SDK、普通纯观察配置或接受后端。它只调用固定原PROJ内部`pj_clear_sqlite_cache()`；实际map核对该函数/Get来自原factory对象，普通new来自自有观察对象，不借Core中的另一份PROJ。PROJ和SQLite均须给绝对库路径和完整SHA256；错误摘要在选择C++编译器前拒绝，不能用旧cache接错库。目前入口只覆盖Windows/MSVC Release、C++17/MD。

```powershell
cmake -S tests/operation_backend/observation/cleanup -B $cleanupObservationBuild -G Ninja -DCMAKE_BUILD_TYPE=Release "-DMAPWEAVER_CLEANUP_PROJ_LIBRARY:FILEPATH=$originalProjLibrary" "-DMAPWEAVER_CLEANUP_PROJ_LIBRARY_SHA256=$originalProjSha256" "-DMAPWEAVER_CLEANUP_SQLITE_LIBRARY:FILEPATH=$originalSqliteLibrary" "-DMAPWEAVER_CLEANUP_SQLITE_LIBRARY_SHA256=$originalSqliteSha256"
cmake --build $cleanupObservationBuild
ctest --test-dir $cleanupObservationBuild --output-on-failure --no-tests=error
```

四个独立进程模式分别验证`cold-noheap`首次清理不申请、`warm-noheap`同进程第二次清理不申请、`warm-retired`第二次清理返回后已观察块全部释放，以及`record-control`具名申请在窗口外释放后确实退掉记录。最后一项不调用待测清理函数，只核对观测器。原库并非这套资源要求的实现：失败原样保留，不能给CTest设置WILL_FAIL或把外层预期非零的驱动当后端通过。实际数量/退出由STATUS维护。输出是`NotQualified`观察，不是已修复的B、故障恢复或完整停止证明。

观测器只在自身单线程进程替换普通scalar/array new及四种对应delete；32槽POD表是观察记录容量，不是产品预算，原库清理模式溢出会返回3而非丢记录后继续成功。窗口中的成功申请在delete真实free后退记录，输出区分请求字节与仍存活的已观察块；不回显地址，不安装系统钩子、不启动调试器、不使用Fiber，也不覆盖C/CRT内部堆或签发全进程物理上界。未注入OOM；原库清理抛出或记录溢出返回3，属性不满足返回2，错误模式返回64。记录控制的普通申请不作为系统OOM恢复证据。输出、map和本机编译信息仍只留忽略证据目录，不安装或提交。

## 数据库连接拥有期的独立切片

`support/prepare_database_observation.py`从同一显式锁定PROJ包建立新的原始/派生、两套构建及安装树；baseline保持原文，adapted仅改变`factory.cpp`。独立`databaseLifetimePatch` profile逐项限定全局句柄缓存、连接打开后的拥有者建立、上下文打开、辅助库环境回落和清理入口，不隐式叠加两查询派生，也不升级依赖。准备回执绑定完整原/派生树、安装文件、真实C++17/MD编译命令、参考SQLite及本观察源码/工具；旧源码/工具、额外差异、错库或已有输出均拒绝。

该派生只让各`DatabaseContext`持有独立连接，去掉全局句柄LRU，并用栈上临时拥有者覆盖SQLite成功打开到C++拥有者构造之间的异常窗口。控制记录申请失败仍由标准`shared_ptr`构造的删除协议收束，临时拥有者先交接避免重复关闭；它不改变查询/投影含义，也不把异常接缝、全部SQLite堆或完整资源后端自动计为通过。`pj_clear_sqlite_cache`不再构造全局缓存，但必须与真实连接退出测试一起重放，不能只凭空清理函数签发释放证明。

先加载明确的Windows/MSVC Release环境。`$databasePairRoot`、`$databaseObservationBuild`为新的忽略输出；参考库和数据库摘要须来自已核验记录/源码锁，不随当前文件变动而自动刷新。观察入口不链接Core，也不安装私有SQLite、真实B代或受控分配后端：

```powershell
& $pythonExecutable -X utf8 -B tests/operation_backend/support/prepare_database_observation.py prepare --source-root $sourceRoot --archive $projArchive --sqlite-prefix $referenceSqlitePrefix --output-root $databasePairRoot --cmake $cmakeExecutable
& $pythonExecutable -X utf8 -B tests/operation_backend/support/prepare_database_observation.py verify --source-root $sourceRoot --archive $projArchive --sqlite-prefix $referenceSqlitePrefix --output-root $databasePairRoot --cmake $cmakeExecutable
$databaseReceipt = Get-Content (Join-Path $databasePairRoot 'receipt.json') -Raw | ConvertFrom-Json
$databaseProjSha256 = $databaseReceipt.files.'adapted/prefix/lib/proj.lib'
cmake -S tests/operation_backend/observation/database -B $databaseObservationBuild -G Ninja -DCMAKE_BUILD_TYPE=Release "-DMAPWEAVER_DATABASE_PROJ_INCLUDE:PATH=$databasePairRoot/adapted/prefix/include" "-DMAPWEAVER_DATABASE_PROJ_LIBRARY:FILEPATH=$databasePairRoot/adapted/prefix/lib/proj.lib" "-DMAPWEAVER_DATABASE_PROJ_LIBRARY_SHA256=$databaseProjSha256" "-DMAPWEAVER_DATABASE_SQLITE_INCLUDE:PATH=$referenceSqlitePrefix/include" "-DMAPWEAVER_DATABASE_SQLITE_LIBRARY:FILEPATH=$referenceSqlitePrefix/lib/sqlite3.lib" "-DMAPWEAVER_DATABASE_SQLITE_LIBRARY_SHA256=$referenceSqliteSha256" "-DMAPWEAVER_DATABASE_BYTES:FILEPATH=$databaseBytes" "-DMAPWEAVER_DATABASE_BYTES_SHA256=$databaseBytesSha256"
cmake --build $databaseObservationBuild --parallel 2
ctest --test-dir $databaseObservationBuild -V --output-on-failure --no-tests=error
```

baseline重放同时替换三处`adapted`及对应摘要，使用另一新构建目录；PROJ、SQLite和数据库错摘要均在选择C++编译器前拒绝，数据库还须匹配固定长度/摘要。实际map须确认`DatabaseContext::create/getMetadata`和清理来自具名库的factory对象、普通new/delete来自本观察对象；编译器的导入槽和展开辅助符号不冒充另一份函数实现。准备/verify始终`NotQualified/completeDirectory=false/realBackendPrepared=false`，不生成accepted回执。

八个进程模式包括正常查询控制、实际句柄及VFS打开均独立、首数据库和首PJ上下文退出后同伴继续查询、最后拥有者关闭，以及两个具名拥有者/控制记录拒额和同进程重试。重试仅在实际到达具名拒绝、捕获申请失败且原context尚未退出时执行；取消注入的独立源副本必须准确返回不满足，不能复用已退出的context或把观察器失配归因给后端。`auxiliary-environment-ignored`由CTest只对本测试子进程设置固定不存在的辅助库标记，确认空显式列表不继承它；其他模式显式清空该变量，不修改宿主环境。观察输出只报告句柄是否不同，不回显地址。合法普通查询和控制记录拒绝的原库控制不能抵消其余真实失败；原非零退出保持，无WILL_FAIL/skip。

这里的VFS只从预读且已绑定固定身份的只读字节提供主库，记录实际`xOpen/xRead/xClose`，不是正式B VFS。`xClose`计数证明所测主库文件退出，不等于全部SQLite/CRT物理堆归零或真实账本退额；观察器只在自身单线程进程的普通C++ new入口于VFS打开后拒绝具名申请，不使用调试器、Fiber、系统堆钩子或此前被拦截探针。必须另重放前节四个清理模式、核对异常后的重试及真实map，完整mem/mutex/VFS源租约、逐点故障/期限、静态目录和后端代仍由后续任务闭合。

`test_database_preparation.py`通过显式`--archive/--cmake/--output-root`运行真实CMake派生正负向；`test_database_identity.py`核对原/派生完整树、安装树及源/工具/库身份，不把合成字节当原生库。纯观察配置默认仅加入身份测试，显式提供`MAPWEAVER_OPERATION_DATABASE_SOURCE_ARCHIVE`才加入固定源派生检查；内部unittest数量不加到外层CTest或后端通过数。

## 同步私有错误状态的独立原语

[原生参数与错误状态具体设计](../../docs/superpowers/specs/2026-10-26-operation-native-parameter-error-design.md)在既有C++14 `OperationScope`中增加初始化为0的固定整数，经私有POD `MapWeaverOperationReadErrno/WriteErrno`由C++17调用。没有第二条TLS链、宿主`errno`别名、槽地址外泄、动态块或隐式Scope；无效内层不能回落写外层，首失败和原停止先于读取/写入，失败不发布观察输出。

测试在单独工程编译同一`OperationMemory.cpp`及具名C++17夹具，不改正式Core/SDK目标，不构造真实PROJ。先显式准备当前CoreSdk/Catch2，并在已加载约定编译环境的终端提供绝对工具/前缀和新输出位置：

```powershell
cmake -S tests/operation_backend/error_state -B $errorStateBuild -G Ninja -DCMAKE_BUILD_TYPE=Release "-DPython3_EXECUTABLE=$pythonExecutable" "-DMAPWEAVER_CORE_SDK_PREFIX=$coreSdkPrefix" "-DMAPWEAVER_TEST_DEPENDENCY_PREFIX=$testDependencyPrefix"
cmake --build $errorStateBuild
ctest --test-dir $errorStateBuild --output-on-failure --no-tests=error
```

独立集合将缺Scope、初值/宿主哨兵、嵌套/无效内层、双线程确定性门、停止/首原因、空输出及零观察申请分别验证。具名C++17夹具的实际归档仅允许五个POD导入，无新增CRT/TLS启动状态或拥有型导入；微型COFF控制拒绝`_errno/strtod/localeconv/malloc`、未知导入及新增生命周期状态。这里的零申请窗口与结构门都不代签全部动态CRT、OS或任何宿主回调。

本原语工程不修改`ctx.cpp`或`pj_strtod/dmstor`；真实context写入另由下一节独立观察，不冒称原生参数已经脱离CRT，也不与未适配前缀转换半接线后作为接受后端。前缀/角度/范围、完整目录与Ready/bootstrap继续按设计门控。桥/Scope输入改变时，原native/SQLite回执应准确拒绝；必须重新编译具名成员、形成新准备结果和新消费者，不刷新旧回执来漂白旧对象。

## 真实context错误写入的独立切片

`support/prepare_context_observation.py`从显式锁定PROJ包新解压、构建及安装原/派生两套库；`contextErrorPatch`只改`src/ctx.cpp`的高层set/reset及根`src/internal.cpp`的低层`proj_context_errno_set`，不混合查询/数据库profile，不改投影公式或正式Core。原低层setter还会再次写errno，因此只改ctx两处仍不足以保持宿主。正常高层set零值不清错、reset返回旧值、restore返回0；低层直接清0只清context、不清数值槽。缺Scope/已失败入场先拒绝，不懒建Scope或默认context，失败int不能被当成外层OperationStatus成功。

以下在明确Windows/MSVC Release环境执行。`$contextPairRoot`和两个`$contextObservationBuild`使用新忽略目录，包/SQLite及库摘要来自锁与准备回执，不自动更新旧回执；CoreSdk只提供原账本，观察器本身仍为C++14，原生PROJ与测试new观察单元各自C++17/MD。准备器验证完整原/派生/安装树、实际编译命令、参考SQLite及接缝/观察源码，始终`NotQualified/completeDirectory=false/realBackendPrepared=false`。

```powershell
& $pythonExecutable -X utf8 -B tests/operation_backend/support/prepare_context_observation.py prepare --source-root $sourceRoot --archive $projArchive --sqlite-prefix $referenceSqlitePrefix --output-root $contextPairRoot --cmake $cmakeExecutable
& $pythonExecutable -X utf8 -B tests/operation_backend/support/prepare_context_observation.py verify --source-root $sourceRoot --archive $projArchive --sqlite-prefix $referenceSqlitePrefix --output-root $contextPairRoot --cmake $cmakeExecutable
$contextReceipt = Get-Content (Join-Path $contextPairRoot 'receipt.json') -Raw | ConvertFrom-Json
$contextProjSha256 = $contextReceipt.files.'adapted/prefix/lib/proj.lib'
cmake -S tests/operation_backend/observation/context -B $contextObservationBuild -G Ninja -DCMAKE_BUILD_TYPE=Release "-DMAPWEAVER_CONTEXT_PROJ_INCLUDE:PATH=$contextPairRoot/adapted/prefix/include" "-DMAPWEAVER_CONTEXT_PROJ_LIBRARY:FILEPATH=$contextPairRoot/adapted/prefix/lib/proj.lib" "-DMAPWEAVER_CONTEXT_PROJ_LIBRARY_SHA256=$contextProjSha256" "-DMAPWEAVER_CONTEXT_SQLITE_LIBRARY:FILEPATH=$referenceSqlitePrefix/lib/sqlite3.lib" "-DMAPWEAVER_CONTEXT_SQLITE_LIBRARY_SHA256=$referenceSqliteSha256" "-DMAPWEAVER_CORE_SDK_PREFIX:PATH=$coreSdkPrefix"
cmake --build $contextObservationBuild --parallel 2
ctest --test-dir $contextObservationBuild --output-on-failure --no-tests=error
& $pythonExecutable -X utf8 -B tests/operation_backend/support/check_context_imports.py "$contextPairRoot/baseline/prefix/lib/proj.lib" "$contextPairRoot/adapted/prefix/lib/proj.lib"
```

原库重放须将三处`adapted`和库摘要一并换为`baseline`，另用新构建目录；原资源断言失败保留，不设WILL_FAIL/skip。错误库摘要在选编译器前拒绝；map须将高层函数绑定到所选库ctx对象，低层setter绑定到根internal对象，私有POD绑定到同一观察程序的C++14 OperationMemory。归档另有同名`iso19111/internal.cpp.obj`，导入门使用完整原成员名而非basename，只允许两个根对象各移除`__imp__errno`、增加既有检查/写入POD导入，拒绝额外导入或生命周期状态差异。剩余导入不因此分类或获得准入。

具名进程模式分别检查原正常返回/持久context、宿主哨兵、私有同步槽、高低层清零区别、缺Scope/原失败/入场停止、无效内层、零可用预算窗口、同线程嵌套与两个真实context线程隔离。bootstrap及析构不在零申请窗口且尚未全量适配；该窗口普通C++新申请和原provider请求均为0，不代签全部C/CRT/OS、启动拥有、任意指令位置回滚或完整停止区段。恢复ctx或根internal旧对象的独立副本须再次产生行为非零并被导入门拒绝，其他对象的原字节保持；反例不计为后端通过。

纯观察配置默认加入`ContextObservationIdentity`及`ContextImports`的内部结构/行为门；显式给`MAPWEAVER_OPERATION_CONTEXT_SOURCE_ARCHIVE`才加入固定源`ContextPatch`检查。内部unittest与重复次数不叠加为原生或产品验收数。`pj_strtod/dmstor`、实际参数/管线差分、完整CRT/目录/Ready/bootstrap及OR其余门仍未由本片闭合，不允许将此观察归档接正式B。

## 前缀契约与DMS小数点的独立切片

按[NE第4.1节](../../docs/superpowers/specs/2026-10-26-operation-native-parameter-error-design.md#41-dms小数点语义的明确例外)的明确兼容选择，B私有角度输入使用ASCII小数点：`12.5d`在两类locale均为12.5°，`12,5d`仅取原前缀12°，不扩为逗号小数或完整字符串语法。`angularAsciiPatch`仅将固定`dmstor.cpp::proj_strtod`的一次直接CRT调用转交原`pj_strtod`，保留原DMS算法、结束位置和其余源码。该profile不混合context、查询或数据库派生，也不安装/连接Core或正式B。

`support/prepare_angular_observation.py`从显式锁包另建两套原/派生、构建和安装树；原包/原树不改，完整源/安装文件、真实C++17/MD命令、工具及参考SQLite逐项绑定，不覆盖输出或刷新旧回执。`observation/prefix`为另外显式配置的C++14调用者，不要求Qt、CoreSdk或Catch2；原生函数确实来自具名观察PROJ/SQLite。以下变量均为调用者提供的绝对路径，在已加载明确Windows/MSVC Release环境中运行：

```powershell
& $pythonExecutable -X utf8 -B tests/operation_backend/support/prepare_angular_observation.py prepare --source-root $sourceRoot --archive $projArchive --sqlite-prefix $referenceSqlitePrefix --output-root $angularPairRoot --cmake $cmakeExecutable
& $pythonExecutable -X utf8 -B tests/operation_backend/support/prepare_angular_observation.py verify --source-root $sourceRoot --archive $projArchive --sqlite-prefix $referenceSqlitePrefix --output-root $angularPairRoot --cmake $cmakeExecutable
$angularReceipt = Get-Content (Join-Path $angularPairRoot 'receipt.json') -Raw | ConvertFrom-Json
$angularProjSha256 = $angularReceipt.files.'adapted/prefix/lib/proj.lib'
cmake -S tests/operation_backend/observation/prefix -B $prefixObservationBuild -G Ninja -DCMAKE_BUILD_TYPE=Release "-DMAPWEAVER_PREFIX_PROJ_INCLUDE:PATH=$angularPairRoot/adapted/prefix/include" "-DMAPWEAVER_PREFIX_PROJ_LIBRARY:FILEPATH=$angularPairRoot/adapted/prefix/lib/proj.lib" "-DMAPWEAVER_PREFIX_PROJ_LIBRARY_SHA256=$angularProjSha256" "-DMAPWEAVER_PREFIX_SQLITE_LIBRARY:FILEPATH=$referenceSqlitePrefix/lib/sqlite3.lib" "-DMAPWEAVER_PREFIX_SQLITE_LIBRARY_SHA256=$referenceSqliteSha256"
cmake --build $prefixObservationBuild
ctest --test-dir $prefixObservationBuild --output-on-failure --no-tests=error
& $pythonExecutable -X utf8 -B tests/operation_backend/support/check_angular_imports.py "$angularPairRoot/baseline/prefix/lib/proj.lib" "$angularPairRoot/adapted/prefix/lib/proj.lib"
```

baseline重放须同时替换三处`adapted`和对应摘要，使用独立新目录；原三项不满足新ASCII契约的非零结果保留，不设WILL_FAIL/skip。八个进程模式分别检查前缀/不完整指数/非有限payload/结束位置、四舍入模式的位模式及范围指示、C/小数逗号locale角度、DMS顺序/符号/工作窗口、两类locale真实Mercator参数输出和双线程locale隔离。测试只改变自身子进程的线程locale，原bootstrap/销毁仍未全部资源适配；不据双线程行为签发真实双域账本、故障恢复或期限闭包。

错误PROJ/SQLite摘要在启用编译器前拒绝；实际map须将`pj_strtod`、`dmstor_ctx`及投影入口绑定到所选归档，真实编译命令明确C++14/MD。导入门按完整DMS成员核对仅移除直接`__imp_strtod`，无新增导入或生命周期状态；恢复该旧对象、其余218对象保持的负向副本必须再次行为非零和导入拒绝。纯观察配置默认加入`AngularIdentity/AngularImports`，只有显式提供`MAPWEAVER_OPERATION_ANGULAR_SOURCE_ARCHIVE`才运行锁包`AngularPatch`；内部unittest不叠加为原生/产品验收数。

该切片仍经原`pj_strtod/localeconv/strtod`，输出始终`NotQualified/completeDirectory=false/realBackendPrepared=false`。NC完整字段的有效标志不等于前缀范围协议，后续仍须完整语料及原域有界数值、私有范围槽与错误消费一并接线；完整CRT/OS/static/TLS/guard/Ready/bootstrap、OR和数学/实际网格门槛均未由本片闭合。

## 私有SQLite组件的独立子目录

本模式编译真实、未改动的锁定SQLite amalgamation，不把微型COFF或目录原语当SQLite实现。自有`OperationSqlite.c`为C99，mem/mutex/VFS桥为C++17，独立调用者与资源/原账本层实际采用C++14；正式Core/GUI、完整PROJ目录和原A依赖均不接线。组件只观察固定只读主库，不安装测试接缝或生成accepted后端回执，始终`NotQualified/completeDirectory=false/realProjBackendPrepared=false`。

先加载明确的Windows/MSVC Release环境，准备显式Python、当前匹配的CoreSdk、测试前缀及源码锁中的SQLite包。所有输入/输出变量均为绝对路径，三个构建/派生目录相互分开；原始包和原目录不修改。源目录应是新解压包下的`sqlite-amalgamation-3540100`，不是宿主安装目录或手工修改副本：

```powershell
cmake -S tests/operation_backend -B $sqliteRawBuild -G Ninja -DCMAKE_BUILD_TYPE=Release -DMAPWEAVER_OPERATION_SQLITE_RAW=ON "-DPython3_EXECUTABLE:FILEPATH=$pythonExecutable" "-DMAPWEAVER_OPERATION_SQLITE_SOURCE_ARCHIVE:FILEPATH=$sqliteArchive" "-DMAPWEAVER_OPERATION_SQLITE_SOURCE_DIRECTORY:PATH=$sqliteSourceDirectory"
cmake --build $sqliteRawBuild --parallel 3
$sqlitePreparationArgs = @('--source-root', $sourceRoot, '--archive', $sqliteArchive, '--sqlite-source', $sqliteSourceDirectory, '--raw-library', "$sqliteRawBuild/operation_sqlite_raw.lib", '--compile-commands', "$sqliteRawBuild/compile_commands.json", '--raw-binding', "$sqliteRawBuild/raw-binding.json", '--output-directory', $sqlitePreparedDirectory)
& $pythonExecutable -X utf8 -B tests/operation_backend/support/prepare_sqlite_component.py prepare @sqlitePreparationArgs
& $pythonExecutable -X utf8 -B tests/operation_backend/support/prepare_sqlite_component.py verify @sqlitePreparationArgs
cmake -S tests/operation_backend -B $sqliteConsumerBuild -G Ninja -DCMAKE_BUILD_TYPE=Release -DMAPWEAVER_OPERATION_SQLITE_COMPONENT=ON "-DPython3_EXECUTABLE:FILEPATH=$pythonExecutable" "-DMAPWEAVER_CORE_SDK_PREFIX:PATH=$coreSdkPrefix" "-DMAPWEAVER_TEST_DEPENDENCY_PREFIX:PATH=$testDependencyPrefix" "-DMAPWEAVER_OPERATION_SQLITE_SOURCE_ARCHIVE:FILEPATH=$sqliteArchive" "-DMAPWEAVER_OPERATION_SQLITE_SOURCE_DIRECTORY:PATH=$sqliteSourceDirectory" "-DMAPWEAVER_OPERATION_SQLITE_RAW_LIBRARY:FILEPATH=$sqliteRawBuild/operation_sqlite_raw.lib" "-DMAPWEAVER_OPERATION_SQLITE_COMPILE_COMMANDS:FILEPATH=$sqliteRawBuild/compile_commands.json" "-DMAPWEAVER_OPERATION_SQLITE_RAW_BINDING:FILEPATH=$sqliteRawBuild/raw-binding.json" "-DMAPWEAVER_OPERATION_SQLITE_PREPARED_DIRECTORY:PATH=$sqlitePreparedDirectory"
cmake --build $sqliteConsumerBuild --parallel 3
ctest --test-dir $sqliteConsumerBuild --output-on-failure --no-tests=error --parallel 3
```

源码包SHA3/长度、三份原文摘要、独立profile和准确编译定义先核对，才选择C/C++编译器。配置时把自有源/头、准备器/COFF工具、锁与CMake身份合成摘要，四个编译单元各自嵌入独立标记；准备和消费逐个核对所属成员、唯一符号及真实摘要字节，不能仅用新C对象替三个旧C++成员签配。派生的实际对象字节与索引须匹配确定性命名空间改写，deferred分类/计数也从实际policy重核。准备只创建新派生目录、拒绝覆盖；消费者在启用C++编译器前再次验证，不回落原库。源码/工具变化后须真实重建原归档并使用新的派生目录，不能只刷新receipt。

SQLite先安装原账本mem方法和十二把代内静态锁；OS_OTHER/THREADSAFE本身不保证不是NOOP。动态互斥实际支持递归和跨线程busy，void enter在取消时仍必须真实持锁。先注册拒绝默认VFS，再注册上下文非默认VFS，明确名字打开固定主库；拒绝未知VFS、默认回落、错名和写入。文件名过滤不能禁止同名库或内存库ATTACH，故连接发布前显式设置并读取`SQLITE_LIMIT_ATTACHED=0`；三种附加均拒绝后还核对`PRAGMA database_list`仍仅一库。连接结束所有自身语句并真实close后注销VFS、release不可变资源，最后退出显式代并shutdown本私有SQLite。输入字节身份由资源层验证，private seam不是任意数据库/SQL的公开产品接口。

测试分别覆盖冷启动/退出/同进程重启、缺Scope/错身份、真实递归互斥及取消enter、两个独立句柄与两个原账本、首域门面退出后代仍留原账本、另一域继续查询、无Scope外线程最终关闭及退额；正式宿主SQLite的存活语句在私有shutdown前后仍可运行。SQL中取消与实际steady-clock期限必须有真实VM步数、输出哨兵不变和后续查询控制，不能只注入DeadlineExceeded原因。

故障扫描先取得同一固定冷启动→打开→真实metadata查询的实际provider申请数，再按`ordinal = shard + 1 + 64k`分成64个有界CTest进程；每个已到达拒绝点检查首原因、不发布输出、实际退额，并在同进程无故障重试。分片不删点、不增大单例超时；这些分片不是64条新产品需求。逐点原始日志、link map和编译命令只留忽略证据，不安装或提交本机信息。map须同时确认私有`MapWeaverOperationSqlitePrivate_sqlite3_*`来自派生C对象，宿主`sqlite3_*`来自原Sdk的SQLite，而非互相解析。

编译配置保留SQL/progress/localtime；ZERO_MALLOC禁止默认堆回落，OMIT_DESERIALIZE去掉未使用的内建memdb VFS依赖。当前动态CRT的`_localtime64_s`仍明确deferred，Windows系统锁内部拥有/争用等待和Linux未证；完整PROJ getter/registry/CRT图也未闭合。组件用例通过不能外推任意OOM、任意SQL、进程RSS硬上界、全路径绝对期限或完整M01-B准入。

## 显式代控制原语

`MAPWEAVER_OPERATION_LIFETIME_PRIMITIVES=ON`是单独的控制原语配置，不可与`MAPWEAVER_OPERATION_PRIMITIVES`或被否定的跨域异常观察模式混用；混用在配置期拒绝，不静默忽略参数。该模式编译同一`src/warp/native/OperationLifetime.cpp`，C++14调用者与私有C++17控制器分开，使用明确CoreSdk/Catch2输入，不下载、准备或链接新的PROJ后端。

控制器只保存常量初始化的门/状态/裸指针和非拥有TLS指针。首次创建先计量代头、槽、对齐及对象存储，按实际构造完成链逆向回滚；只有整体完成才发布Ready。共享代块持续归首原账本，不捕获第一次调用的停止对象；最后真实free结束前保持Retiring，等待者使用自己的停止/期限。目录及回调是私有模块内部协议，不能作为接收宿主任意C++回调的POD入口。

`LifetimeTests.cpp`中的目录对象是自有夹具，只验证真实控制器，不是PROJ/SQLite对象。原域门面退出不等于实际Runtime/后端都已收束；独立代控制器通过、归档无启动引用或驱动退出0，均不签发OR-03/04/14或完整Task3。真实目录、全部原生入口/回调、异常封闭及数据库仍须后续独立验证，不生成accepted后端回执。

以下仍先加载明确MSVC x64动态CRT环境，使用新的`$lifetimeBuild`；执行整个独立配置的测试，不把标签子集当完整后端准入：

```powershell
cmake -S tests/operation_backend -B $lifetimeBuild -G Ninja -DCMAKE_BUILD_TYPE=Release -DMAPWEAVER_OPERATION_LIFETIME_PRIMITIVES=ON "-DPython3_EXECUTABLE:FILEPATH=$pythonExecutable" "-DMAPWEAVER_CORE_SDK_PREFIX:PATH=$coreSdkPrefix" "-DMAPWEAVER_TEST_DEPENDENCY_PREFIX:PATH=$testDependencyPrefix"
cmake --build $lifetimeBuild --parallel 2
ctest --test-dir $lifetimeBuild --output-on-failure --no-tests=error
```

`LastLeaseRetiresBeforeNewEpoch`暂停provider的真实free，完整冷启动的实际检查数作为等待进展控制，确认等待者尚未取得新代后才触发它自己的停止；放行旧free/join后再证明新冷启动。等待次数不增加独立用例数，未到达物理屏障/未实际等待不能判通过。真实PROJ原路径另有[内部noexcept查询范围反例](../../docs/superpowers/specs/2026-10-25-operation-noexcept-lookup-scope.md)，不得以本控制原语通过覆盖该No-Go。

`BorrowOperationEpochObject`只读取已整体发布的存活槽，不调用懒构造入口或控制门；Initializing中的已完成单槽也不代表整个注册集合就绪。真实析构线程可在停止/缺Scope时读取仍存活的依赖，其他缺Scope新工作准确失败。该原语为后续查询目录接线准备，不表示真实PROJ注册表已发布。

## 数值文本组件与真实原库对照

同一lifetime配置编译私有`OperationText.h/.cpp`、`OperationNumeric.h/.cpp`及C++14的`TextTests.cpp`；私有实现独立采用C++17，不安装、不加入正式Core/GUI，也没有替换PROJ快/慢调用。慢解析的原域输入副本在返回前真实释放；原有效数字/指数归约与数值解释分开。新的[有界数值补充](../../docs/superpowers/specs/2026-10-26-operation-numeric-conversion-design.md)不调用CRT strtod/errno，用charconv最近候选、精确比较及原范围/舍入判定保持结果，不等同于改为数学正确舍入。前导ASCII空白、符号、十六进制、完整尾部及四模式保持；格式化仍仅为原int/double的general及15→14，不扩通用stream/printf。

长小数字段与显式指数抵消不能省略：原文直接交CRT曾使原库成功返回1的合法输入被候选拒绝。`SlowNumericExponentCancellationKeepsOriginalValue`固定十进制/十六进制及两个抵消方向；具名原始失败和修正分开保留。归约只对通过语法门的原double字段保存最多768个有效数字并保持原尾部标记，在抵消后应用原指数界；它的778字节固定数组与格式化的显式3280字节数组分别计，不将其当完整栈、堆或整个后端上界。

`TextFailureNeverPublishesPartialOutput`对合法长字段逐实际停止检查序号验证原原因、数值哨兵与清理；`TextScratchCleanupStopPreventsPublication`在真实free回调完成后登记停止，最终数值仍不得发布。errno、缺Scope、容量失败、原模式保持和明确原域申请另有独立控制。C++ new观察器只排除已经由真实provider计量的块；**没有隐藏C++ new不等于没有C/CRT内部申请**。

可选的真实原库对照目前仅接受Windows/MSVC Release。`$originalProjArchive`是固定原包、同配置、未做数值文本适配的观察归档；`$originalProjSha256`来自已核验原件记录，不因当前文件改变而自动刷新。它与lifetime/CoreSdk分别显式提供，不能把Core自带PROJ当作未绑定的参考库：

```powershell
cmake -S tests/operation_backend -B $textBuild -G Ninja -DCMAKE_BUILD_TYPE=Release -DMAPWEAVER_OPERATION_LIFETIME_PRIMITIVES=ON "-DPython3_EXECUTABLE:FILEPATH=$pythonExecutable" "-DMAPWEAVER_CORE_SDK_PREFIX:PATH=$coreSdkPrefix" "-DMAPWEAVER_TEST_DEPENDENCY_PREFIX:PATH=$testDependencyPrefix" "-DMAPWEAVER_OPERATION_TEXT_REFERENCE_LIBRARY:FILEPATH=$originalProjArchive" "-DMAPWEAVER_OPERATION_TEXT_REFERENCE_SHA256=$originalProjSha256"
cmake --build $textBuild --parallel 2
ctest --test-dir $textBuild --output-on-failure --no-tests=error
& $pythonExecutable -X utf8 -B tests/operation_backend/test_numeric_reference.py --cmake $cmakeExecutable -v
```

配置与链接后分别核对原归档、具名副本SHA及实际map中的`c_locale_stod`、int/double两种`toString`来源，错误摘要、缺任一入口或误取另一归档均失败；独立内部测试运行真实CMake检查，不以源码存在代替门控行为。错profile不能静默忽略参考参数。构建失败后不执行遗留程序，变更参考输入后必须重新配置/构建，不消费旧cache或原二进制。

`NumericComparison.cpp`使用同一进程的固定原库作为独立预期，比较词法/成功标志/参数位模式、完整文本与长度、再解析位模式、int边界及原模式/账本保持。语料包括四模式、16种指定字节组成的0—4字节穷举词法、有序有效数字边界、长字段抵消、独立整数恒等式产生的极小/溢出/半ULP两侧、十六进制积累宽度、十进制分支、固定种子长系数、非有限位模式和高精度。原库不直观的成功零值、指数进位及精确小数定向结果均按原位模式核对，不改真值。内部语料/迭代数不叠加到外层CTest或产品验收数。

`operation_text.NumericImports`复用原归档解析器，检查两个实际数值对象的导入、未知符号和启动段；原含strtod/errno归档实际非零，正常候选不含这两个入口。四项内部微型归档/CLI测试只验证门控，不是四个后端用例。`NumericComparisonChecksStopInsideBoundedWork`遍历新增比较/位宽工作的全部实际检查点，并在具名点跨越固定steady_clock期限；移除位宽循环检查的忽略副本必须真实失败，不能只重算一个更小的检查点数后仍判通过。此处的回调控制观察不代签正式B的TaskId/deadline接线或任意charconv内部区段可中断。

结果始终标`NotQualified`。删除候选两个CRT导入不等于整个动态CRT、系统锁或进程RSS已受控；原/派生PROJ精确接线、完整static/TLS/guard、SQLite时区及OR-01—18仍分别保留，不生成accepted回执、不接正式B。两份此前被拦截实验源码继续保留，不通过本组件配置重建或执行。

## 两处查询的原/派生观察

依据[已批准NL补充](../../docs/superpowers/specs/2026-10-25-operation-noexcept-lookup-design.md)，`support/prepare_lookup_observation.py`仅在新的忽略证据树准备两套**未作全量符号/资源隔离**的观察库：从显式锁定PROJ包新解压，baseline保持原文，adapted只按固定SHA/唯一锚点改变`coordinatesystem.cpp`的两处查询与非拥有helper。逐文件原/派生、完整安装文件、真实编译命令和引用SQLite输入绑定到本地回执，额外源差异、错库、旧工具/源码或覆盖输出均拒绝。

这里的SQLite仅是独立观察构建的显式只读输入；观察进程不链接Core，不把原A实例带入B，也没有安装新的私有SQLite/VFS或建立真实B代。准备/verify输出始终`NotQualified`、`completeDirectory=false`，无accepted后端入口。不能将查询无临时分配误写为启动/整个PROJ无堆、所有OOM可恢复或OR-01—18通过。

先加载同配置MSVC x64环境；`$lookupRoot`、`$lookupBuild`为新的忽略输出，`$projArchive`须是显式固定本地包，`$referenceSqlitePrefix`为已验证参考前缀，不搜索其他GIS或系统库：

```powershell
& $pythonExecutable -X utf8 -B tests/operation_backend/support/prepare_lookup_observation.py prepare --source-root $sourceRoot --archive $projArchive --sqlite-prefix $referenceSqlitePrefix --output-root $lookupRoot --cmake $cmakeExecutable
& $pythonExecutable -X utf8 -B tests/operation_backend/support/prepare_lookup_observation.py verify --source-root $sourceRoot --archive $projArchive --sqlite-prefix $referenceSqlitePrefix --output-root $lookupRoot --cmake $cmakeExecutable
$lookupReceipt = Get-Content (Join-Path $lookupRoot 'receipt.json') -Raw | ConvertFrom-Json
$lookupHash = $lookupReceipt.files.'adapted/prefix/lib/proj.lib'
cmake -S tests/operation_backend/observation/lookup -B $lookupBuild -G Ninja -DCMAKE_BUILD_TYPE=Release "-DMAPWEAVER_LOOKUP_INCLUDE:PATH=$lookupRoot/adapted/prefix/include" "-DMAPWEAVER_LOOKUP_PROJ_LIBRARY:FILEPATH=$lookupRoot/adapted/prefix/lib/proj.lib" "-DMAPWEAVER_LOOKUP_SQLITE_LIBRARY:FILEPATH=$referenceSqlitePrefix/lib/sqlite3.lib" "-DMAPWEAVER_LOOKUP_EXPECTED_PROJ_SHA256=$lookupHash"
cmake --build $lookupBuild --parallel 2
ctest --test-dir $lookupBuild --output-on-failure --no-tests=error
```

baseline重放时三处`adapted`及对应摘要同时换为`baseline`，不可混用cache、头、库或回执。原全套查询观察包含真实零堆断言与两项拒额原生终止，必须保留其非零CTest；没有WILL_FAIL/skip，不能只报告正常语义/解析控制。`semantics`和`semantics-noheap`各自逐项核对本代原常量指针，后者还逐查询断言0新申请；全大小写语料与内部准备unittest数不叠加外层测试数。

WKT的申请序号仅绑定当前实际程序/map。`wkt <ordinal>`用于一次手工选定拒绝；先从该程序正常输出的32B栈及其实际map找到目标，再复测，不能复用旧二进制的序号。成功解析中的其他申请/未知原生段仍未因此全部恢复，外层catch退出3只是捕获失败观察，不算正常成功。测试专用new观察器仅进入该独立程序，不进入Core/SDK或宿主。

`test_lookup_preparation.py`通过显式`--archive/--cmake/--output-root`运行真实CMake派生正负向，`test_lookup_identity.py`覆盖旧文件/库/命令/路径和错误资格。普通原语配置仅加入身份用例；提供`MAPWEAVER_OPERATION_LOOKUP_SOURCE_ARCHIVE`时才加入实际固定源派生测试，不从缓存自动找包。缺完整资源目录时，这两组GREEN仍只验证准备/绑定而不是后端。

## 原域、符号接缝及原生夹具

`MAPWEAVER_OPERATION_PRIMITIVES=ON`才启用原生测试。C++14的`OperationMemoryDomain`消费原`BudgetLedger`，真实块保留原域；同步`OperationScope`仅借用本次停止状态。物理块、头、对齐与具名预留记录开销先计量；跨域realloc不借第二账本，失败保留旧块；calloc清零及realloc复制后再次检查停止。当前对账记录开销的测试不替代其真实释放时序门槛。

`NamespaceArchives.py`复用只读解析结果，只改显式映射的外部名称，保留原索引、weak目标、COMDAT、辅助记录及重定位，重新生成两个归档索引；未知对象、未分类符号、未允许指令或覆盖输出均拒绝。直接入口为`rewrite --archive <original> --sha256 <digest> --mapping <policy> --output <new-archive> --receipt <new-json>`；具体命令以`--help`为准。原件与派生必须分开，工具成功仍返回`NotQualified`。

`support/prepare_native_fixture.py`的分类表**仅适用于每种模式的两个具名自有编译单元**，不允许拿来批量放行PROJ/CRT。实际C++17夹具包含`string`、`vector`、`shared_ptr`、标量/数组/对齐/有尺寸/nothrow与构造失败delete，以及C分配导入地址槽；C++14宿主独立交错运行。重命名通用STL模板而保留明确的语言展开ABI，抛出型new桥保持C++链接，不能因`extern C`触发`/EHc`的无异常假设。

`_Xlength_error`、`__std_exception_copy`、`__std_exception_destroy`在原检查点是显式`runtime-owned-deferred`入口。私有文本接缝在同域内计量/释放，但**不支持裸异常跨宿主按值捕获**；原反例仍为No-Go。依据已批补充，正常模式改为`closed`：接受入口只传POD，私有异常由同一编译域的`GuardOperation`捕获、销毁和最后检查，宿主分配/停止异常在C++14侧先封闭；不从空deferred清单推导完整PROJ准入。`_Avx2WmemEnabledWeakValue`及安全cookie按平台分派/语言保护原语分类，不伪称不可变常量，也不关闭GS或压制真实错误。完整PROJ启动对象、局部static、文本、数据库及运行库拥有路径须另行闭合。

封闭边界的具体范围、旧反例保留及EX门槛见[已批准设计](../../docs/superpowers/specs/2026-10-25-operation-exception-boundary-design.md)。观察源在`observation/`，只有显式`MAPWEAVER_OPERATION_EXCEPTION_OBSERVATION=ON`才编译并注册；回执模式是`crossing-observation`。接受源码及实际原生导出名不含抛出函数/异常对象/what指针；文本比较在私有侧完成后仅输出POD统计。错模式、缺模式及旧源身份在链接前拒绝，不仅依靠CTest标签。

`GuardOperation`只负责本次私有调用的异常/状态边界，不自动拥有或回滚调用者的输出。工作闭包只借用参数，临时RAII清理后才作最后检查；每个实际入口仍须暂存候选并在成功后发布。释放入口按自身无失败协议执行，不能因缺Scope/取消而跳过。原语测试不是尚未接线的真实PROJ create/select/transform/destroy证明。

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

每步检查真实退出码，失败后不继续消费旧候选。准备回执绑定原/派生归档、实际编译命令、映射和所列源码/工具摘要；CMake重配置核对身份，源码过期明确失败。`check_native_link.py`再核对实际weak/COMDAT、导入库及link map中的宿主/私有模板；不能用这项结构检查替代真实块归属、跨线程清理、封闭边界及宿主自身异常保持测试；旧裸异常双向互通的失败观察独立保留，不作为closed必须通过的义务。

### 异常文本及跨域失败重放

`PrivateExceptionTextCopiesAndAssignmentAreCharged`在真实异常文本存活时读原账本，`LengthErrorPayloadUsesPrivateOwnerWhileCaught`从真实字符串长度错误进入运行路径；复制/赋值申请失败必须反映在原Scope，不能因标准异常构造返回或catch完成就判成功。长文本、缺Scope和原停止控制与此分开。

旧跨域路线使用新的独立目录，配置命令与前节相同但raw/private两次均显式增加`-DMAPWEAVER_OPERATION_EXCEPTION_OBSERVATION=ON`，准备器额外传`--mode crossing-observation`。不能复用`closed`的原归档、回执或构建缓存；变量`$observationBuild`与`$observationRawBuild`分别指这两套观察构建。下列原生非零仍是旧互通路线未通过，不能设WILL_FAIL或只报告脚本退出。两方向分开启动，避免第一处故障掩盖另一方向。未适配对照和引用控制只用于归因，不是后端通过数。

```powershell
& (Join-Path $observationBuild 'operation_isolation_tests.exe') OwnedStandardExceptionValueCatchKeepsAllocatorPairing -c host-to-private
& (Join-Path $observationBuild 'operation_isolation_tests.exe') OwnedStandardExceptionValueCatchKeepsAllocatorPairing -c private-to-host
ctest --test-dir $observationBuild --output-on-failure --no-tests=error
cmake --build $observationRawBuild --target operation_isolation_tests --parallel 2
ctest --test-dir $observationRawBuild --output-on-failure --no-tests=error
```

未适配对照没有私有异常文本计量；其捕获成功只说明故障与拥有协议隔离有关，不弥补原预算缺口。原完整失败记录与封闭模式验证分层保留；新模式通过不是裸异常互通被修好。`StandardExceptionsStayCatchable`在封闭模式只核对私有内部bad_alloc及宿主自身引用捕获；有拥有文本的私有值捕获与宿主值捕获由另一用例独立核对，不继续交换抛出函数指针。

### 封闭模式的释放、期限与缺失catch负向

`ExceptionTextRetirementKeepsChargeUntilProviderFree`暂停真实异常文本的provider free，读取原账本并尝试占满剩余额度；主线程域门面先退出、另一域继续成功，worker实际free/join之后才归零。`BoundaryDeadlineAndPostCopyStopDenyPublication`让已经物化的块在provider屏障跨过同一个原单调期限，放行后必须退块且拒绝输出；另在同一CTest进程内逐真实检查序号停止。循环/重复数不累加到独立用例总数。

`support/check_boundary_mutation.py`在新的隔离源副本去掉catch，先运行正常控制，再令真实runtime_error越过剩余noexcept门；原生必须保持精确非零终止。正常接受表本来会拒绝该变体新出现的`__std_terminate`，工具只在负向副本显式保留它以便到达原生终止，**不修改仓库接受表**。原件、原失败及副本回执保留；工具退出0只说明负向诊断复现，不计入接受工程的原生通过数。调用前同样加载已验证工具链，输出目录必须全新。

```powershell
& $pythonExecutable -X utf8 -B tests/operation_backend/support/check_boundary_mutation.py --source-root $sourceRoot --core-sdk $coreSdkPrefix --test-prefix $testDependencyPrefix --output-root $mutationOutput --cmake $cmakeExecutable --python $pythonExecutable
```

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
