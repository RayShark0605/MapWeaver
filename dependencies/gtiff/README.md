# GTiff 固定后端的读取边界

这个后端把在线服务已经返回的 TIFF 正文解码成为原始无符号整数色带及内部地理声明。它不是任意路径 TIFF 查看器，不自行调色、重投影或裁决文件和服务哪方正确，也不对外发布第二个 GDAL。完整应用/SDK 应使用同一个包含原 warp 桥的静态归档。构建来源及分发文件见 [PROVENANCE.md](PROVENANCE.md)。

## 执行合同

1. 填写服务实际请求尺寸、输入、图像边长、块数、元数据、目录、ICC 和取消限制。调用 `MapWeaverGtiffPlanRead`；它在栈上先验证经典 TIFF 的主目录、后续目录和 SubIFD，不启动第三方解码器。预检与正式读取必须借用同一份不变的正文，不能先检查一个地址，再替换其内容。
2. `GtiffResourceContext` 从本 Runtime 已核验的只读数据库字节及 SQLite VFS 建立本线程专用 `PJ_CONTEXT`。运行时不可借用空上下文，不搜索本机安装目录或 OSR 默认数据库；释放顺序为 GDAL 数据集、投影缓存、投影上下文、数据库 VFS。不要把上下文送往另一线程。
3. 宿主预分配实际原样本、可能存在的共同 mask、WKT 输出，调用 `MapWeaverGtiffCandidateRead`。它在唯一内存名上借入输入（不复制正文），限定 `GTiff` 只读、`GEOREF_SOURCES=INTERNAL`、一线程，关闭 PAM、目录枚举及文件映射。不把服务响应转换成为路径后再由 GIS 库下载。每个自然块按各带 `GDALReadBlock` 读取到同一宿主工作平面，按物理行距裁掉右/下不满块的区域，交错存回原样本。取消可在块间、带间和输出复制中观察；单次第三方原生块读取不承诺可被强制抢占。
4. 区分输入损坏、组合不支持、资源不足、取消及缺失本 Runtime 投影资源；任何失败必须丢弃目标缓冲，不能发布部分填充图像。宿主的工作区申请/释放及取消回调应遵守同线程、非重入、不抛异常的约定。额外的 C++ 保护层保证发生分配异常时仍释放已取得的平面、关闭已打开的数据集并恢复线程状态。

## 样本与地理语义

- 读取 strip/tile、未压缩、PackBits、LZW、Deflate 与 TIFF 内 JPEG；非 JPEG YCbCr、多样本混合精度、有符号/浮点/复数或其他未接的光度组合不纳入本显示路径。普通 JPEG 不是由本后端解码。
- 原带支持已接入的 1/2/4/8/16 位无符号样本；低于 8 位以独立字节保存文件码值，16 位以本机字节序输出。黑为零/白为零都不在后端反相或拉伸；上层按原始 TIFF Photometric 与 BitsPerSample 转换，不以 GDAL 合成的调色板/Undefined 代替原始定义。TIFF/JPEG 且光度 YCbCr 时，GDAL 返回的三条带已经是 RGB。
- 真调色板返回正文内三个连续的原始 16 位 R/G/B 色表平面；偏移、长度和文件字节序均明确，不能从 GDAL 缩减的 8 位色表推测高精度颜色。ICC 返回原始字节跨度，不能由“未自动转换”推断内容已经是 sRGB。单个额外样本必须声明关联或非关联 alpha。源 NoData 是逐带元数据，不暗中抹除颜色；显式共同的内部 mask 单独返回逐像元 0/255。当前该 mask 必须与主图自然块布局一致；不支持的布局明确失败。取向非 1 不自动旋转服务格网，业务栅格属性表（RAT）不假装已经渲染。
- 首个完整主页面才是预览；后续普通页面标记静态首图。overview 和 mask IFD 不算第二个显示页面，起始缩略图、循环目录及无法完整象征文件声明的情况不冒充主图。
- 地理输出包括已按 PixelIsArea/PixelIsPoint 归一化的像元边缘仿射、WKT2、实际有符号 data→CRS 轴映射及“存在但无法解释的注册”状态。仅有 GCP/RPC、相互矛盾的模型标签或缺 CRS/仿射，不作为“普通无地理信息图片”回退。文件与服务的 CRS 等价性、四角容差及是否接受图像由调用方真实服务上下文裁决。

