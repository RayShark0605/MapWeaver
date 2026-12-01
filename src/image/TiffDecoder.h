#pragma once

#include "PngDecoder.h"
#include "TiffRegistration.h"

namespace mapweaver
{
namespace detail
{
/** @brief 解码服务已经渲染的 TIFF 主图，并与物理操作网格比对其实际嵌入参考。
 * @param grid 服务返回的原图尺寸和外边界仿射。ArcGIS 动态导出必须使用真实返回而非意图网格。
 * @details 输入内存只在同步调用内借用。使用该 Runtime 已验证的内存地理库，不读取同名文件、旁车或网络。
 * 本函数不进行数值影像选带或拉伸，不用透明度代替独立 mask，不把失败图像返回为成功。 */
Result<std::shared_ptr<const RgbaImage>> DecodeTiff(const std::uint8_t* bytes, std::size_t size, const PixelGrid& grid, const CrsSnapshot& operationCrs, const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
}
}
