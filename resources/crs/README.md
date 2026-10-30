# CRS 适用范围离线预览

- 数据：Natural Earth `ne_110m_land`，1:110m land。官方介绍：[Land](https://www.naturalearthdata.com/downloads/110m-physical-vectors/110m-land/)。
- 固定下载：[官方分发 ZIP](https://naciscdn.org/naturalearth/110m/physical/ne_110m_land.zip)。实际包内 `ne_110m_land.VERSION.txt` 为 **4.1.0**，与介绍页旧标注4.0.0分开记录。
- ZIP SHA-256：`1926c621afd6ac67c3f36639bb1236134a48d82226dc675d3e3df53d02d2a3de`。
- 许可：[Natural Earth Terms of Use](https://www.naturalearthdata.com/about/terms-of-use/)，数据为 public domain，可修改和商业分发。不从其他产品截图提取底图。
- `derive_land.py` 仅用Python标准库从上述固定包提取经纬度Polygon环，删除全部属性，坐标保留三位小数。不实施网络下载，不参与普通配置、构建或运行。
- 离线重建：`python derive_land.py <downloaded-zip> <land.json>`；输入摘要或图层版本不符即拒绝。
- `land.json` 嵌入应用资源；等距经纬度示意，不参与投影、范围推导或数据覆盖判定。范围框来自同一核心固定数据库的声明元数据。其他天体、未知范围和无地理范围的工程参考有独立说明，不套用地球轮廓伪装已知范围。

派生文件摘要与坐标数见 `source.json`。原始下载和维护日志不随产品分发。

`land.json`通过仓库文件级换行规则保持LF，正常检出后的字节摘要须与`source.json`一致；范围预览资源回归同时检查摘要、无属性结构与坐标数量，不依赖工作区原有换行。
