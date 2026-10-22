# WMS真实能力样本

本目录由所有者提供的三十四组WMS链接与能力XML派生，供固定、离线、可重复的兼容性回归使用；不是产品运行资源，也不是当前在线响应。实际采集时刻没有独立回执，不从文件时间或服务生成注释推断采集日期。

## 来源与处理

- [manifest.json](manifest.json)逐项对应样本、GetCapabilities链接、原编码、派生字节数、SHA-256及脱敏动作。编号与所有者提供的顺序一致。
- 原始文件和完整链接只保存在忽略的本地证据目录，未修改提供目录。共享文件不是原始响应的逐字节副本，不把其摘要称为原始响应摘要。
- 删除`ContactInformation`及非语义XML注释。样本04的原注释含请求者地址，不能直接进入Git；样本12/19正文描述内额外出现的联系地址替换为非联系占位，不删改服务正文中的归属、收费或访问条件。样本12的`ICAO Annex 14, Vol. I, Kapitel 5.3.1.3`是公开标准条款编号而非网络地址，核对后保留。
- 样本01的数字服务地址替换为`sample-01.example.invalid`；该链接不能用于在线重放。其余三十三条链接保留提供时的公开域名地址，不代表当前可用或可免费使用地图数据。
- 保持XML声明、实际编码、DOCTYPE、层级、Name/Title、CRS、范围、样式、维度及格式；不为了让测试通过而修复这些XML。样本08/18仍是ISO-8859-1，其余为UTF-8；未显式声明编码的XML保持原样，按XML缺省UTF-8解释。
- 本目录`.gitattributes`禁止Git对XML做换行转换，并只对这些原样协议输入关闭代码空白格式检查，以保持声明编码、CRLF、尾部空格及清单摘要；这不关闭源码/文档检查或编译器警告。普通文本清单和说明仍为UTF-8。
- 材料仅作为服务互操作测试输入。项目MIT许可证不替代原服务及数据提供者的权利、访问条件或数据许可；后续分发应分别核对用途和上游条件。

## 固定结构与初次观察

下表记录容错改动前的离线解析观察，不是最新实现状态、在线服务健康检查或地图显示验收。当前阶段和下一步只在[项目状态](../../../../docs/STATUS.md)维护。

