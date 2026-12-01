#pragma once

#include "PngDecoder.h"

namespace mapweaver
{
namespace detail
{
/**
 * @brief 解码已获准服务返回的 WebP 为非预乘 RGBA8，尺寸必须与协议原图网格一致。
 * @details 动画只产生第一张完整展示画布；图块以声明的位置绘制在透明初始画布上，
 * 不使用可选的动画背景色，不解码后续帧像素，不改变服务地理范围。Exif 仅记录主图 IFD0 的方向；
 * 不旋转地图像元，不能凭可能来自缩略图的提示改写协议编码尺寸。
 * 输入借用至同步调用结束；输出持有本账本租约。取消、损坏、预算与不能解释的颜色信息分别报告。
 */
Result<std::shared_ptr<const RgbaImage>> DecodeWebp(const std::uint8_t* bytes, std::size_t numBytes, std::uint32_t expectedWidth, std::uint32_t expectedHeight, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
}
}
