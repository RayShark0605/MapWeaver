#pragma once

#include "LinearImage.h"
#include <array>

namespace mapweaver
{
namespace detail
{
/** @brief 原始设备颜色的内存排布。带 alpha 的输入均为非预乘，alpha 从不进入颜色转换。
 * @details ExpandedGrayRgba 只用于已确认原始灰度、由解码器等值复制为 RGB 的输入；不能借此给真实 RGB 绑定灰度 profile。 */
enum class IccSampleLayout
{
    Gray,
    GrayAlpha,
    Rgb,
    Rgba,
    ExpandedGrayRgba
};

/** @brief 借用至同步调用结束的交错、从顶至底样本。16 位为已规范到宿主字节序的无符号整数，不要求对齐。
 * @details rowStride/numBytes 单位均为字节；允许行填充，但最后一行必须完整。工作域不从显示器、系统或文件目录补资料。 */
struct IccPixelView
{
    const std::uint8_t* data = nullptr;
    std::size_t numBytes = 0;
    std::size_t rowStride = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    IccSampleLayout layout = IccSampleLayout::Rgba;
    std::uint8_t bitsPerSample = 8;
};

/** @brief 将有据的 Gray/RGB ICC v2/v4 SDR 输入按相对色度转为线性 sRGB，再将 RGB 乘以原 alpha 一次。
 * @details 接受能够形成真正相对色度输入通路的常见矩阵/TRC 或 LUT；不启用黑点补偿或按嵌入偏好切换意图。
 * 返回的浮点工作平面保留有限域外值，无 8 位中转，不宣称转换后仍是原始编码样本。
 * profile 与 pixels 不被修改或持有；结果租约依附本次账本。取消/到期、超预算、损坏与超出配置分别报告。 */
Result<std::shared_ptr<LinearImage>> ConvertIccToLinear(const std::uint8_t* profile, std::size_t numProfileBytes, const IccPixelView& pixels, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);

/** @brief 非嵌入 ICC 的明示 SDR 图像颜色。xy 顺序为白、红、绿、蓝；RGB 的幂指数是编码到线性，而非 PNG 文件中的图像 gamma。
 * useSrgbTransfer 为真时使用含线性趾部的标准 sRGB 曲线，不以近似的单指数取代。 */
struct DeclaredRgbSpace
{
    std::array<double, 8> xy{{0.3127, 0.3290, 0.6400, 0.3300, 0.3000, 0.6000, 0.1500, 0.0600}};
    double decodeExponent = 1.0;
    bool useSrgbTransfer = false;
};

/** @brief 把已解释原色/白点/传递函数的直通 RGBA8/16 转到同一相对色度线性平面；不伪装成使用了嵌入 ICC。
 * @details 灰度需由解码器扩展为三项相等的直通 RGB。无文件读写，账本、取消、alpha、域外保留规则与 ConvertIccToLinear 相同。 */
Result<std::shared_ptr<LinearImage>> ConvertDeclaredRgbToLinear(const DeclaredRgbSpace& space, const IccPixelView& pixels, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
} // namespace detail
} // namespace mapweaver
