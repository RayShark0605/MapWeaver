#pragma once

#include <cstddef>
#include <cstdint>

namespace mapweaver
{
/** @brief 标准输出的精确样本解释；白底呈现平面另行取得。 */
enum class PixelFormat
{
    Rgba8Srgb, ///< 字节RGBA；非预乘编码sRGB，alpha为线性8位覆盖。
    RgbaFloat32LinearPremultiplied ///< 原生Float32分量RGBA；线性sRGB预乘，alpha线性。
};
/** @brief 场景所需输出；不请求的格式不会按访问临时生成，不降低精度替代。 */
struct PixelOutputs
{
    bool rgba8 = true;
    bool rgbaFloat32 = false;
    bool whiteBackground = false; ///< 从同一线性结果计算的独立不透明白底RGBA8。
};
/**
 * @brief 借用不可变快照像素，寿命不超过仍持有的FrameSnapshot。
 * @details 左上起点、列向右/行向下、RGBA交错，rowStride为正字节数。
 * Float32数据满足float对齐且逐分量为32位IEC559，不是跨机序列化ABI。
 * numBytes至少覆盖最后一行有效字节；填充不参与像素真值，不能反写data。
 */
struct PixelBufferView
{
    const void* data = nullptr;
    std::size_t numBytes = 0;
    std::size_t rowStride = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    PixelFormat format = PixelFormat::Rgba8Srgb;
};
} // namespace mapweaver
