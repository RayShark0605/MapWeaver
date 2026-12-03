#include "DirectGridPlan.h"
#include "CrsResolver.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mapweaver
{
namespace detail
{
namespace
{
Status GridFailure(const StatusCode code)
{
    return Status::Error(code, OperationStage::Validation, "Target grid has no proven direct mapping");
}
std::array<double, 2> MapBoundary(const PixelGrid& grid, const double column, const double row)
{
    const auto& affine = grid.transform;
    return {{affine[0] + column * affine[1] + row * affine[2], affine[3] + column * affine[4] + row * affine[5]}};
}
bool IsMappingValid(const DisplayAxisMapping& mapping)
{
    return mapping.xAxisIndex < 2 && mapping.yAxisIndex < 2 && mapping.xAxisIndex != mapping.yAxisIndex && (mapping.xSign == 1 || mapping.xSign == -1) && (mapping.ySign == 1 || mapping.ySign == -1);
}
} // namespace

bool IsPixelGridValid(const PixelGrid& grid) noexcept
{
    const auto numPixels = static_cast<std::uint64_t>(grid.numColumns) * grid.numRows;
    if (grid.numColumns == 0 || grid.numRows == 0 || numPixels > std::numeric_limits<std::size_t>::max() / 16 || !std::all_of(grid.transform.begin(), grid.transform.end(), [](const double value)
                                                                                                                              {
                                                                                                                                  return std::isfinite(value);
                                                                                                                              }))
    {
        return false;
    }
    const auto scale = std::max({std::abs(grid.transform[1]), std::abs(grid.transform[2]), std::abs(grid.transform[4]), std::abs(grid.transform[5])});
    if (scale == 0.0 || (grid.transform[1] / scale) * (grid.transform[5] / scale) - (grid.transform[2] / scale) * (grid.transform[4] / scale) == 0.0)
    {
        return false;
    }
    for (const double column : {0.0, static_cast<double>(grid.numColumns)})
    {
        for (const double row : {0.0, static_cast<double>(grid.numRows)})
        {
            const auto point = MapBoundary(grid, column, row);
            if (!std::isfinite(point[0]) || !std::isfinite(point[1]))
            {
                return false;
            }
        }
    }
    return true;
}

Status ValidatePixelGrid(const PixelGrid& grid)
{
    return IsPixelGridValid(grid) ? Status::Ok() : GridFailure(StatusCode::InvalidArgument);
}
Result<std::array<double, 2>> GetPixelCenter(const PixelGrid& grid, const std::uint32_t column, const std::uint32_t row)
{
    const auto valid = ValidatePixelGrid(grid);
    if (!valid.IsSuccess() || column >= grid.numColumns || row >= grid.numRows)
    {
        return Result<std::array<double, 2>>::Failure(GridFailure(StatusCode::InvalidArgument));
    }
    return Result<std::array<double, 2>>::Success(MapBoundary(grid, static_cast<double>(column) + 0.5, static_cast<double>(row) + 0.5));
}

Result<DirectGridPlan> DirectGridPlan::Build(const CrsSnapshot& sourceCrs, const ViewSpec& targetView, const bool requireExactImageGrid)
{
    if (!targetView.crs || !ValidatePixelGrid(targetView.grid).IsSuccess() || !IsMappingValid(targetView.displayMapping))
    {
        return Result<DirectGridPlan>::Failure(GridFailure(StatusCode::InvalidArgument));
    }
    const auto& source = *sourceCrs.record;
    const auto& target = *targetView.crs->record;
    if (source.ownerIdentity != target.ownerIdentity)
    {
        return Result<DirectGridPlan>::Failure(GridFailure(StatusCode::InvalidArgument));
    }
    if (!source.hasDefaultMapping || !target.hasDefaultMapping)
    {
        return Result<DirectGridPlan>::Failure(GridFailure(StatusCode::UnprovenCrsRelation));
    }
    if (sourceCrs.record != targetView.crs->record && (!source.hasRegisteredReference || !target.hasRegisteredReference))
    {
        // 未注册局部参考不凭相同名称/字段建立关联；重复使用同一快照是明确的身份共享。
        return Result<DirectGridPlan>::Failure(GridFailure(StatusCode::UnprovenCrsRelation));
    }
    if (source.databaseHash != target.databaseHash)
    {
        return Result<DirectGridPlan>::Failure(GridFailure(StatusCode::ResourceIntegrityMismatch));
    }
    if (source.referenceIdentity != target.referenceIdentity)
    {
        return Result<DirectGridPlan>::Failure(GridFailure(source.hasRegisteredReference && target.hasRegisteredReference ? StatusCode::RequiresClientWarp : StatusCode::UnprovenCrsRelation));
    }
    // 把目标显式显示平面映到源默认显示平面；只有轴置换、符号与原单位比例。
    PixelGrid mapped = targetView.grid;
    const std::array<std::uint32_t, 2> sourceIndices{{source.defaultMapping.xAxisIndex, source.defaultMapping.yAxisIndex}};
    const std::array<std::uint32_t, 2> targetIndices{{target.defaultMapping.xAxisIndex, target.defaultMapping.yAxisIndex}};
    const std::array<int, 2> targetSigns{{target.defaultMapping.xSign, target.defaultMapping.ySign}};
    const std::array<std::uint32_t, 2> displayIndices{{targetView.displayMapping.xAxisIndex, targetView.displayMapping.yAxisIndex}};
    const std::array<int, 2> displaySigns{{targetView.displayMapping.xSign, targetView.displayMapping.ySign}};
    for (std::size_t plane = 0; plane < 2; plane++)
    {
        const auto targetIndex = targetIndices[plane];
        const std::size_t displayPlane = displayIndices[0] == targetIndex ? 0 : 1;
        const auto factor = target.axes[targetIndex].unitToSi / source.axes[sourceIndices[plane]].unitToSi * displaySigns[displayPlane] * targetSigns[plane];
        const auto offset = plane == 0 ? 0 : 3;
        const auto inputOffset = displayPlane == 0 ? 0 : 3;
        for (std::size_t coefficient = 0; coefficient < 3; coefficient++)
        {
            mapped.transform[offset + coefficient] = targetView.grid.transform[inputOffset + coefficient] * factor;
        }
    }
    if (!ValidatePixelGrid(mapped).IsSuccess())
    {
        return Result<DirectGridPlan>::Failure(GridFailure(StatusCode::InvalidArgument));
    }
    const auto& affine = mapped.transform;
    const bool normal = affine[2] == 0.0 && affine[4] == 0.0;
    const bool swapped = affine[1] == 0.0 && affine[5] == 0.0;
    if (!normal && !swapped)
    {
        return Result<DirectGridPlan>::Failure(GridFailure(StatusCode::RequiresClientWarp));
    }
    const auto first = MapBoundary(mapped, 0.0, 0.0);
    const auto last = MapBoundary(mapped, mapped.numColumns, mapped.numRows);
    DirectGridPlan plan;
    plan.sourceBounds = {{std::min(first[0], last[0]), std::min(first[1], last[1]), std::max(first[0], last[0]), std::max(first[1], last[1])}};
    if (source.kind == CrsKind::Geographic)
    {
        const auto xFactor = source.axes[source.defaultMapping.xAxisIndex].unitToSi;
        const auto yFactor = source.axes[source.defaultMapping.yAxisIndex].unitToSi;
        const auto pi = std::acos(-1.0);
        if (plan.sourceBounds[0] * xFactor < -pi || plan.sourceBounds[2] * xFactor > pi || plan.sourceBounds[1] * yFactor < -pi / 2 || plan.sourceBounds[3] * yFactor > pi / 2)
        {
            return Result<DirectGridPlan>::Failure(GridFailure(StatusCode::OutsideDomain));
        }
    }
    plan.swapDimensions = swapped;
    plan.reverseColumns = (swapped ? affine[2] : affine[1]) < 0.0;
    plan.reverseRows = (swapped ? affine[4] : affine[5]) > 0.0;
    plan.requestGrid.numColumns = swapped ? mapped.numRows : mapped.numColumns;
    plan.requestGrid.numRows = swapped ? mapped.numColumns : mapped.numRows;
    plan.requestGrid.transform = {{plan.sourceBounds[0], (plan.sourceBounds[2] - plan.sourceBounds[0]) / plan.requestGrid.numColumns, 0.0, plan.sourceBounds[3], 0.0, -(plan.sourceBounds[3] - plan.sourceBounds[1]) / plan.requestGrid.numRows}};
    if (!ValidatePixelGrid(plan.requestGrid).IsSuccess())
    {
        return Result<DirectGridPlan>::Failure(GridFailure(StatusCode::InvalidArgument));
    }
    if (!requireExactImageGrid)
    {
        // 服务请求分别使用真实外边界和原始像元间距，不从已舍入的边界反推间距。
        plan.requestGrid.transform[1] = std::abs(swapped ? affine[2] : affine[1]);
        plan.requestGrid.transform[5] = -std::abs(swapped ? affine[4] : affine[5]);
        return Result<DirectGridPlan>::Success(std::move(plan));
    }
    // BBOX端点与整数尺寸必须能还原原仿射；大原点/极小步长不可被相减舍入悄悄改网格。
    const auto serializedOrigin = MapBoundary(plan.requestGrid, plan.reverseColumns ? plan.requestGrid.numColumns : 0.0, plan.reverseRows ? plan.requestGrid.numRows : 0.0);
    const auto columnStep = plan.requestGrid.transform[1] * (plan.reverseColumns ? -1.0 : 1.0);
    const auto rowStep = plan.requestGrid.transform[5] * (plan.reverseRows ? -1.0 : 1.0);
    const std::array<double, 6> reconstructed = swapped ? std::array<double, 6>{{serializedOrigin[0], 0.0, columnStep, serializedOrigin[1], rowStep, 0.0}} : std::array<double, 6>{{serializedOrigin[0], columnStep, 0.0, serializedOrigin[1], 0.0, rowStep}};
    if (reconstructed != mapped.transform)
    {
        return Result<DirectGridPlan>::Failure(GridFailure(StatusCode::RequiresClientWarp));
    }
    return Result<DirectGridPlan>::Success(std::move(plan));
}
Result<DirectGridPlan> PlanDirectGrid(const CrsSnapshot& sourceCrs, const ViewSpec& targetView)
{
    return DirectGridPlan::Build(sourceCrs, targetView, true);
}
Result<DirectGridPlan> DescribeViewRectangle(const CrsSnapshot& sourceCrs, const ViewSpec& view)
{
    return DirectGridPlan::Build(sourceCrs, view, false);
}
} // namespace detail
} // namespace mapweaver
