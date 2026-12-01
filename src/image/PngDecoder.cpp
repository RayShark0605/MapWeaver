#include "PngDecoder.h"
#include "IccTransform.h"
#include <cmath>
#include <cstring>
#include "PngRead.h"
#include "../http/NativeMemory.h"
#include <algorithm>
#include <limits>

namespace mapweaver
{
namespace detail
{
namespace
{
int IsStopped(void* context)
{
    return static_cast<const WorkContext*>(context)->IsStopRequested() ? 1 : 0;
}

Status ReadDeclaredSpace(const PngReadState& state, DeclaredRgbSpace& space)
{
    if (state.colorFlags & 1)
    {
        // C 叶已限定 full range、恒等矩阵、线性或 sRGB TRC；三组图像原色均为 D65。
        space.useSrgbTransfer = state.cicp[1] == 13;
        if (state.cicp[0] == 12)
        {
            space.xy = {{0.3127, 0.3290, 0.680, 0.320, 0.265, 0.690, 0.150, 0.060}};
        }
        else if (state.cicp[0] == 9)
        {
            space.xy = {{0.3127, 0.3290, 0.708, 0.292, 0.170, 0.797, 0.131, 0.046}};
        }
        return Status::Ok();
    }
    space.decodeExponent = 100000.0 / state.imageGamma;
    if (!(state.colorFlags & 16))
    {
        // 仅由灰度 gAMA 到达此处；参考白相对归一化的中性轴不需要猜测一个有色 RGB 通道的原色。
        return Status::Ok();
    }
    const auto* const points = state.chromaticities;
    const auto invalid = []
    {
        return Status::Error(StatusCode::InvalidImage, OperationStage::Processing, "PNG cHRM 不能形成有意义的 RGB 原色与白点");
    };
    for (std::size_t index = 0; index < 8; index += 2)
    {
        if (points[index] > 100000 || !points[index + 1] || points[index + 1] > 100000 - points[index])
        {
            return invalid();
        }
        space.xy[index] = points[index] / 100000.0;
        space.xy[index + 1] = points[index + 1] / 100000.0;
    }
    // 用原始定点整数判定三原色非共线与白点在其内部，避免零面积或非正比例进入 CMM 后得到无意义的“成功”。
    const auto orientation = [&](const std::size_t first, const std::size_t second, const std::size_t third)
    {
        return (static_cast<std::int64_t>(points[second]) - points[first]) * (static_cast<std::int64_t>(points[third + 1]) - points[first + 1]) - (static_cast<std::int64_t>(points[second + 1]) - points[first + 1]) * (static_cast<std::int64_t>(points[third]) - points[first]);
    };
    const auto side = orientation(2, 4, 6);
    const auto inside = [&](const std::int64_t value)
    {
        return side > 0 ? value > 0 : value < 0;
    };
    if (!side || !inside(orientation(2, 4, 0)) || !inside(orientation(4, 6, 0)) || !inside(orientation(6, 2, 0)))
    {
        return invalid();
    }
    return Status::Ok();
}
} // namespace

Result<std::shared_ptr<const RgbaImage>> DecodePng(const std::uint8_t* bytes, const std::size_t numBytes, const std::uint32_t expectedWidth, const std::uint32_t expectedHeight, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    using Output = Result<std::shared_ptr<const RgbaImage>>;
    const auto failed = [](const StatusCode code)
    {
        return Output::Failure(Status::Error(code, OperationStage::Processing, "PNG input could not produce the requested static sRGB image"));
    };
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if (bytes == nullptr || numBytes == 0 || expectedWidth == 0 || expectedHeight == 0)
    {
        return failed(StatusCode::InvalidArgument);
    }
    const auto numPixels = static_cast<std::uint64_t>(expectedWidth) * expectedHeight;
    if (numBytes > limits.numImageBodyBytes || expectedWidth > limits.numImageSidePixels || expectedHeight > limits.numImageSidePixels || numPixels > limits.numImagePixels || numPixels > (std::numeric_limits<std::size_t>::max() - 4096) / 4)
    {
        return failed(StatusCode::ResourceExhausted);
    }
    const auto reservation = ledger.TryReserve(4096 + numPixels * 4);
    if (!reservation.IsSuccess())
    {
        return Output::Failure(reservation.GetStatus());
    }
    const auto image = std::make_shared<RgbaImage>();
    image->lease = *reservation.GetValue();
    image->width = expectedWidth;
    image->height = expectedHeight;
    image->pixels.resize(static_cast<std::size_t>(numPixels) * 4);
    const auto domain = std::make_shared<NativeMemoryDomain>(ledger);
    const NativeMemoryScope scope(domain);
    PngReadState state{};
    state.bytes = bytes;
    state.numBytes = numBytes;
    state.width = expectedWidth;
    state.height = expectedHeight;
    state.numTraversalNodes = limits.numTraversalNodes;
    state.pixels = image->pixels.data();
    state.context = const_cast<WorkContext*>(&context);
    state.IsStopped = IsStopped;
    state.Allocate = AllocateNativeBytes;
    state.Free = FreeNativeBytes;
    const auto code = ReadPngLeaf(&state, static_cast<std::size_t>(std::min<std::uint64_t>(limits.numIccBytes, std::numeric_limits<std::size_t>::max())));
    using NativeBuffer = std::unique_ptr<void, decltype(&FreeNativeBytes)>;
    const NativeBuffer compressed(state.compressedIcc, FreeNativeBytes);
    const NativeBuffer profile(state.icc, FreeNativeBytes);
    const NativeBuffer wide(state.widePixels, FreeNativeBytes);
    if (code != 0)
    {
        if (code == 4)
        {
            return Output::Failure(context.GetStopStatus());
        }
        return failed(domain->exhausted.load() || code == 3 ? StatusCode::ResourceExhausted : code == 2 ? StatusCode::UnsupportedInput : StatusCode::InvalidImage);
    }
    image->assumedSrgb = state.assumedSrgb != 0;
    image->isStaticPreview = state.isStaticPreview != 0;
    if (state.effectiveIcc || state.effectiveSdr)
    {
        DeclaredRgbSpace declared;
        if (state.effectiveSdr)
        {
            const auto valid = ReadDeclaredSpace(state, declared);
            if (!valid.IsSuccess())
            {
                return Output::Failure(valid);
            }
        }
        const auto layout = state.effectiveIcc && state.sourceIsGray ? IccSampleLayout::ExpandedGrayRgba : IccSampleLayout::Rgba;
        const auto stride = static_cast<std::size_t>(expectedWidth) * (state.outputDepth == 16 ? 8 : 4);
        const IccPixelView original{state.widePixels ? state.widePixels : state.pixels, stride * expectedHeight, stride, expectedWidth, expectedHeight, layout, static_cast<std::uint8_t>(state.outputDepth)};
        const auto converted = state.effectiveIcc ? ConvertIccToLinear(state.icc, state.numIcc, original, ledger, context, limits) : ConvertDeclaredRgbToLinear(declared, original, ledger, context, limits);
        if (!converted.IsSuccess())
        {
            return Output::Failure(converted.GetStatus());
        }
        image->linear = *converted.GetValue();
        image->usedIccProfile = state.effectiveIcc != 0;
    }
    else if (state.outputDepth == 16)
    {
        // 假定/确认为 sRGB 的高位深图也直接转线性；绝不为进入旧 8 位快径而先 strip_16。
        const auto converted = MakeLinearImage(expectedWidth, expectedHeight, ledger, limits);
        if (!converted.IsSuccess())
        {
            return Output::Failure(converted.GetStatus());
        }
        auto& output = (*converted.GetValue())->pixels;
        for (std::size_t index = 0; index < numPixels; index++)
        {
            if ((index & 255) == 0 && context.IsStopRequested())
            {
                return Output::Failure(context.GetStopStatus());
            }
            std::uint16_t samples[4];
            std::memcpy(samples, state.widePixels + index * 8, sizeof(samples));
            const double alpha = samples[3] / 65535.0;
            for (std::size_t channel = 0; channel < 3; channel++)
            {
                const auto value = samples[channel] / 65535.0;
                const auto linear = value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
                output[index * 4 + channel] = static_cast<float>(linear * alpha);
            }
            output[index * 4 + 3] = static_cast<float>(alpha);
        }
        image->linear = *converted.GetValue();
    }
    return Output::Success(image);
}
} // namespace detail
} // namespace mapweaver
