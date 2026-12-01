#pragma once

#include <mapweaver/WmsSourceSnapshot.h>
#include <utility>
#include <vector>

namespace mapweaver
{
/** @brief ServiceDefault明确发送空STYLES；Named必须提供能力中的真实Name。 */
enum class WmsStyleKind
{
    ServiceDefault,
    Named
};
/** @brief 完整来源选择，持有原能力快照；不选择地图目标、不联网、不自动挑首项。 */
struct WmsLayerSelection
{
    std::shared_ptr<const WmsSourceSnapshot> source;
    std::uint64_t layerId = 0;
    WmsStyleKind styleKind = WmsStyleKind::ServiceDefault;
    std::string styleName;
    std::string format;
    std::string crsIdentifier;
    /** @brief 显式选择的维度名及单值，不含 DIM_ 前缀；省略表示使用已声明且可用的默认值。
     * @details 名称按 ASCII 大小写匹配，值按声明原文解释；不猜首值、不展开区间。
     * 同一个实例的出图、刷新和点选复用此选择。服务实际采用的值不由请求反推。 */
    std::vector<std::pair<std::string, std::string>> dimensions;
    std::int32_t geoServerDpi = -1; ///< -1 继承本连接，0 不添加厂商 DPI，正数显式选择 GeoServer。已创建来源返回解析后的非负值。
};
} // namespace mapweaver