## 预算归属

- 原带 `plan.rawSampleBytes`、确有的 `plan.maskBytes`、WKT 返回缓冲及 Runtime 原有的投影上下文预留各算一次；HTTP 正文已经持有，不再为私人 VSI 扣一次。输出 RGBA、高精度转换及保留状态由上层另计。
- `plan.hostPlaneUpperBound` 只描述物理平面上界；真正需要的单平面经 `AcquireScratch/ReleaseScratch` 实际扣还。**不要**又在同一项固定预留一份等大的平面。
- `maxBlockSampleBytes` 应不超过业务限额；`plan.datasetBlockAllowance` 是主图、可能的独立 mask 在固定驱动内自然像素块工作缓冲的保守值。常规 strip/tile、RGBA、拆分长条和单色拆分长条四处实际申请在限定作用域内统一累计准入，作用域内早退亦不恢复限额以反复透支。它与宿主单带平面不同。驱动不预热其他色带的全局 GDAL 块缓存。
- `maxTiffHeapBytes` 是 scoped libtiff 句柄、实际内部扩展分配及其大小前缀的总活动上限；不是把每个并存句柄单独再批一份上限。`maxJpegHeapBytes` 是 GDAL 内置 IJG 6b 的单独实际池上限；当预检未见 JPEG 时可设 0。TIFF 和 IJG 的拒绝直接按申请记录，不能靠解析本地化报警字符串。两者不覆盖 PROJ 或任意 GDAL C++ 容器。
- 标量对象、目录/字符串及有界 GDAL XML 等使用 `plan.metadataAllowance` 作业务预留：32 KiB × (1 + 实际目录数) + 8 × 实际目录和原标记字节 + 128 × GDAL XML 字节。本项是已准入影像的工程预留，不是进程 RSS 或任意第三方分配的严格数学上限；过多目录、元数据、超大物理块等会明确失败。
- 一次完整解码之后，证据保留实际 host 平面、GDAL 数据集工作块、TIFF 与 IJG 峰值/拒绝及关闭余额。GDAL 公共缓存观测只在独立验证进程中取差；绝不通过修改进程全局缓存限额来限流另一个 Runtime。

## 独立复验

先用 `PrepareCandidate.cmake` 指定新的私有工作/发布目录及只读已验核心依赖根，准备一次新归档及其来源/补丁哈希回执。运行 `python dependencies/gtiff/MakeProbeInputs.py --output <fixture-dir>`，以已安装 MapWeaver SDK 配置本目录的 CMake 验证目标，并把 `MAPWEAVER_GTIFF_RECEIPT` 指向该次归档的 JSON 收据。独立 `mapweaver_gtiff_probe <trusted-resource-root> <fixture-dir>` 逐像元检查样本、标签及资源控制。Linux 必须在 Linux 实际构建/运行；Windows 回执不能替代。公开服务流程、移位 SDK 和桌面验证另由产品测试承担。

关于上游默认行为与本路线差别可查 [GDAL GTiff 驱动](https://gdal.org/en/stable/drivers/raster/gtiff.html)、[GDAL 自然块 API](https://gdal.org/en/stable/api/gdalrasterband_cpp.html) 和 [LibTIFF 4.7.2 的按句柄分配上限](https://libtiff.gitlab.io/libtiff/functions/TIFFOpenOptions.html)；不把上游支持的全部特性当本产品已验能力。
