#include "ServiceJson.h"
#include <proj/internal/vendor/nlohmann/json.hpp>
#include <cmath>
#include <locale>
#include <sstream>
#include <limits>

namespace mapweaver
{
namespace detail
{
namespace servicejson
{
using Json = nlohmann::json;
namespace
{
enum class ReadFailure
{
    InvalidInput,
    InputLimit,
    SharedBudget
};
class Reader final : public nlohmann::json_sax<Json>
{
  public:
    Reader(std::vector<Node>& nodes, const WorkContext& context, const BudgetLimits& limits, BudgetLedger* ledger, std::vector<AllocationLease>& leases)
        : nodes(nodes), context(context), limits(limits), ledger(ledger), leases(leases)
    {
    }
    bool null() override
    {
        return Add(Kind::Null, "null");
    }
    bool boolean(bool value) override
    {
        return Add(Kind::Boolean, value ? "true" : "false");
    }
    bool number_integer(number_integer_t value) override
    {
        return Add(Kind::Number, std::to_string(value));
    }
    bool number_unsigned(number_unsigned_t value) override
    {
        return Add(Kind::Number, std::to_string(value));
    }
    bool number_float(number_float_t, const string_t& token) override
    {
        return Add(Kind::Number, token);
    }
    bool string(string_t& value) override
    {
        return Add(Kind::String, std::move(value));
    }
    bool binary(binary_t&) override
    {
        return false;
    }
    bool start_object(std::size_t) override
    {
        return Open(Kind::Object);
    }
    bool start_array(std::size_t) override
    {
        return Open(Kind::Array);
    }
    bool end_object() override
    {
        stack.pop_back();
        return true;
    }
    bool end_array() override
    {
        stack.pop_back();
        return true;
    }
    bool key(string_t& value) override
    {
        auto& object = nodes[stack.back()];
        pending = std::move(value);
        return object.members.emplace(pending, 0).second;
    }
    bool parse_error(std::size_t, const std::string&, const nlohmann::detail::exception&) override
    {
        return false;
    }
    std::vector<Node>& nodes;
    ReadFailure failure = ReadFailure::InvalidInput;

  private:
    bool Add(Kind kind, std::string value)
    {
        if (nodes.size() >= limits.numTraversalNodes)
        {
            failure = ReadFailure::InputLimit;
            return false;
        }
        if (context.IsStopRequested())
        {
            return false;
        }
        if (ledger && nodes.size() % 128 == 0)
        {
            const auto lease = ledger->TryReserve(128 * 480);
            if (!lease.IsSuccess())
            {
                failure = ReadFailure::SharedBudget;
                return false;
            }
            leases.push_back(*lease.GetValue());
        }
        const auto index = nodes.size();
        if (!stack.empty())
        {
            auto& parent = nodes[stack.back()];
            if (parent.kind == Kind::Object)
            {
                parent.members.at(pending) = index;
            }
            else
            {
                parent.children.push_back(index);
            }
        }
        nodes.push_back({kind, std::move(value), {}, {}});
        return true;
    }
    bool Open(Kind kind)
    {
        if (stack.size() >= limits.numTraversalDepth || stack.size() >= 256)
        {
            failure = ReadFailure::InputLimit;
            return false;
        }
        if (!Add(kind, {}))
        {
            return false;
        }
        stack.push_back(nodes.size() - 1);
        return true;
    }
    const WorkContext& context;
    const BudgetLimits& limits;
    BudgetLedger* ledger;
    std::vector<AllocationLease>& leases;
    std::vector<std::size_t> stack;
    std::string pending;
};
}
const Node* Tree::Field(const Node& object, const std::string& name) const
{
    const auto found = object.members.find(name);
    return found == object.members.end() ? nullptr : &nodes[found->second];
}
void Tree::AppendJson(const Node& node, std::string& output) const
{
    if (node.kind == Kind::Object || node.kind == Kind::Array)
    {
        const bool object = node.kind == Kind::Object;
        output += object ? '{' : '[';
        bool first = true;
        if (object)
        {
            for (const auto& entry : node.members)
            {
                if (!first)
                {
                    output += ',';
                }
                first = false;
                output += Json(entry.first).dump() + ":";
                AppendJson(nodes[entry.second], output);
            }
        }
        else
        {
            for (const auto index : node.children)
            {
                if (!first)
                {
                    output += ',';
                }
                first = false;
                AppendJson(nodes[index], output);
            }
        }
        output += object ? '}' : ']';
    }
    else
    {
        output += node.kind == Kind::String ? Json(node.value).dump() : node.value;
    }
}

Status Tree::Parse(const std::uint8_t* bytes, const std::size_t size, const WorkContext& context, const BudgetLimits& limits, BudgetLedger* ledger, bool* exceededInputLimit)
{
    if (exceededInputLimit)
    {
        *exceededInputLimit = false;
    }
    if (!nodes.empty() || !bytes || !size)
    {
        return Status::Error(StatusCode::UnexpectedResponse, OperationStage::Processing, "服务未返回可读取的 JSON 对象");
    }
    if (size > limits.numMetadataBytes)
    {
        if (exceededInputLimit)
        {
            *exceededInputLimit = true;
        }
        return Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "服务 JSON 超过正文预算");
    }
    if (ledger)
    {
        const auto lease = ledger->TryReserve(8192 + 4ULL * size);
        if (!lease.IsSuccess())
        {
            return lease.GetStatus();
        }
        leases.push_back(*lease.GetValue());
    }
    Reader reader(nodes, context, limits, ledger, leases);
    if (!Json::sax_parse(bytes, bytes + size, &reader) || nodes.empty())
    {
        if (context.IsStopRequested())
        {
            return context.GetStopStatus();
        }
        if (exceededInputLimit)
        {
            *exceededInputLimit = reader.failure == ReadFailure::InputLimit;
        }
        return Status::Error(reader.failure == ReadFailure::InvalidInput ? StatusCode::UnexpectedResponse : StatusCode::ResourceExhausted, OperationStage::Processing, "服务 JSON 无法完整解析、含重复键或超出限额");
    }
    return context.IsStopRequested() ? context.GetStopStatus() : Status::Ok();
}
const Node* Tree::Object(const Node& object, const std::string& name) const
{
    const auto* field = Field(object, name);
    return field && field->kind == Kind::Object ? field : nullptr;
}
const Node* Tree::Array(const Node& object, const std::string& name) const
{
    const auto* field = Field(object, name);
    return field && field->kind == Kind::Array ? field : nullptr;
}
std::string Tree::String(const Node& object, const std::string& name) const
{
    const auto* field = Field(object, name);
    return field && field->kind == Kind::String ? field->value : std::string();
}
bool Tree::Integer(const Node& object, const std::string& name, std::int64_t& value) const
{
    const auto* field = Field(object, name);
    return field && Integer(*field, value);
}
bool Tree::Integer(const Node& node, std::int64_t& value)
{
    if (node.kind != Kind::Number || node.value.find_first_of(".eE") != std::string::npos)
    {
        return false;
    }
    std::istringstream stream(node.value);
    stream.imbue(std::locale::classic());
    return (stream >> value) && stream.eof();
}
bool Tree::Number(const Node& object, const std::string& name, double& value) const
{
    const auto* field = Field(object, name);
    if (!field || field->kind != Kind::Number)
    {
        return false;
    }
    std::istringstream stream(field->value);
    stream.imbue(std::locale::classic());
    return (stream >> value) && stream.eof() && std::isfinite(value);
}
std::string Tree::Quote(const std::string& text)
{
    return Json(text).dump();
}
}
}
}
