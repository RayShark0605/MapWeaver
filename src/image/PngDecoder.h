#pragma once

#include "../runtime/RuntimeState.h"

namespace mapweaver
{
namespace detail
{
/** @brief 已校验原精度RGBA8；隐藏透明颜色保留，不把alpha当无效mask。 */
struct RgbaImage
{
    AllocationLease lease;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool assumedSrgb = false;
    std::vector<std::uint8_t> pixels;
    std::vector<std::uint8_t> validity; ///< 空为全部有效；拼接缺片独立标无效，不借alpha表达。
};
/** @brief 有界静态RGB/RGBA PNG叶子适配，颜色主声明在解码前明确解释。 */
Result<std::shared_ptr<const RgbaImage>> DecodePng(const std::uint8_t* bytes, std::size_t numBytes, std::uint32_t expectedWidth, std::uint32_t expectedHeight, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
} // namespace detail
} // namespace mapweaver
