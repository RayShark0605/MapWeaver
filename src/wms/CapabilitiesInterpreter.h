#pragma once

#include "CapabilitiesParser.h"
#include "CapabilitiesXml.h"

namespace mapweaver
{
namespace detail
{
// 借用同步解析树，使用同一个逻辑任务、账本、原期限；不做网络访问。
Result<std::shared_ptr<const WmsDocument>> InterpretCapabilities(const CapabilitiesXmlDocument& input, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
/** @brief 点选响应借用有界 XML 树；严格拒绝 DTD、外部实体和不支持的声明编码。 */
Status ReadInfoXml(const std::string& text, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, const std::function<Status(const CapabilitiesXmlDocument&)>& consume);
/** @brief 协议能力读取器共用有界 Expat 树；仅同步借用，不复制 WMS 业务解释。 */
Status ReadOgcXml(const std::uint8_t* bytes, std::size_t size, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, const std::function<Status(const CapabilitiesXmlDocument&)>& consume);
} // namespace detail
} // namespace mapweaver
