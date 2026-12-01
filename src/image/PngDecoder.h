#pragma once

#include "../runtime/RuntimeState.h"

namespace mapweaver
{
namespace detail
{
struct LinearImage;
/** @brief 已验证地图源样本；普通图保留原精度 RGBA8，颜色转换过的图使用单独的线性浮点平面。
 * 有效性掩码独立于透明度，不能从 alpha 推断缺片。 */
struct RgbaImage
{
    AllocationLease lease;
    AllocationLease additionalPlaneLease; ///< 仅在独立样本/掩码需与首份租约有不同分配时使用。
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool assumedSrgb = false;
    std::uint8_t exifOrientation = 0; ///< 原图的 Exif 取向提示；0 为未声明，不改协议原图的方向。
    bool isStaticPreview = false; ///< true 表示动画容器仅取首展示画布，不表示地图请求部分失败。
    bool usedIccProfile = false; ///< 仅在配置实际执行成功后置真；线性平面本身不必然来自 ICC。
    std::vector<std::uint8_t> pixels;
    std::vector<std::uint8_t> validity; ///< 空为全部有效；拼接缺片独立标无效，不借alpha表达。
    std::shared_ptr<const LinearImage> linear; ///< 存在时为权威的线性 sRGB 预乘数据；禁止再解传递函数、再次乘 alpha 或取未校色字节作为最终输出。
    std::shared_ptr<const TiffSourceMetadata> tiff;
};
/** @brief 有界静态RGB/RGBA PNG叶子适配，颜色主声明在解码前明确解释。 */
Result<std::shared_ptr<const RgbaImage>> DecodePng(const std::uint8_t* bytes, std::size_t numBytes, std::uint32_t expectedWidth, std::uint32_t expectedHeight, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
} // namespace detail
} // namespace mapweaver
