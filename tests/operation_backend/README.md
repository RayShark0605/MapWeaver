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
