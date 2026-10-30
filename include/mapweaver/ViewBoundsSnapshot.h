#pragma once
#include <mapweaver/ViewBoundsSpec.h>
#include <mapweaver/CoordinateOperationDescription.h>
#include <vector>
namespace mapweaver
{
namespace detail
{
struct ViewBoundsRecord;
class ViewBoundsFactory;
}
/**
 * @brief 拥有当前视野转换结果的不可变快照，不包含图像或地图发布资格。
 * @details 使用正式PROJ加密边界算法；旋转视野先取显示平面包络，结果可能保守扩大。
 * 不是全区域数学证书。引用借用本快照，跨线程及关闭后可读，最后释放前持续计量。
 */
class ViewBoundsSnapshot
{
  public:
    const ViewBoundsSpec& GetSpec() const noexcept;
    const std::array<double, 4>& GetExtent() const noexcept;              ///< 目标显示轴/原单位的规范保守包络。
    const std::vector<std::array<double, 4>>& GetPieces() const noexcept; ///< 反经线可分为两片，不是最短交互窗口。
    const std::string& GetDatabaseHash() const noexcept;
    const CoordinateOperationDescription& GetOperation() const noexcept; ///< 实际范围操作及质量；引用借用本快照。

  private:
    friend class detail::ViewBoundsFactory;
    explicit ViewBoundsSnapshot(std::shared_ptr<const detail::ViewBoundsRecord> record);
    std::shared_ptr<const detail::ViewBoundsRecord> record;
};
}
