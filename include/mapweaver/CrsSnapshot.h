#pragma once

#include <mapweaver/CrsDefinition.h>
#include <mapweaver/Result.h>
#include <cstdint>
#include <memory>
#include <vector>

namespace mapweaver
{
namespace detail
{
struct CrsRecord;
class CrsResolver;
class RuntimeState;
struct DirectGridPlan;
} // namespace detail

/** @brief A批次可完整解释的二维CRS类别，不代表已经进行坐标变换。 */
enum class CrsKind
{
    Geographic,
    Projected,
    Engineering
};

/** @brief 一个原生CRS轴；unitToSi为角度到弧度或长度到米的正有限因子。 */
struct CrsAxis
{
    std::string name;
    std::string direction;
    std::string unitName;
    double unitToSi = 0.0;
};

/**
 * @brief 显示平面到原生元组的显式轴映射；不隐含重投影。
 * @details displayX/displayY采用各自所映射轴的原单位；sign仅为+1或-1。
 * native[xAxisIndex]=displayX*xSign，native[yAxisIndex]=displayY*ySign。
 * 轴索引必须为不同的0/1；映射不宣称工程轴等于真实东/北。
 */
struct DisplayAxisMapping
{
    std::uint32_t xAxisIndex = 0;
    std::uint32_t yAxisIndex = 1;
    int xSign = 1;
    int ySign = 1;
};

/**
 * @brief 后台形成的不可变二维CRS解释，公开接口不含第三方类型。
 * @details 任意合法调用线程可读或释放；可在任务/会话/Runtime关闭后保留。
 * 最后拥有者释放前持续归属原账本；保留不授予新任务或当前呈现资格。
 * 返回引用借用本快照，寿命不超过仍持有的快照；解析成功不证明任意变换可执行。
 * 未注册参考之间不凭同名或相同字段自动判同；同一只读快照可显式复用于本地参考。
 * 原生子午线等完整信息保存在CanonicalWkt；不能把简要轴方向当作完整空间映射。
 */
class CrsSnapshot
{
public:
    /** @return 已完整解释的二维类别；不表示变换已执行。 */
    CrsKind GetKind() const noexcept;
    /** @return 借用原输入方言/完整文本，不是改写后的协议请求标识。 */
    const CrsDefinition& GetDefinition() const noexcept;
    /** @return 按原生顺序保留的轴/方向/单位；斜轴等信息需结合完整WKT。 */
    const std::vector<CrsAxis>& GetAxes() const noexcept;
    /** @return 借用后台导出的完整WKT2；其中身份不代替严格参考与网格证明。 */
    const std::string& GetCanonicalWkt() const noexcept;
    /** @return 已固定数据库的内容身份，不是防伪签名或真实大地精度认证。 */
    const std::string& GetDatabaseHash() const noexcept;
    /** @return 仅可证明的正交东/北方向有默认映射；斜轴/未知方向明确失败。 */
    Result<DisplayAxisMapping> GetDefaultDisplayMapping() const;

private:
    friend class detail::CrsResolver;
    friend class detail::RuntimeState;
    friend struct detail::DirectGridPlan;
    explicit CrsSnapshot(std::shared_ptr<const detail::CrsRecord> record);
    std::shared_ptr<const detail::CrsRecord> record;
};
} // namespace mapweaver
