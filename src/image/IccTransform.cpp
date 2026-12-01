#include "IccTransform.h"
#include "../http/NativeMemory.h"
#include "PrivateLcmsSymbols.h"
#include "lcms2_plugin.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>

namespace mapweaver
{
namespace detail
{
namespace
{
Status ColorError(const StatusCode code, const char* diagnostic)
{
    return Status::Error(code, OperationStage::Processing, diagnostic);
}

struct ColorWork;
struct alignas(16) ColorAllocation
{
    std::size_t numBytes;
    ColorWork* owner;
    ColorAllocation* previous;
    ColorAllocation* next;
};
struct ColorWork
{
    const WorkContext& context;
    bool libraryError = false;
    ColorAllocation* head = nullptr;
};
thread_local ColorWork* activeColorWork = nullptr;

class ColorScope final
{
  public:
    explicit ColorScope(ColorWork& work) noexcept
        : previous(activeColorWork)
    {
        activeColorWork = &work;
    }
    ~ColorScope()
    {
        // 这个同步转换没有跨上下文对象。先由 ColorHandles 关闭所有引擎句柄，再回收上游部分构造失败时
        // 遗落的原生块；调用者返回后不能继续占用账本。只处理本任务的记录，绝不遍历其他上下文。
        while (activeColorWork->head)
        {
            auto* const allocation = activeColorWork->head;
            activeColorWork->head = allocation->next;
            allocation->~ColorAllocation();
            FreeNativeBytes(allocation);
        }
        activeColorWork = previous;
    }
    ColorScope(const ColorScope&) = delete;
    ColorScope& operator=(const ColorScope&) = delete;

