#pragma once

#include "../raster/TileMatrix.h"
#include <mapweaver/XyzSourceSpec.h>

namespace mapweaver
{
namespace detail
{
enum class XyzPartKind
{
    Text,
    Zoom,
    Column,
    Row,
    ReverseRow,
    Subdomain
};
struct XyzTemplatePart
{
    XyzPartKind kind;
    std::string text;
};
struct XyzTemplatePlan
{
    std::vector<XyzTemplatePart> parts;
    std::size_t maxUrlBytes = 0; ///< 已计入常量编码、最长子域及数字的地址构造上界。
};
Result<std::shared_ptr<const XyzTemplatePlan>> CompileXyzTemplate(const XyzSourceSpec& spec);
Result<std::string> ExpandXyzTemplate(const XyzSourceSpec& spec, const XyzTemplatePlan& plan, const TileMatrix& level, std::uint32_t column, std::uint32_t row);
}
}
