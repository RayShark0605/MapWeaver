#pragma once

#include <mapweaver/LayerBoundsSpec.h>
#include <mapweaver/CoordinateOperationDescription.h>

namespace mapweaver
{
namespace detail
{
struct BoundsRecord;
class BoundsFactory;
}
/** @brief 一个原输入实例的目标显示平面连续范围片；单位为目标原轴单位。 */
struct LayerBoundsResult
{
    std::shared_ptr<const LayerSource> source;
    std::vector<std::array<double, 4>> pieces;
    CoordinateOperationDescription operation; ///< 实际范围操作的质量，不由影像成功或策略名称推测。
};
/**
 * @brief 可保留只读范围结果，不包含图像，不授予地图发布资格。
 * @details 采用同一PROJ操作的加密边界算法，不宣称全区域严格数学证书。
 * 任一输入无法解释则整个任务失败；关闭后仍可读，最后释放前保留原账本计量。
 */
class BoundsSnapshot
{
public:
    const LayerBoundsSpec& GetSpec() const noexcept;
    const std::vector<LayerBoundsResult>& GetLayers() const noexcept;
    const std::array<double, 4>& GetExtent() const noexcept; ///< 所有连续片的规范保守包络，不是最短跨缝交互。
    const std::string& GetDatabaseHash() const noexcept;

private:
    friend class detail::BoundsFactory;
    explicit BoundsSnapshot(std::shared_ptr<const detail::BoundsRecord> record);
    std::shared_ptr<const detail::BoundsRecord> record;
};
}
