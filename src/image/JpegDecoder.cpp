#include "JpegDecoder.h"
#include "JpegRead.h"
#include "IccTransform.h"
#include "../http/NativeMemory.h"
#include <algorithm>
#include <cstring>
#include <limits>
#include <new>

extern "C" void* MapWeaverJpegAllocate(const std::size_t size) noexcept
{
    return mapweaver::detail::AllocateNativeBytes(size);
}
extern "C" void MapWeaverJpegFree(void* memory) noexcept
{
    mapweaver::detail::FreeNativeBytes(memory);
}
namespace mapweaver
{
namespace detail
{
Result<std::shared_ptr<const RgbaImage>> DecodeJpeg(const std::uint8_t* bytes, const std::size_t numBytes, const std::uint32_t width, const std::uint32_t height, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    using Output = Result<std::shared_ptr<const RgbaImage>>;
    const auto fail = [](const StatusCode code, const char* message) { return Output::Failure(Status::Error(code, OperationStage::Processing, message)); };
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if (!bytes || !numBytes || !width || !height)
    {
        return fail(StatusCode::InvalidArgument, "JPEG 需要非空正文及已知的原图尺寸");
    }
    const auto pixels = static_cast<std::uint64_t>(width) * height;
    if (numBytes > limits.numImageBodyBytes || numBytes > std::numeric_limits<unsigned long>::max() || width > limits.numImageSidePixels || height > limits.numImageSidePixels || pixels > limits.numImagePixels || pixels > (std::numeric_limits<std::size_t>::max() - 4096) / 4)
    {
        return fail(StatusCode::ResourceExhausted, "JPEG 正文或像元数超过预算");
    }
    const auto lease = ledger.TryReserve(4096 + pixels * 4);
    if (!lease.IsSuccess())
    {
        return Output::Failure(lease.GetStatus());
    }
    try
    {
        const auto image = std::make_shared<RgbaImage>();
        image->lease = *lease.GetValue();
        image->width = width;
        image->height = height;
        image->pixels.resize(static_cast<std::size_t>(pixels) * 4);
        const auto domain = std::make_shared<NativeMemoryDomain>(ledger);
        const NativeMemoryScope scope(domain);
        JpegReadState state{};
        state.bytes = bytes;
        state.numBytes = static_cast<unsigned long>(numBytes);
        state.width = width;
        state.height = height;
        state.pixels = image->pixels.data();
        state.context = const_cast<WorkContext*>(&context);
        state.IsStopped = [](void* input) { return static_cast<WorkContext*>(input)->IsStopRequested() ? 1 : 0; };
        state.maxIccBytes = static_cast<std::size_t>(std::min<std::uint64_t>(limits.numIccBytes, std::numeric_limits<std::size_t>::max()));
        state.maxTraversalNodes = limits.numTraversalNodes;
        state.maxExifDepth = limits.numTraversalDepth;
        const auto result = ReadJpegLeaf(&state);
        if (context.IsStopRequested() || result == JpegStopped)
        {
            return Output::Failure(context.GetStopStatus());
        }
        if (domain->exhausted.load() || result == JpegResourceLimit)
        {
            return fail(StatusCode::ResourceExhausted, "JPEG 解码内存或颜色配置超过预算");
        }
        if (result != JpegOk)
        {
            return result == JpegDamaged ? fail(StatusCode::InvalidImage, "JPEG 损坏、被截断或编码尺寸与请求不一致") : fail(StatusCode::UnsupportedInput, result == JpegUnsupportedColor ? "JPEG 声明了当前不能转换的颜色配置" : result == JpegUnsupportedCollection ? "当前 JPEG 配置档不支持多图像输入" : "当前只支持常见的 8 位灰度、RGB 或 YCbCr JPEG");
        }
        if (state.numIccPieces)
        {
            // 每段只借用原 JPEG 字节，一次预留一次拼接；没有第二份由 libjpeg 保存的 APP2 正文列表。
            const auto metadataLease = ledger.TryReserve(state.totalIccBytes);
            if (!metadataLease.IsSuccess())
            {
                return Output::Failure(metadataLease.GetStatus());
            }
            std::vector<std::uint8_t> profile(state.totalIccBytes);
            std::size_t position = 0;
            for (unsigned int index = 0; index < state.numIccPieces; index++)
            {
                if (context.IsStopRequested())
                {
                    return Output::Failure(context.GetStopStatus());
                }
                const auto& piece = state.icc[index];
                if (!piece.bytes || piece.length > profile.size() - position)
                {
                    return fail(StatusCode::InvalidImage, "JPEG 的 ICC 分段不完整");
                }
                std::memcpy(profile.data() + position, piece.bytes, piece.length);
                position += piece.length;
            }
            if (position != profile.size())
            {
                return fail(StatusCode::InvalidImage, "JPEG 的 ICC 总长度与片段不符");
            }
            const std::size_t numChannels = state.isGray ? 1 : 4;
            const IccPixelView samples{image->pixels.data(), static_cast<std::size_t>(pixels) * numChannels, static_cast<std::size_t>(width) * numChannels, width, height, state.isGray ? IccSampleLayout::Gray : IccSampleLayout::Rgba, 8};
            const auto converted = ConvertIccToLinear(profile.data(), profile.size(), samples, ledger, context, limits);
            if (!converted.IsSuccess())
            {
                return Output::Failure(converted.GetStatus());
            }
            image->linear = *converted.GetValue();
            image->usedIccProfile = true;
        }
        if (state.isGray)
        {
            // 灰度 profile 的输入必须是 JPEG 真正的单通道样本。转换后再原地展开只读编码平面；
            // 从尾向前移，既不覆盖未读源样本，又不分配第二块整图内存。
            for (std::size_t row = height; row != 0; row--)
            {
                if (context.IsStopRequested())
                {
                    return Output::Failure(context.GetStopStatus());
                }
                for (std::size_t column = width; column != 0; column--)
                {
                    const auto index = (row - 1) * width + column - 1;
                    const auto gray = image->pixels[index];
                    image->pixels[index * 4] = gray;
                    image->pixels[index * 4 + 1] = gray;
                    image->pixels[index * 4 + 2] = gray;
                    image->pixels[index * 4 + 3] = 255;
                }
            }
        }
        image->assumedSrgb = !state.exif.explicitSrgb && !image->usedIccProfile;
        image->exifOrientation = state.exif.orientation;
        return Output::Success(std::move(image));
    }
    catch (const std::bad_alloc&)
    {
        return fail(StatusCode::ResourceExhausted, "JPEG 解码工作内存不足");
    }
}
}
}
