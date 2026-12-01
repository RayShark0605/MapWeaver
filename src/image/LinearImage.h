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
/** @brief 校验实际图像的权威像素平面与尺寸；没有转换平面时才检查编码 RGBA8。 */
bool HasSourcePixelPlane(const RgbaImage& source) noexcept;
/** @brief 从已验证源像素读单个预乘线性像素；offset 为通道偏移且调用者已核对边界。
 * 有配置的浮点源不经 8 位，普通 sRGB 与已有解码/舍入路径一致。 */
void ReadSourceLinearPixel(const RgbaImage& source, std::size_t offset, float* output) noexcept;
} // namespace detail
} // namespace mapweaver
