#pragma once

#include "../runtime/RuntimeState.h"
#include <map>

namespace mapweaver
{
namespace detail
{
namespace servicejson
{
enum class Kind
{
    Null,
    String,
    Number,
    Boolean,
    Array,
    Object
};
struct Node
{
    Kind kind;
    std::string value;
    std::vector<std::size_t> children;
    std::map<std::string, std::size_t> members;
};
/** @brief 单个已授权的服务响应的有界 UTF-8 JSON 树；保留数字文本，重复键和坏正文不覆盖成成功。 */
class Tree
{
public:
    /** @param exceededInputLimit 非空时，仅单份 JSON 的正文、节点或深度越限返回 true；共享预算不足仍单独处理。 */
    Status Parse(const std::uint8_t* bytes, std::size_t size, const WorkContext& context, const BudgetLimits& limits, BudgetLedger* ledger = nullptr, bool* exceededInputLimit = nullptr);
    const Node* Field(const Node& object, const std::string& name) const;
    const Node* Object(const Node& object, const std::string& name) const;
    const Node* Array(const Node& object, const std::string& name) const;
    std::string String(const Node& object, const std::string& name) const;
    bool Integer(const Node& object, const std::string& name, std::int64_t& value) const;
    static bool Integer(const Node& node, std::int64_t& value); ///< 读取单个 JSON 整数（如数组元素），不经 double 丢失毫秒精度。
    bool Number(const Node& object, const std::string& name, double& value) const;
    void AppendJson(const Node& node, std::string& output) const;
    static std::string Quote(const std::string& text);
    std::vector<Node> nodes;
private:
    std::vector<AllocationLease> leases;
};
}
}
}
