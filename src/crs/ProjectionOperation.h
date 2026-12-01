#pragma once

#include "CrsResolver.h"
#include <mapweaver/CoordinateOperationDescription.h>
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
     * @brief 从同owner的原快照和已验证资源按策略创建同一可逆二维操作。
     * @details Strict保持原非ballpark首选规则；BestAvailable选可执行的有定义候选，必要时近似并记录质量。
     * 不联网或搜索用户资源，不补必要高度/历元；停止和期限不会被候选替代掩盖。
     * 同一原未知局部快照允许恒等，不由同名/相同WKT猜独立局部参考关系。
     */
    static Result<std::shared_ptr<ProjectionOperation>> Create(const CrsSnapshot& source, const CrsSnapshot& target,
        const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context, CoordinateOperationPolicy policy = CoordinateOperationPolicy::Strict);

    /**
     * @brief 使用同一PJ正/逆变换一个原轴二维点，单位沿该方向输入/输出CRS。
     * @details 每次借用当前工作及绝对期限，入口/调用后检查停止；无效输入或自然域失败
     * 不返回部分值，不补必要高度/历元。影像批处理须逐有界批检查同一原工作。
     */
    Result<std::array<double, 2>> Transform(ProjectionDirection direction, const std::array<double, 2>& point, const WorkContext& context) const;
    /** @brief 同一PJ的PROJ加密边界算法；返回原轴范围，地理跨缝时对应最大值可小于最小值。 */
    Result<std::array<double, 4>> TransformBounds(const std::array<double, 4>& nativeBounds, const WorkContext& context) const;
    /** @brief 成图时已选定的可执行管线；空串仅表示原快照恒等。只供原帧点选冻结，不对外解析。 */
    const std::string& GetPipeline() const noexcept;
    /** @brief 用同一已核验资源恢复冻结管线到独立上下文，不重选操作、不跨线程共享 PJ。 */
    static Result<std::shared_ptr<ProjectionOperation>> Restore(const std::string& pipeline, const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context);
    const std::string& GetIdentity() const noexcept;
    double GetAccuracyMetres() const noexcept; ///< 负数表示后端未知，不以0代替。
    /** @brief 填写实际操作身份、数据库、精度与质量，不修改描述中的来源/目标及显示轴快照。 */
    void FillDescription(CoordinateOperationDescription& description) const;
    /** @brief 实际选定pipeline仅含可分离的角轴/单位/Mercator构件；只用于精确边界快路，不收窄通用后备。 */
    bool HasSeparableDisplayAxes() const noexcept;

private:
    struct State;
    explicit ProjectionOperation(std::shared_ptr<State> state) noexcept;
    std::shared_ptr<State> state;
};
}
}
