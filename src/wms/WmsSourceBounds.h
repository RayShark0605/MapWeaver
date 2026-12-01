#pragma once

#include <mapweaver/LayerSource.h>
#include <mapweaver/WmsSourceSnapshot.h>
#include <algorithm>
#include <cmath>

namespace mapweaver
{
namespace detail
{
/** @brief 比较固定权威标识，忽略ASCII大小写；不解析或猜测任意CRS文本。 */
inline bool SameWmsAuthority(const std::string& identifier, const std::string& expected)
{
    if (identifier.size() != expected.size())
    {
        return false;
    }
    for (std::size_t index = 0; index < identifier.size(); index++)
    {
        const auto value = identifier[index];
        if ((value >= 'a' && value <= 'z' ? value - 'a' + 'A' : value) != expected[index])
        {
            return false;
        }
    }
    return true;
}
/**
 * @brief 取得已选WMS来源可可靠使用的显示X/Y范围，单位与来源CRS默认显示轴相同。
 * @details GUI首次加载、离屏默认层筛选和核心范围查询共用，避免加载/全图语义分叉。
 * 优先匹配协议BoundingBox并解释版本轴序；只有固定权威WGS84地理CRS才可直接采用
 * 已解析的经纬度范围，不把地理度数当投影单位，不转换未知大地参考或显式本地解释。
 */
inline Result<std::array<double, 4>> GetWmsSourceDisplayBounds(const LayerSource& source)
{
    using Output = Result<std::array<double, 4>>;
    const auto failed = [](const StatusCode code)
    {
        return Output::Failure(Status::Error(code, OperationStage::Processing, "Selected WMS CRS has no finite, interpretable declared extent"));
    };
    if (!source.GetWmsSelection())
    {
        return failed(StatusCode::InvalidArgument);
    }
    const auto& selection = *source.GetWmsSelection();
    if (!selection.source || !source.GetCrs() || !selection.layerId || selection.layerId > selection.source->GetLayers().size())
    {
        return failed(StatusCode::InvalidArgument);
    }
    const auto valid = [](const std::array<double, 4>& bounds)
    {
        return std::all_of(bounds.begin(), bounds.end(), [](const double value) { return std::isfinite(value); }) && bounds[0] < bounds[2] && bounds[1] < bounds[3];
    };
    const auto& layer = selection.source->GetLayers()[static_cast<std::size_t>(selection.layerId - 1)];
    const auto found = std::find_if(layer.boundingBoxes.begin(), layer.boundingBoxes.end(), [&](const WmsBoundingBox& box) { return box.crsIdentifier == selection.crsIdentifier; });
    if (found == layer.boundingBoxes.end() || !valid(found->bounds))
    {
        const auto& definition = source.GetCrs()->GetDefinition();
        if (layer.hasGeographicBounds && valid(layer.geographicBounds) && definition.dialect == CrsDialect::Authority && source.GetCrs()->GetKind() == CrsKind::Geographic
            && (SameWmsAuthority(definition.text, "OGC:CRS84") || SameWmsAuthority(definition.text, "EPSG:4326")))
        {
            return Output::Success(layer.geographicBounds);
        }
        return failed(StatusCode::NotReady);
    }
    if (selection.source->GetVersion() != WmsVersion::V130)
    {
        return Output::Success(found->bounds);
    }
    const auto mapped = source.GetCrs()->GetDefaultDisplayMapping();
    if (!mapped.IsSuccess())
    {
        return Output::Failure(mapped.GetStatus());
    }
    const auto& mapping = *mapped.GetValue();
    return Output::Success({{mapping.xSign > 0 ? found->bounds[mapping.xAxisIndex] : -found->bounds[mapping.xAxisIndex + 2], mapping.ySign > 0 ? found->bounds[mapping.yAxisIndex] : -found->bounds[mapping.yAxisIndex + 2],
        mapping.xSign > 0 ? found->bounds[mapping.xAxisIndex + 2] : -found->bounds[mapping.xAxisIndex], mapping.ySign > 0 ? found->bounds[mapping.yAxisIndex + 2] : -found->bounds[mapping.yAxisIndex]}});
}
} // namespace detail
} // namespace mapweaver
