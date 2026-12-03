#include "GifBmpDecoder.h"
#include "WuffsRead.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <new>

namespace mapweaver
{
namespace detail
{
namespace
{
using Pixel = std::array<std::uint8_t, 4>;
using Output = Result<std::shared_ptr<const RgbaImage>>;
struct RasterLayout
{
    std::size_t numInputBytes = 0;
    std::uint32_t left = 0, top = 0, width = 0, height = 0;
    Pixel background{{0, 0, 0, 0}};
    bool hasTransparentIndex = false;
    Pixel transparentColor{{0, 0, 0, 0}};
    bool explicitSrgb = false;
    bool preview = false;
    bool useThreeBmpMasks = false;
};
Status Invalid(const char* message)
{
    return Status::Error(StatusCode::InvalidImage, OperationStage::Processing, message);
}
Status Unsupported(const char* message)
{
    return Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, message);
}
std::uint32_t U16(const std::uint8_t* input)
{
    return input[0] | (static_cast<std::uint32_t>(input[1]) << 8);
}
std::uint32_t U32(const std::uint8_t* input)
{
    return U16(input) | (U16(input + 2) << 16);
}
bool Fits(const std::size_t position, const std::size_t length, const std::size_t total)
{
    return position <= total && length <= total - position;
}
Pixel PaletteColor(const std::uint8_t* palette, const std::size_t index, const std::uint8_t alpha)
{
    const auto* color = palette + 3 * index;
    return {{color[0], color[1], color[2], alpha}};
}
Status GifTraversalLimit()
{
    return Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "GIF 图像、扩展或数据子块超过结构遍历预算");
}
Status SkipGifBlocks(const std::uint8_t* bytes, const std::size_t size, std::size_t& position, std::uint32_t& remainingNodes, const WorkContext& context, const std::uint64_t maxPayload = std::numeric_limits<std::uint64_t>::max())
{
    unsigned blocks = 0;
    std::uint64_t payload = 0;
    while (position < size)
    {
        if (blocks++ % 128 == 0 && context.IsStopRequested())
        {
            return context.GetStopStatus();
        }
        const auto count = bytes[position++];
        if (!count)
        {
            return Status::Ok();
        }
        if (!remainingNodes)
        {
            return GifTraversalLimit();
        }
        remainingNodes--;
        if (!Fits(position, count, size))
        {
            break;
        }
        if (count > maxPayload - payload)
        {
            return Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "GIF ICC 资料超过颜色配置预算");
        }
        payload += count;
        position += count;
    }
    return Invalid("GIF 数据子块被截断或缺少终止符");
}
Status ReadGifLayout(const std::uint8_t* bytes, const std::size_t size, const std::uint32_t width, const std::uint32_t height, const WorkContext& context, const BudgetLimits& limits, RasterLayout& layout)
{
    if (size < 13 || (std::memcmp(bytes, "GIF87a", 6) != 0 && std::memcmp(bytes, "GIF89a", 6) != 0) || U16(bytes + 6) != width || U16(bytes + 8) != height)
    {
        return Invalid("GIF 文件头或逻辑屏尺寸与请求不一致");
    }
    layout.numInputBytes = size;
    std::size_t position = 13;
    const std::uint32_t numGlobal = (bytes[10] & 0x80) ? 2u << (bytes[10] & 7) : 0;
    if (!Fits(position, 3 * numGlobal, size))
    {
        return Invalid("GIF 全局调色板被截断");
    }
    const auto* global = bytes + position;
    if (bytes[11] < numGlobal)
    {
        layout.background = PaletteColor(global, bytes[11], 255);
    }
    position += 3 * numGlobal;
    bool hasTransparency = false, hasImage = false;
    std::uint8_t transparentIndex = 0;
    // 头后的内容块（含文件尾）及每个非空数据子块各计一项；所有帧共用限额。
    auto remainingNodes = limits.numTraversalNodes;
    while (position < size)
    {
        if (context.IsStopRequested())
        {
            return context.GetStopStatus();
        }
        if (!remainingNodes)
        {
            return GifTraversalLimit();
        }
        remainingNodes--;
        const auto marker = bytes[position++];
        if (marker == 0x3B)
        {
            return hasImage ? Status::Ok() : Invalid("GIF 没有可展示的图像");
        }
        if (marker == 0x21)
        {
            if (position == size)
            {
                return Invalid("GIF 扩展缺少类型");
            }
            const auto extension = bytes[position++];
            if (extension == 0xF9)
            {
                if (!Fits(position, 6, size) || bytes[position] != 4 || bytes[position + 5] != 0)
                {
                    return Invalid("GIF 图形控制扩展的长度或终止符无效");
                }
                hasTransparency = (bytes[position + 1] & 1) != 0;
                transparentIndex = bytes[position + 4];
                position += 6;
                continue;
            }
            if (extension == 0x01)
            {
                return Unsupported("GIF 文字展示块不能当作普通静态图像");
            }
            if (extension == 0xFF && Fits(position, 12, size) && bytes[position] == 11 && std::memcmp(bytes + position + 1, "ICCRGBG1012", 11) == 0)
            {
                if (!remainingNodes)
                {
                    return GifTraversalLimit();
                }
                remainingNodes--; // 同普通应用扩展一样计入标识子块。
                position += 12;
                const auto profile = SkipGifBlocks(bytes, size, position, remainingNodes, context, limits.numIccBytes);
                if (!profile.IsSuccess())
                {
                    return profile;
                }
                return Unsupported("GIF 带有尚未接入颜色转换的 ICC 扩展");
            }
        }
        else if (marker == 0x2C)
        {
            if (!Fits(position, 9, size))
            {
                return Invalid("GIF 图像描述符被截断");
            }
            const auto left = U16(bytes + position), top = U16(bytes + position + 2);
            const auto frameWidth = U16(bytes + position + 4), frameHeight = U16(bytes + position + 6);
            const auto flags = bytes[position + 8];
            position += 9;
            if (!frameWidth || !frameHeight || !Fits(left, frameWidth, width) || !Fits(top, frameHeight, height))
            {
                return Invalid("GIF 图块超出已声明的逻辑屏，不能扩张服务范围");
            }
            const std::uint32_t numLocal = (flags & 0x80) ? 2u << (flags & 7) : 0;
            if (!Fits(position, 3 * numLocal, size))
            {
                return Invalid("GIF 局部调色板被截断");
            }
            const auto* palette = numLocal ? bytes + position : global;
            const auto numColors = numLocal ? numLocal : numGlobal;
            if (!numColors || (hasTransparency && transparentIndex >= numColors))
            {
                return Invalid("GIF 图块没有有效调色板或透明索引越界");
            }
            if (!hasImage)
            {
                layout.left = left;
                layout.top = top;
                layout.width = frameWidth;
                layout.height = frameHeight;
                layout.hasTransparentIndex = hasTransparency;
                if (hasTransparency)
                {
                    layout.transparentColor = PaletteColor(palette, transparentIndex, 0);
                }
                hasImage = true;
            }
            else
            {
                layout.preview = true;
            }
            hasTransparency = false;
            position += 3 * numLocal;
            if (position == size || bytes[position] < 2 || bytes[position] > 8)
            {
                return Invalid("GIF 图块缺少合法的 LZW 码宽");
            }
            position++;
            if (position == size || bytes[position] == 0)
            {
                return Invalid("GIF 图块缺少任何图像数据子块");
            }
        }
        else
        {
            return Invalid("GIF 包含未识别的内容块");
        }
        const auto skipped = SkipGifBlocks(bytes, size, position, remainingNodes, context);
        if (!skipped.IsSuccess())
        {
            return skipped;
        }
    }
    return Invalid("GIF 缺少文件终止符");
}
std::uint32_t RightAlignMask(std::uint32_t mask)
{
    while (mask && !(mask & 1u))
    {
        mask >>= 1;
    }
    return mask;
}
Status ReadBmpMasks(const std::uint8_t* bytes, const std::size_t size, const std::uint32_t bits, const bool alphaRequired, bool& hasAlpha)
{
    if (size < (alphaRequired ? 16u : 12u))
    {
        return Invalid("BMP 缺少已声明的通道位掩码");
    }
    std::uint32_t used = 0;
    const unsigned count = size >= 16 ? 4 : 3;
    for (unsigned channel = 0; channel < count; channel++)
    {
        const auto mask = U32(bytes + channel * 4);
        if (!mask)
        {
            if (channel == 3 && !alphaRequired)
            {
                continue;
            }
            return Invalid("BMP 的 RGB 或显式 alpha 掩码为空");
        }
        if ((used & mask) || (bits < 32 && (mask >> bits)))
        {
            return Invalid("BMP 通道掩码重叠或超出像元位宽");
        }
        used |= mask;
        const auto shifted = RightAlignMask(mask);
        if ((shifted & (shifted + 1u)) != 0)
        {
            return Invalid("BMP 通道掩码不连续");
        }
        if (shifted > 255u)
        {
            return Unsupported("BMP 高位深通道不能冒充普通 RGBA8 输入");
        }
        if (channel == 3)
        {
            hasAlpha = true;
        }
    }
    return Status::Ok();
}
/** 检查 RLE 逻辑位置和索引；不复现库的解码或调色。Wuffs 会容忍超出画布的 run，不能据此发布成功。 */
Status CheckBmpRuns(const std::uint8_t* bytes, const std::size_t size, const std::uint32_t width, const std::uint32_t height, const std::uint32_t bits, const std::uint32_t colors, const WorkContext& context)
{
    std::size_t position = 0;
    std::uint32_t column = 0, row = 0;
    unsigned commands = 0;
    while (Fits(position, 2, size))
    {
        if (commands++ % 128 == 0 && context.IsStopRequested())
        {
            return context.GetStopStatus();
        }
        const auto count = bytes[position++], code = bytes[position++];
        if (!count && code == 1)
        {
            return Status::Ok();
        }
        if (row >= height)
        {
            return Invalid("BMP RLE 指令超出最后一行");
        }
        if (count)
        {
            if (count > width - column || (bits == 8 ? code >= colors : (static_cast<std::uint32_t>(code) >> 4) >= colors || (count > 1 && (code & 15u) >= colors)))
            {
                return Invalid("BMP RLE 重复段超出本行或调色板");
            }
            column += count;
        }
        else if (!code)
        {
            column = 0;
            row++;
        }
        else if (code == 2)
        {
            if (!Fits(position, 2, size))
            {
                return Invalid("BMP RLE 移位缺少参数");
            }
            const auto deltaX = bytes[position++], deltaY = bytes[position++];
            if (deltaX > width - column || deltaY >= height - row)
            {
                return Invalid("BMP RLE 移位超出图像范围");
            }
            column += deltaX;
            row += deltaY;
        }
        else
        {
            if (code > width - column)
            {
                return Invalid("BMP RLE 字面段超出本行");
            }
            const std::size_t dataBytes = bits == 8 ? code : (code + 1u) / 2u;
            const auto padded = dataBytes + (dataBytes & 1);
            if (!Fits(position, padded, size))
            {
                return Invalid("BMP RLE 字面段或字对齐填充被截断");
            }
            if (colors != (1u << bits))
            {
                for (unsigned pixel = 0; pixel < code; pixel++)
                {
                    const auto index = bits == 8 ? bytes[position + pixel] : ((bytes[position + pixel / 2] >> ((pixel & 1u) ? 0u : 4u)) & 15u);
                    if (index >= colors)
                    {
                        return Invalid("BMP RLE 字面段索引超出已声明调色板");
                    }
                }
            }
            column += code;
            position += padded;
        }
    }
    return Invalid("BMP RLE 位图缺少结束标记或编码被截断");
}
Status ReadBmpLayout(const std::uint8_t* bytes, const std::size_t size, const std::uint32_t width, const std::uint32_t height, const WorkContext& context, const BudgetLimits& limits, RasterLayout& layout)
{
    if (size < 26 || bytes[0] != 'B' || bytes[1] != 'M')
    {
        return Invalid("BMP 文件头无效");
    }
    const auto declaredSize = U32(bytes + 2);
    const std::size_t limit = declaredSize ? declaredSize : size;
    const auto pixelStart = U32(bytes + 10), header = U32(bytes + 14);
    if (limit > size || !Fits(14, header, pixelStart) || pixelStart >= limit)
    {
        return Invalid("BMP 文件长度、像素偏移或 DIB 大小不一致");
    }
    std::uint32_t bits = 0, compression = 0, numColors = 0, imageBytes = 0;
    bool topDown = false, hasAlpha = false;
    const bool core = header == 12;
    if (core)
    {
        if (U16(bytes + 18) != width || U16(bytes + 20) != height || U16(bytes + 22) != 1)
        {
            return Invalid("BMP CORE 尺寸或位平面数不符");
        }
        bits = U16(bytes + 24);
    }
    else
    {
        if (header != 40 && header != 52 && header != 56 && header != 108 && header != 124)
        {
            return Unsupported("尚未支持此 BMP DIB 头");
        }
        const auto rawHeight = U32(bytes + 22);
        topDown = (rawHeight & 0x80000000u) != 0;
        if (U32(bytes + 18) != width || (topDown ? 0u - rawHeight : rawHeight) != height || U16(bytes + 26) != 1)
        {
            return Invalid("BMP 尺寸或位平面数与请求不符");
        }
        bits = U16(bytes + 28);
        compression = U32(bytes + 30);
        imageBytes = U32(bytes + 34);
        numColors = U32(bytes + 46);
        if (header >= 108)
        {
            const auto colorSpace = U32(bytes + 70);
            if (header == 124 && colorSpace == 0x4D424544u && U32(bytes + 130) > limits.numIccBytes)
            {
                return Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "BMP 的 ICC 资料超过颜色配置预算");
            }
            if ((header == 124 && (U32(bytes + 126) || U32(bytes + 130))) || colorSpace == 0x4C494E4Bu || colorSpace == 0x4D424544u)
            {
                return Unsupported("BMP 的嵌入或外链颜色配置尚未接入，不会读取外部文件");
            }
            if (colorSpace != 0x73524742u && colorSpace != 0x57696E20u)
            {
                return Unsupported("不把不可解释的 BMP 颜色空间当作 sRGB");
            }
            layout.explicitSrgb = true;
        }
    }
    if (bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16 && bits != 24 && bits != 32)
    {
        return Unsupported("不支持该 BMP 像元位宽");
    }
    if (compression != 0 && compression != 1 && compression != 2 && compression != 3 && compression != 6)
    {
        return Unsupported("不支持该 BMP 压缩或内嵌图像方式");
    }
    if ((compression == 1 && bits != 8) || (compression == 2 && bits != 4) || (topDown && (compression == 1 || compression == 2)))
    {
        return Invalid("BMP RLE 的位宽或行序不符");
    }
    if (compression == 3 || compression == 6)
    {
        if (bits != 16 && bits != 32)
        {
            return Unsupported("BMP 掩码只接受受支持的 16 或 32 位像元");
        }
        auto available = header == 40 ? pixelStart - 54u : header - 40u;
        if (header == 40)
        {
            const auto maskBytes = compression == 6 ? 16u : 12u;
            if (available < maskBytes || numColors > (available - maskBytes) / 4)
            {
                return Invalid("BMP 位掩码或声明的优化调色表超出像素偏移");
            }
            if (compression == 3 && available >= 16)
            {
                // 40 字节 BI_BITFIELDS 标准只声明三个 RGB 掩码，后面可有优化调色表或间隔。
                // 无表时保留已支持的旧式合法第四掩码；不能作 alpha 的间隔不参与颜色解释。
                const auto fourth = U32(bytes + 66);
                const auto shifted = RightAlignMask(fourth);
                const auto rgb = U32(bytes + 54) | U32(bytes + 58) | U32(bytes + 62);
                if (numColors || (fourth & rgb) || (bits < 32 && (fourth >> bits)) || (shifted & (shifted + 1u)))
                {
                    available = 12;
                    layout.useThreeBmpMasks = fourth != 0;
                }
            }
        }
        const auto status = ReadBmpMasks(bytes + 54, available, bits, compression == 6, hasAlpha);
        if (!status.IsSuccess())
        {
            return status;
        }
    }
    if (imageBytes && !Fits(pixelStart, imageBytes, limit))
    {
        return Invalid("BMP 声明的像素数据长度超过文件内容");
    }
    const auto availablePayload = imageBytes ? static_cast<std::size_t>(imageBytes) : limit - pixelStart;
    const auto stride = ((static_cast<std::uint64_t>(width) * bits + 31) / 32) * 4;
    if (compression != 1 && compression != 2 && stride * height > availablePayload)
    {
        return Invalid("BMP 像素行或行尾填充被截断");
    }
    if (bits <= 8)
    {
        const auto capacity = 1u << bits;
        const auto count = numColors ? numColors : capacity;
        if (count > capacity || !Fits(14u + header, count * (core ? 3u : 4u), pixelStart))
        {
            return Invalid("BMP 调色板不足或颜色数越界");
        }
        if (compression == 1 || compression == 2)
        {
            const auto runs = CheckBmpRuns(bytes + pixelStart, availablePayload, width, height, bits, count, context);
            if (!runs.IsSuccess())
            {
                return runs;
            }
        }
        else if (count < capacity)
        {
            const auto perByte = 8u / bits;
            for (std::uint32_t row = 0; row < height; row++)
            {
                if (context.IsStopRequested())
                {
                    return context.GetStopStatus();
                }
                const auto* line = bytes + pixelStart + static_cast<std::size_t>(stride * row);
                for (std::uint32_t column = 0; column < width; column++)
                {
                    const auto shift = (perByte - 1u - column % perByte) * bits;
                    if (((line[column / perByte] >> shift) & (capacity - 1u)) >= count)
                    {
                        return Invalid("BMP 像元索引超出已声明调色板");
                    }
                }
            }
        }
    }
    layout.numInputBytes = pixelStart + availablePayload;
    layout.width = width;
    layout.height = height;
    // RLE 的 DELTA、提前行尾/位图尾没有给跳过位置编码索引；与真正编码的调色板 0 不同。
    layout.background[3] = hasAlpha || compression == 1 || compression == 2 ? 0 : 255;
    return Status::Ok();
}
Output Decode(const MapWeaverWuffsFormat format, const std::uint8_t* bytes, const std::size_t size, const std::uint32_t width, const std::uint32_t height, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if (!bytes || !size || !width || !height)
    {
        return Output::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Processing, "GIF/BMP 解码缺少输入或网格"));
    }
    const auto numPixels = static_cast<std::uint64_t>(width) * height;
    if (size > limits.numImageBodyBytes || width > limits.numImageSidePixels || height > limits.numImageSidePixels || numPixels > limits.numImagePixels || numPixels > (std::numeric_limits<std::size_t>::max() - 4096) / 4)
    {
        return Output::Failure(Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "GIF/BMP 编码或画布超过预算"));
    }
    RasterLayout layout;
    const auto valid = format == MapWeaverWuffsGif ? ReadGifLayout(bytes, size, width, height, context, limits, layout) : ReadBmpLayout(bytes, size, width, height, context, limits, layout);
    if (!valid.IsSuccess())
    {
        return Output::Failure(valid);
    }
    const auto numPixelBytes = static_cast<std::size_t>(numPixels) * 4;
    const auto outputLease = ledger.TryReserve(4096 + numPixelBytes);
    if (!outputLease.IsSuccess())
    {
        return Output::Failure(outputLease.GetStatus());
    }
    const auto scratchElements = (MapWeaverWuffsScratchBytes(format) + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t);
    const auto scratchLease = ledger.TryReserve(256 + scratchElements * sizeof(std::max_align_t));
    if (!scratchLease.IsSuccess())
    {
        return Output::Failure(scratchLease.GetStatus());
    }
    try
    {
        const auto image = std::make_shared<RgbaImage>();
        image->lease = *outputLease.GetValue();
        image->width = width;
        image->height = height;
        image->assumedSrgb = !layout.explicitSrgb;
        image->isStaticPreview = layout.preview;
        image->pixels.resize(numPixelBytes);
        if (layout.background != Pixel{{0, 0, 0, 0}})
        {
            for (std::uint32_t row = 0; row < height; row++)
            {
                if (context.IsStopRequested())
                {
                    return Output::Failure(context.GetStopStatus());
                }
                auto* line = image->pixels.data() + static_cast<std::size_t>(row) * width * 4;
                if (row)
                {
                    std::memcpy(line, image->pixels.data(), static_cast<std::size_t>(width) * 4);
                }
                else
                {
                    for (std::uint32_t column = 0; column < width; column++)
                    {
                        std::memcpy(line + column * 4, layout.background.data(), 4);
                    }
                }
            }
        }
        std::vector<std::max_align_t> scratch(scratchElements);
        const auto stopped = [](void* cookie) -> int
        {
            return static_cast<const WorkContext*>(cookie)->IsStopRequested();
        };
        // Wuffs 对 40 字节头按像素偏移猜测有无第四掩码。仅在确需消歧时，将三项已有字段
        // 作为等价的 52 字节头提交；不改图像字节、调色表或原输入。临时副本也归入当前账本。
        AllocationLease inputLease;
        std::vector<std::uint8_t> explicitMasks;
        if (layout.useThreeBmpMasks)
        {
            const auto reserved = ledger.TryReserve(layout.numInputBytes);
            if (!reserved.IsSuccess())
            {
                return Output::Failure(reserved.GetStatus());
            }
            inputLease = *reserved.GetValue();
            explicitMasks.reserve(layout.numInputBytes);
            for (std::size_t offset = 0; offset < layout.numInputBytes;)
            {
                if (context.IsStopRequested())
                {
                    return Output::Failure(context.GetStopStatus());
                }
                const auto count = std::min<std::size_t>(65536, layout.numInputBytes - offset);
                explicitMasks.insert(explicitMasks.end(), bytes + offset, bytes + offset + count);
                offset += count;
            }
            explicitMasks[14] = 52;
        }
        const MapWeaverWuffsReadState state{explicitMasks.empty() ? bytes : explicitMasks.data(), layout.numInputBytes, width, height, layout.left, layout.top, layout.width, layout.height, image->pixels.data(), numPixelBytes, scratch.data(), scratch.size() * sizeof(std::max_align_t), const_cast<WorkContext*>(&context), stopped};
        const auto result = MapWeaverWuffsRead(format, &state);
        if (result == MapWeaverWuffsStopped || context.IsStopRequested())
        {
            return Output::Failure(context.GetStopStatus());
        }
        if (result != MapWeaverWuffsOk)
        {
            return Output::Failure(result == MapWeaverWuffsUnsupported ? Unsupported("GIF/BMP 编码组合目前不能解释") : Invalid("GIF/BMP 像素数据无效、被截断或与声明范围不符"));
        }
        if (layout.hasTransparentIndex && layout.transparentColor != Pixel{{0, 0, 0, 0}})
        {
            // 非预乘原片保留首图块透明索引的调色板颜色；图块外透明初始画布不混入该颜色。
            for (std::uint32_t row = layout.top; row < layout.top + layout.height; row++)
            {
                if (context.IsStopRequested())
                {
                    return Output::Failure(context.GetStopStatus());
                }
                auto* pixel = image->pixels.data() + (static_cast<std::size_t>(row) * width + layout.left) * 4;
                for (std::uint32_t column = 0; column < layout.width; column++, pixel += 4)
                {
                    if (!pixel[3])
                    {
                        std::memcpy(pixel, layout.transparentColor.data(), 4);
                    }
                }
            }
        }
        return Output::Success(std::move(image));
    }
    catch (const std::bad_alloc&)
    {
        return Output::Failure(Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "GIF/BMP 解码分配失败"));
    }
}
} // namespace
Output DecodeGif(const std::uint8_t* bytes, const std::size_t size, const std::uint32_t width, const std::uint32_t height, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    return Decode(MapWeaverWuffsGif, bytes, size, width, height, std::move(ledger), context, limits);
}
Output DecodeBmp(const std::uint8_t* bytes, const std::size_t size, const std::uint32_t width, const std::uint32_t height, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    return Decode(MapWeaverWuffsBmp, bytes, size, width, height, std::move(ledger), context, limits);
}
} // namespace detail
} // namespace mapweaver