| 样本 | 版本 | 图层节点/含Name节点 | 原严格实现观察 |
| --- | --- | --- | --- |
| 01 | 1.3.0 | 33 / 32 | 首个子层倒置范围导致`InvalidCapabilities`；另有193,312项有效展开，默认计划额度也不足 |
| 02 | 1.3.0 | 4 / 3 | 解析成功 |
| 03 | 1.3.0 | 457 / 456 | 90,072项展开超默认65,536；只显式改计划额度为100,000后解析成功，512MiB总预算保持原值 |
| 04 | 1.3.0 | 16 / 14 | 解析成功；含多个CRS及厂商扩展，不宣称全部CRS可执行 |
| 05 | 1.3.0 | 5 / 5 | 解析成功，命名父层保留 |
| 06 | 1.3.0 | 4 / 4 | 解析成功，命名父层保留 |
| 07 | 1.3.0 | 80 / 76 | 子层重新声明祖先同名样式导致`InvalidCapabilities` |
| 08 | 1.1.1 | 14 / 13 | 内部`VendorSpecificCapabilities EMPTY`声明触发`UnsupportedInput`；OGC示例也使用该声明，不能与实体展开混为一谈 |
| 09 | 1.3.0 | 3 / 2 | 解析成功 |
| 10 | 1.1.1 | 2 / 1 | 非标准`Service/Name`导致`InvalidCapabilities`，不等于XML语法损坏 |
| 11 | 1.3.0 | 1608 / 1608 | 解析成功，保留命名父层和完整数量 |
| 12 | 1.3.0 | 1096 / 1095 | `InvalidCapabilities`；静态定位到子层同名Style重新声明 |
| 13 | 1.3.0 | 845 / 844 | `InvalidCapabilities`；根层空Title和部分样式空Title，另有约673万项继承展开，不能靠改标签宣称默认预算可用 |
| 14 | 1.3.0 | 227 / 227 | `InvalidCapabilities`；静态定位到子层同名Style重新声明 |
| 15 | 1.3.0 | 193 / 192 | `InvalidCapabilities`；地理范围有超出合法经纬界限的数值尾差，当前不夹紧 |
| 16 | 1.3.0 | 103 / 102 | 解析成功 |
| 17 | 1.3.0 | 81 / 80 | 解析成功，包含ArcGIS发布的WMS；不等于ArcGIS REST后端已实现 |
| 18 | 1.1.1 | 18 / 17 | 安全空扩展内部DTD触发`UnsupportedInput` |
| 19 | 1.3.0 | 20 / 19 | 解析成功 |
| 20 | 1.3.0 | 6 / 5 | 解析成功 |
| 21 | 1.3.0 | 2 / 1 | 解析成功 |
| 22 | 1.3.0 | 2 / 1 | 解析成功 |
| 23 | 1.3.0 | 17 / 16 | `InvalidCapabilities`；纬度上界有超过90度的数值尾差，当前不夹紧 |
| 24 | 1.1.1 | 145 / 145 | 安全空扩展内部DTD触发`UnsupportedInput` |
| 25 | 1.3.0 | 12 / 11 | 解析成功，未声明编码保持XML缺省UTF-8 |
| 26 | 1.3.0 | 12 / 11 | 解析成功，未声明编码保持XML缺省UTF-8 |
| 27 | 1.3.0 | 3 / 1 | 解析成功，纯分组不误作可请求图层 |
| 28 | 1.1.1 | 7 / 6 | `InvalidCapabilities`；根层空Title |
| 29 | 1.3.0 | 7 / 6 | `InvalidCapabilities`；根层空Title |
| 30 | 1.1.1 | 11 / 10 | `InvalidCapabilities`；根层空Title，另有LatLonBoundingBox中超经纬度范围的数值，不猜其真实CRS |
| 31 | 1.1.1 | 2 / 1 | 非标准`Service/Name`触发`InvalidCapabilities` |
| 32 | 1.1.1 | 2 / 1 | 非标准`Service/Name`触发`InvalidCapabilities` |
| 33 | 1.1.1 | 2 / 1 | 非标准`Service/Name`触发`InvalidCapabilities` |
| 34 | 1.1.1 | 2 / 1 | 非标准`Service/Name`触发`InvalidCapabilities` |

结构计数独立于生产解析器取得；表中静态阻断线索不声称已经逐项修复/排除全部后续错误。在01/03显式计划额度配置下，三十四组解析有十六组成功、十八组失败；若全部使用默认配置，03还有已独立复现的计划额度失败。来源创建、所有CRS解释、GetMap执行、图像显示和公网访问需另做对应层次的验证，不从这张表推导通过。

## 验证

在仓库根用Python 3.12运行`python tests/scripts/check_wms_fixture_corpus.py`，核对精确摘要、编码、版本、结构、链接顺序及脱敏边界。该脚本不联网、不读取DTD或Schema。

生产解析回归由`mapweaver_wms_tests`及CTest的`wms_capabilities.WmsProvidedCapabilitiesKeepRealStructure`驱动，34份均使用产品默认预算；`WmsLargeProvidedCapabilitiesShareDefaultPlanBudget`核对01/03/13的共享块、完整有效引用及最后释放，原显式额度/失败仍保留为改动前证据。`wms_source.WmsLargeCrsSourcePreparation`单独核对三个大目录的全部CRS候选准备，`WmsProvidedSourcesPrepareWithoutSchemeRejection`逐份断言全部34个来源准备成功，不能用XML解析成功代替来源准备。`WmsDeclaredHttpOperationUsesOriginalEndpoint`以未改动的23号验证HTTPS入口/HTTP操作地址、四条范围诊断、22个CRS候选及原始海岸线GetMap参数；不特判服务、不把HTTP改成HTTPS。手工运行隐藏测量用例`WmsProvidedSourcePreparationReport`逐份打印状态/候选数量/诊断及耗时，报告本身执行成功不代替各状态断言。能力地址与普通HTTP(S)跳转按兼容优先处理，实际结果统一见项目状态；公网访问和GetMap执行不是这些离线语料用例的一部分。
