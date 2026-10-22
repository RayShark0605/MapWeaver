#pragma once

#include <mapweaver/WmsSourceSnapshot.h>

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
};
} // namespace mapweaver
