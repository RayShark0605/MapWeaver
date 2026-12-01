#pragma once

#include "PngDecoder.h"

namespace mapweaver
{
namespace detail
{
/** @brief 验证编码原尺寸的静态 8 位 JPEG，输出不透明 RGBA；不将照片取向应用到已知的地图网格。 */
Result<std::shared_ptr<const RgbaImage>> DecodeJpeg(const std::uint8_t* bytes, std::size_t numBytes, std::uint32_t width, std::uint32_t height, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
}
}