  private:
    ColorWork* previous;
};

// cmsCreateContext 的首块分配使用上游临时上下文，在句柄注册之前也由本线程的明确账本承担。
void* ColorMalloc(cmsContext, const cmsUInt32Number numBytes) noexcept
{
    if (!activeColorWork || activeColorWork->context.IsStopRequested())
    {
        return nullptr;
    }
#if SIZE_MAX <= UINT32_MAX
    if (static_cast<std::uint64_t>(numBytes) + sizeof(ColorAllocation) > std::numeric_limits<std::size_t>::max())
    {
        return nullptr;
    }
#endif
    void* const memory = AllocateNativeBytes(sizeof(ColorAllocation) + static_cast<std::size_t>(numBytes));
    if (!memory)
    {
        return nullptr;
    }
    auto* const allocation = new (memory) ColorAllocation{numBytes, activeColorWork, nullptr, activeColorWork->head};
    if (allocation->next)
    {
        allocation->next->previous = allocation;
    }
    activeColorWork->head = allocation;
    return allocation + 1;
}

void ColorFree(cmsContext, void* memory) noexcept
{
    if (memory)
    {
        auto* const allocation = static_cast<ColorAllocation*>(memory) - 1;
        if (allocation->previous)
        {
            allocation->previous->next = allocation->next;
        }
        else
        {
            allocation->owner->head = allocation->next;
        }
        if (allocation->next)
        {
            allocation->next->previous = allocation->previous;
        }
        allocation->~ColorAllocation();
        FreeNativeBytes(allocation);
    }
}

void* ColorRealloc(cmsContext context, void* memory, const cmsUInt32Number numBytes) noexcept
{
    if (!numBytes)
    {
        ColorFree(context, memory);
        return nullptr;
    }
    void* const replacement = ColorMalloc(context, numBytes);
    if (replacement && memory)
    {
        const auto previousBytes = (static_cast<ColorAllocation*>(memory) - 1)->numBytes;
        std::memcpy(replacement, memory, std::min(previousBytes, static_cast<std::size_t>(numBytes)));
        ColorFree(context, memory);
    }
    return replacement;
}

void* ColorZero(cmsContext context, const cmsUInt32Number numBytes) noexcept
{
    void* const memory = ColorMalloc(context, numBytes);
    if (memory)
    {
        std::memset(memory, 0, numBytes);
    }
    return memory;
}

void* ColorCalloc(cmsContext context, const cmsUInt32Number count, const cmsUInt32Number unit) noexcept
{
    if (unit && count > std::numeric_limits<cmsUInt32Number>::max() / unit)
    {
        return nullptr;
    }
    return ColorZero(context, count * unit);
}

void* ColorDup(cmsContext context, const void* original, const cmsUInt32Number numBytes) noexcept
{
    if (!original && numBytes)
    {
        return nullptr;
    }
    void* const memory = ColorMalloc(context, numBytes);
    if (memory && numBytes)
    {
        std::memcpy(memory, original, numBytes);
    }
    return memory;
}

void ColorLog(cmsContext, cmsUInt32Number, const char*) noexcept
{
    if (activeColorWork)
    {
        activeColorWork->libraryError = true;
    }
}

class ColorHandles final
{
  public:
    cmsContext context = nullptr;
    cmsHPROFILE input = nullptr;
    cmsHPROFILE output = nullptr;
    cmsToneCurve* linear = nullptr;
    cmsHTRANSFORM transform = nullptr;
    ~ColorHandles()
    {
        if (transform)
        {
            cmsDeleteTransform(transform);
        }
        if (output)
        {
            cmsCloseProfile(output);
        }
        if (linear)
        {
            cmsFreeToneCurve(linear);
        }
        if (input)
        {
            cmsCloseProfile(input);
        }
        if (context)
        {
            cmsDeleteContext(context);
        }
    }
};

std::uint32_t ReadBig32(const std::uint8_t* bytes) noexcept
{
    return (static_cast<std::uint32_t>(bytes[0]) << 24) | (static_cast<std::uint32_t>(bytes[1]) << 16) | (static_cast<std::uint32_t>(bytes[2]) << 8) | bytes[3];
}

Status CheckEnvelope(const std::uint8_t* bytes, const std::size_t size, const BudgetLimits& limits, const WorkContext& context)
{
    if (size > limits.numIccBytes)
    {
        return ColorError(StatusCode::ResourceExhausted, "嵌入 ICC 资料超过大小预算");
    }
    if (size < 132 || std::memcmp(bytes + 36, "acsp", 4))
    {
        return ColorError(StatusCode::InvalidImage, "嵌入 ICC 资料的头或标签表不完整");
    }
    const auto length = ReadBig32(bytes);
    const auto count = ReadBig32(bytes + 128);
    if (count > limits.numTraversalNodes)
    {
        return ColorError(StatusCode::ResourceExhausted, "ICC 标签表超过遍历预算");
    }
    if (length < 132 || length > size || count > (length - 132) / 12)
    {
        return ColorError(StatusCode::InvalidImage, "ICC 头声明的长度与实际配置不一致");
    }
    const std::size_t directoryEnd = 132 + static_cast<std::size_t>(count) * 12;
    for (std::size_t i = 0; i < count; i++)
    {
        if (context.IsStopRequested())
        {
            return context.GetStopStatus();
        }
        const auto entry = bytes + 132 + i * 12;
        const auto offset = ReadBig32(entry + 4);
        const auto tagBytes = ReadBig32(entry + 8);
        if (offset < directoryEnd || (offset & 3) != 0 || tagBytes < 8 || offset > length || tagBytes > length - offset)
        {
            return ColorError(StatusCode::InvalidImage, "ICC 标签位于所声明资料之外或未对齐");
        }
    }
    return Status::Ok();
}

Status CheckProfile(cmsHPROFILE profile, const bool gray)
{
    const auto major = cmsGetEncodedICCversion(profile) >> 24;
    const auto device = cmsGetDeviceClass(profile);
    const auto space = cmsGetColorSpace(profile);
    const auto pcs = cmsGetPCS(profile);
    if ((major != 2 && major != 4) || (device != cmsSigInputClass && device != cmsSigDisplayClass && device != cmsSigOutputClass && device != cmsSigColorSpaceClass) || (pcs != cmsSigXYZData && pcs != cmsSigLabData) || (space != cmsSigGrayData && space != cmsSigRgbData))
    {
        return ColorError(StatusCode::UnsupportedInput, "当前仅支持可解释的灰度或 RGB v2/v4 SDR ICC 设备配置");
    }
    if (space != (gray ? cmsSigGrayData : cmsSigRgbData))
    {
        return ColorError(StatusCode::InvalidImage, "ICC 设备颜色通道与编码图像不一致");
    }
    if (cmsIsTag(profile, cmsSigcicpTag))
    {
        const auto* const declaration = static_cast<const cmsVideoSignalType*>(cmsReadTag(profile, cmsSigcicpTag));
        if (!declaration)
        {
            return ColorError(StatusCode::InvalidImage, "ICC 的 cICP 声明无法解释");
        }
        const auto transfer = declaration->TransferCharacteristics;
        const bool knownSdr = transfer == 1 || (transfer >= 4 && transfer <= 8) || (transfer >= 11 && transfer <= 15);
        if (!knownSdr || declaration->MatrixCoefficients != 0 || declaration->VideoFullRangeFlag != 1)
        {
            return ColorError(StatusCode::UnsupportedInput, "ICC 的视频传递函数、矩阵或范围不适用于当前全范围 SDR 颜色配置");
        }
    }
    const bool relativeLut = cmsIsTag(profile, cmsSigAToB1Tag) || cmsIsTag(profile, cmsSigDToB1Tag);
    if (!relativeLut && (cmsIsTag(profile, cmsSigAToB0Tag) || !cmsIsMatrixShaper(profile)))
    {
        // 固定引擎对某些输入会回退到感知 LUT。不得把这种成功误称相对色度。
        return ColorError(StatusCode::UnsupportedInput, "该 ICC 未提供可执行的相对色度路径；不采用感知 LUT 替代");
    }
    return Status::Ok();
}

float ReadSample(const std::uint8_t* sample, const std::size_t numSampleBytes) noexcept
{
    if (numSampleBytes == 1)
    {
        return static_cast<float>(*sample) / 255.0f;
    }
    std::uint16_t value = 0;
    std::memcpy(&value, sample, sizeof(value));
    return static_cast<float>(value) / 65535.0f;
}
Result<std::shared_ptr<LinearImage>> ConvertColorInput(const std::uint8_t* profile, const std::size_t numProfileBytes, const DeclaredRgbSpace* declared, const IccPixelView& pixels, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    using Output = Result<std::shared_ptr<LinearImage>>;
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if ((!profile && !declared) || !pixels.data || !pixels.width || !pixels.height || (pixels.bitsPerSample != 8 && pixels.bitsPerSample != 16) || (declared && pixels.layout != IccSampleLayout::Rgba))
    {
        return Output::Failure(ColorError(StatusCode::InvalidArgument, "ICC 需要有界原始颜色样本和内存中的配置"));
    }
    if (pixels.width > limits.numImageSidePixels || pixels.height > limits.numImageSidePixels || static_cast<std::uint64_t>(pixels.width) * pixels.height > limits.numImagePixels)
    {
        return Output::Failure(ColorError(StatusCode::ResourceExhausted, "ICC 输入图像超过尺寸预算"));
    }
    const bool gray = pixels.layout == IccSampleLayout::Gray || pixels.layout == IccSampleLayout::GrayAlpha || pixels.layout == IccSampleLayout::ExpandedGrayRgba;
    const bool alpha = pixels.layout == IccSampleLayout::GrayAlpha || pixels.layout == IccSampleLayout::Rgba || pixels.layout == IccSampleLayout::ExpandedGrayRgba;
    if (!gray && pixels.layout != IccSampleLayout::Rgb && pixels.layout != IccSampleLayout::Rgba)
    {
        return Output::Failure(ColorError(StatusCode::InvalidArgument, "未知 ICC 源样本排布"));
    }
    const std::size_t colorChannels = gray ? 1 : 3;
    const std::size_t storedChannels = pixels.layout == IccSampleLayout::ExpandedGrayRgba ? 4 : colorChannels + (alpha ? 1 : 0);
    const std::size_t sampleBytes = pixels.bitsPerSample / 8;
    const auto pixelBytes = storedChannels * sampleBytes;
    const auto rowBytes = static_cast<std::uint64_t>(pixels.width) * pixelBytes;
    if (pixels.rowStride < rowBytes || pixels.numBytes < rowBytes || pixels.height - 1 > (pixels.numBytes - rowBytes) / pixels.rowStride)
    {
        return Output::Failure(ColorError(StatusCode::InvalidArgument, "ICC 原始通道或行跨度与像元尺寸不一致"));
    }
    if (!declared)
    {
        const auto envelope = CheckEnvelope(profile, numProfileBytes, limits, context);
        if (!envelope.IsSuccess())
        {
            return Output::Failure(envelope);
        }
    }
    try
    {
        constexpr std::size_t blockPixels = 256;
        const auto scratch = ledger.TryReserve(4096 + 2 * blockPixels * 3 * sizeof(float));
        if (!scratch.IsSuccess())
        {
            return Output::Failure(scratch.GetStatus());
        }
        const auto domain = std::make_shared<NativeMemoryDomain>(ledger);
        const NativeMemoryScope allocated(domain);
        ColorWork work{context, false};
        const ColorScope colorScope(work);
        cmsPluginMemHandler allocator{};
        allocator.base.Magic = cmsPluginMagicNumber;
        allocator.base.ExpectedVersion = LCMS_VERSION;
        allocator.base.Type = cmsPluginMemHandlerSig;
        allocator.MallocPtr = ColorMalloc;
        allocator.FreePtr = ColorFree;
        allocator.ReallocPtr = ColorRealloc;
        allocator.MallocZeroPtr = ColorZero;
        allocator.CallocPtr = ColorCalloc;
        allocator.DupPtr = ColorDup;
        ColorHandles handles;
        const auto failure = [&](const Status& fallback)
        {
            return Output::Failure(context.IsStopRequested() ? context.GetStopStatus() : domain->exhausted.load() ? ColorError(StatusCode::ResourceExhausted, "ICC 原生工作内存超过预算")
                                                                                                                  : fallback);
        };
        handles.context = cmsCreateContext(&allocator, &work);
        if (!handles.context)
        {
            return failure(ColorError(StatusCode::ResourceExhausted, "无法为色彩转换建立独立上下文"));
        }
        cmsSetLogErrorHandlerTHR(handles.context, ColorLog);
        if (!declared)
        {
            handles.input = cmsOpenProfileFromMemTHR(handles.context, profile, ReadBig32(profile));
            if (!handles.input || work.libraryError)
            {
                return failure(ColorError(StatusCode::InvalidImage, "嵌入 ICC 配置无法读取"));
            }
            const auto qualification = CheckProfile(handles.input, gray);
            if (!qualification.IsSuccess())
            {
                return failure(qualification);
            }
        }
        const cmsCIExyY white{0.3127, 0.3290, 1.0};
        const cmsCIExyYTRIPLE primaries{{0.6400, 0.3300, 1.0}, {0.3000, 0.6000, 1.0}, {0.1500, 0.0600, 1.0}};
        handles.linear = cmsBuildGamma(handles.context, 1.0);
        if (!handles.linear)
        {
            return failure(ColorError(StatusCode::ResourceExhausted, "无法创建线性目标曲线"));
        }
        cmsToneCurve* curves[] = {handles.linear, handles.linear, handles.linear};
        if (declared)
        {
            const auto& xy = declared->xy;
            const cmsCIExyY sourceWhite{xy[0], xy[1], 1.0};
            const cmsCIExyYTRIPLE sourcePrimaries{{xy[2], xy[3], 1.0}, {xy[4], xy[5], 1.0}, {xy[6], xy[7], 1.0}};
            handles.input = cmsCreateRGBProfileTHR(handles.context, &sourceWhite, &sourcePrimaries, curves);
            if (!handles.input || work.libraryError)
            {
                return failure(ColorError(StatusCode::UnsupportedInput, "无法按声明的原色和白点建立相对色度转换"));
            }
        }
        handles.output = cmsCreateRGBProfileTHR(handles.context, &white, &primaries, curves);
        if (!handles.output || work.libraryError)
        {
            return failure(ColorError(StatusCode::InternalError, "无法创建共同线性 sRGB 目标"));
        }
        handles.transform = cmsCreateTransformTHR(handles.context, handles.input, gray ? TYPE_GRAY_FLT : TYPE_RGB_FLT, handles.output, TYPE_RGB_FLT, INTENT_RELATIVE_COLORIMETRIC, cmsFLAGS_NOOPTIMIZE | cmsFLAGS_NOCACHE);
        if (!handles.transform || work.libraryError)
        {
            return failure(ColorError(StatusCode::UnsupportedInput, "不能为该 ICC 形成相对色度的浮点转换"));
        }
        if (context.IsStopRequested())
        {
            return Output::Failure(context.GetStopStatus());
        }
        const auto output = MakeLinearImage(pixels.width, pixels.height, ledger, limits);
        if (!output.IsSuccess())
        {
            return output;
        }
        auto& target = *output.GetValue();
        std::array<float, blockPixels * 3> inputSamples;
        std::array<float, blockPixels * 3> outputSamples;
        for (std::size_t row = 0; row < pixels.height; row++)
        {
            const auto* const sourceRow = pixels.data + row * pixels.rowStride;
            for (std::size_t column = 0; column < pixels.width;)
            {
                if (context.IsStopRequested())
                {
                    return Output::Failure(context.GetStopStatus());
                }
                const auto count = std::min(blockPixels, static_cast<std::size_t>(pixels.width) - column);
                const auto* const block = sourceRow + column * pixelBytes;
                for (std::size_t i = 0; i < count; i++)
                {
                    if (pixels.layout == IccSampleLayout::ExpandedGrayRgba && (std::memcmp(block + i * pixelBytes, block + i * pixelBytes + sampleBytes, sampleBytes) || std::memcmp(block + i * pixelBytes, block + i * pixelBytes + 2 * sampleBytes, sampleBytes)))
                    {
                        return Output::Failure(ColorError(StatusCode::InvalidImage, "声明为灰度扩展的样本不是等值 RGB；拒绝丢失颜色通道"));
                    }
                    for (std::size_t channel = 0; channel < colorChannels; channel++)
                    {
                        const auto code = ReadSample(block + i * pixelBytes + channel * sampleBytes, sampleBytes);
                        if (!declared || (!declared->useSrgbTransfer && declared->decodeExponent == 1.0))
                        {
                            inputSamples[i * colorChannels + channel] = code;
                        }
                        else
                        {
                            const double linear = declared->useSrgbTransfer ? (code <= 0.04045 ? code / 12.92 : std::pow((code + 0.055) / 1.055, 2.4)) : std::pow(code, declared->decodeExponent);
                            inputSamples[i * colorChannels + channel] = static_cast<float>(linear);
                        }
                    }
                }
                cmsDoTransform(handles.transform, inputSamples.data(), outputSamples.data(), static_cast<cmsUInt32Number>(count));
                if (work.libraryError || domain->exhausted.load())
                {
                    return failure(ColorError(StatusCode::InvalidImage, "ICC 浮点转换未能完成"));
                }
                for (std::size_t i = 0; i < count; i++)
                {
                    const auto opacity = alpha ? ReadSample(block + (i + 1) * pixelBytes - sampleBytes, sampleBytes) : 1.0f;
                    auto* const pixel = target->pixels.data() + ((row * pixels.width + column + i) * 4);
                    for (std::size_t channel = 0; channel < 3; channel++)
                    {
                        const auto linear = outputSamples[i * 3 + channel];
                        if (!std::isfinite(linear))
                        {
                            return failure(ColorError(StatusCode::InvalidImage, "ICC 转换产生了非有限颜色"));
                        }
                        pixel[channel] = opacity == 0 ? 0.0f : linear * opacity;
                    }
                    pixel[3] = opacity;
                }
                column += count;
            }
        }
        return context.IsStopRequested() ? Output::Failure(context.GetStopStatus()) : output;
    }
    catch (const std::bad_alloc&)
    {
        return Output::Failure(ColorError(StatusCode::ResourceExhausted, "ICC 输入处理工作内存不足"));
    }
}
} // namespace

Result<std::shared_ptr<LinearImage>> ConvertIccToLinear(const std::uint8_t* profile, const std::size_t numProfileBytes, const IccPixelView& pixels, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    return ConvertColorInput(profile, numProfileBytes, nullptr, pixels, ledger, context, limits);
}

Result<std::shared_ptr<LinearImage>> ConvertDeclaredRgbToLinear(const DeclaredRgbSpace& space, const IccPixelView& pixels, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    return ConvertColorInput(nullptr, 0, &space, pixels, ledger, context, limits);
}
} // namespace detail
} // namespace mapweaver
