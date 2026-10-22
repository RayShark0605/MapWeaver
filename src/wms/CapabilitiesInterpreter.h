#pragma once

#include "CapabilitiesParser.h"
#include "CapabilitiesXml.h"

namespace mapweaver
{
namespace detail
{
// 借用同步解析树，使用同一个逻辑任务、账本、原期限；不做网络访问。
Result<std::shared_ptr<const WmsDocument>> InterpretCapabilities(const CapabilitiesXmlDocument& input, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
} // namespace detail
} // namespace mapweaver
