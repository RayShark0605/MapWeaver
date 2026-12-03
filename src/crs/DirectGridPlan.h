#pragma once

#include <mapweaver/ViewSpec.h>

namespace mapweaver
{
namespace detail
{
struct DirectGridPlan
{
    static Result<DirectGridPlan> Build(const CrsSnapshot& sourceCrs, const ViewSpec& targetView, bool requireExactImageGrid);
    PixelGrid requestGrid;                // 源的默认显示轴/单位，列向右、行向下；BBOX轴序由协议层另序列化。
    std::array<double, 4> sourceBounds{}; // minX/minY/maxX/maxY，不是WMS特定版本的参数顺序。
    bool swapDimensions = false;
    bool reverseColumns = false;
    bool reverseRows = false;
};

/** @return 与原ValidatePixelGrid相同的几何入场判定，不申请诊断、不改网格。 */
bool IsPixelGridValid(const PixelGrid& grid) noexcept;
Status ValidatePixelGrid(const PixelGrid& grid);
Result<std::array<double, 2>> GetPixelCenter(const PixelGrid& grid, std::uint32_t column, std::uint32_t row);
Result<DirectGridPlan> PlanDirectGrid(const CrsSnapshot& sourceCrs, const ViewSpec& targetView);
/** @brief 在参考一致时以来源的默认显示轴描述矩形视口的范围、物理尺寸和步长；这是请求上下文，不授予图像逐像元直通资格。 */
Result<DirectGridPlan> DescribeViewRectangle(const CrsSnapshot& sourceCrs, const ViewSpec& view);
} // namespace detail
} // namespace mapweaver
