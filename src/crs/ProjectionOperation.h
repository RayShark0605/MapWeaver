#pragma once

#include "CrsResolver.h"
#include <array>

namespace mapweaver
{
namespace detail
{
enum class ProjectionDirection
{
    Forward,
    Inverse
};

/**
 * @brief 正式PROJ后端的一个已选二维操作；不是严格资源实验或公开点转换API。
 * @details 同一实例只能串行调用；原source/target轴序和单位保持，逆向不重选操作。
 * 保活已验证数据库和原CRS，最后可在其他线程释放，不保存创建工作的停止或期限。
 * 三方内部申请采用常规拥有期及工作预留，不声明逐块完整计量或宿主状态完全隔离。
 */
class ProjectionOperation
{
public:
    /**
     * @brief 从同owner的原快照和已验证资源创建一个无ballpark、可逆的二维操作。
     * @details 最佳候选缺资源明确失败，不联网、搜索用户资源或另选较差候选。
     * 同一原未知局部快照允许恒等，不由同名/相同WKT猜独立局部参考关系。
     */
    static Result<std::shared_ptr<ProjectionOperation>> Create(const CrsSnapshot& source, const CrsSnapshot& target,
        const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context);

    /**
     * @brief 使用同一PJ正/逆变换一个原轴二维点，单位沿该方向输入/输出CRS。
     * @details 每次借用当前工作及绝对期限，入口/调用后检查停止；无效输入或自然域失败
     * 不返回部分值，不补必要高度/历元。影像批处理须逐有界批检查同一原工作。
     */
    Result<std::array<double, 2>> Transform(ProjectionDirection direction, const std::array<double, 2>& point, const WorkContext& context) const;
    /** @brief 同一PJ的PROJ加密边界算法；返回原轴范围，地理跨缝时对应最大值可小于最小值。 */
    Result<std::array<double, 4>> TransformBounds(const std::array<double, 4>& nativeBounds, const WorkContext& context) const;
    const std::string& GetIdentity() const noexcept;
    double GetAccuracyMetres() const noexcept; ///< 负数表示后端未知，不以0代替。
    /** @brief 实际选定pipeline仅含可分离的角轴/单位/Mercator构件；只用于精确边界快路，不收窄通用后备。 */
    bool HasSeparableDisplayAxes() const noexcept;

private:
    struct State;
    explicit ProjectionOperation(std::shared_ptr<State> state) noexcept;
    std::shared_ptr<State> state;
};
}
}
