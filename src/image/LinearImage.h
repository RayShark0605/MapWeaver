#pragma once

#include "PngDecoder.h"

namespace mapweaver
{
namespace detail
{
/** @brief 单任务工作缓冲；只在线性光sRGB预乘域计算，交付后不得再修改。 */
struct LinearImage
{
    AllocationLease lease;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<float> pixels;
};
Result<std::shared_ptr<LinearImage>> MakeLinearImage(std::uint32_t width, std::uint32_t height, BudgetLedger ledger, const BudgetLimits& limits);
double DecodeSrgb(std::uint8_t sample);
std::uint8_t EncodeSrgb(double linear);
} // namespace detail
} // namespace mapweaver
