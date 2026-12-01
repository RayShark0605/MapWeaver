#pragma once

#include <mapweaver/WmsSourceSnapshot.h>
#include "../runtime/RuntimeState.h"

namespace mapweaver
{
namespace detail
{
// 私有可移动构建值；租约覆盖输出容器，公开发布后仅由const快照持有。
struct WmsDocument
{
    AllocationLease vectorLease;
    std::vector<AllocationLease> layerLeases;
    std::vector<AllocationLease> diagnosticLeases;
    WmsVersion version = WmsVersion::V130;
    std::vector<std::string> mapAddresses;
    std::vector<std::string> infoAddresses;
    std::vector<std::string> infoFormats;
    std::vector<std::string> formats;
    std::vector<std::string> exceptionFormats;
    std::vector<WmsLayerInfo> layers;
    std::vector<std::shared_ptr<const WmsCrsListRecord>> crsLists;
    std::vector<WmsDiagnostic> diagnostics;
    std::uint32_t maxWidth = 0;
    std::uint32_t maxHeight = 0;
};

// 同步CPU叶子；不复制完整HTTP正文，不取外部资源，分块检查同一逻辑任务的停止/期限。
Result<std::shared_ptr<const WmsDocument>> ParseCapabilities(const std::uint8_t* body, std::size_t numBytes, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
} // namespace detail
} // namespace mapweaver
