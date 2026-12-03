#pragma once

#include "PngDecoder.h"

namespace mapweaver
{
namespace detail
{
/** @brief 将服务 GIF 的第一张展示画布解为非预乘 RGBA8，大小必须等于协议图像网格。
 * @details 首图块外使用有效全局调色板背景，否则透明；图块内透明索引保留透明。多张图像只标静态预览。
 * 头后的内容块与非空数据子块共用 numTraversalNodes，不因后续帧不播放而放弃容器检查。
 * 输入同步借用，返回快照持有输出的账本租约；取消、超预算、损坏及未支持的颜色扩展分别报告。 */
Result<std::shared_ptr<const RgbaImage>> DecodeGif(const std::uint8_t* bytes, std::size_t numBytes, std::uint32_t expectedWidth, std::uint32_t expectedHeight, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
/** @brief 将服务 BMP 的受支持调色板、RGB、位掩码或 RLE 图像解为非预乘 RGBA8。
 * @details 按文件行序重排，不改变服务网格；无 alpha 掩码的保留字节不是透明度。
 * BITMAPINFOHEADER 的三项 RGB 掩码后可有优化调色表；色表项不参与掩码解释。
 * RLE 里跳过的像元透明，实际编码的 0 号颜色仍按调色板不透明显示。
 * 不读外链颜色文件，不将未支持的颜色空间假作 sRGB；输入及资源归属同 DecodeGif。 */
Result<std::shared_ptr<const RgbaImage>> DecodeBmp(const std::uint8_t* bytes, std::size_t numBytes, std::uint32_t expectedWidth, std::uint32_t expectedHeight, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
} // namespace detail
} // namespace mapweaver
