#pragma once

#include "CapabilitiesInterpreter.h"
#include "../http/HttpRequest.h"
#include <mapweaver/Identify.h>

namespace mapweaver
{
namespace detail
{
/** @brief 从完整声明中选择受支持的返回类型；空结果意味着不可协商，不自动换格式再发。 */
std::string SelectInfoFormat(const std::vector<std::string>& offered, const std::string& explicitFormat);
/** @brief 有界解释一份独立来源的响应；不联网、不执行 HTML/XML 外部内容。 */
Status InterpretFeatureInfo(const HttpResponse& response, IdentifyLayerResult& layer, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
/** @brief 解释合法 UTF-8 JSON 或 GML；未知但完整的配置档留作标记文本。 */
Status InterpretInfoJson(const std::string& text, IdentifyLayerResult& layer, const WorkContext& context, const BudgetLimits& limits);
Status InterpretInfoTree(const CapabilitiesXmlDocument& tree, IdentifyLayerResult& layer, const WorkContext& context, const BudgetLimits& limits);
}
}
