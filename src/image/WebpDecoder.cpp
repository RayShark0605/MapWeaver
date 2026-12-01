#include "WebpDecoder.h"
#include "ExifRead.h"
#include "IccTransform.h"
#include "../http/NativeMemory.h"
#include "PrivateWebpSymbols.h"
#include "decode.h"
#include "demux.h"
#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <new>

namespace mapweaver
{
namespace detail
{
namespace
{
// 上游使用单线程解码；分配块本身依附公共 NativeMemoryScope 的原账本，不依赖释放时的 TLS。
thread_local const WorkContext* allocationContext = nullptr;

class WebpWorkScope final
{
public:
    explicit WebpWorkScope(const WorkContext& context) noexcept : previous(allocationContext)
    {
        allocationContext = &context;
    }
    ~WebpWorkScope()
    {
        allocationContext = previous;
    }
    WebpWorkScope(const WebpWorkScope&) = delete;
    WebpWorkScope& operator=(const WebpWorkScope&) = delete;

private:
    const WorkContext* previous;
};

Status WebpError(const StatusCode code, const char* message)
{
    return Status::Error(code, OperationStage::Processing, message);
}

std::uint32_t ReadLittle24(const std::uint8_t* bytes) noexcept
{
    return bytes[0] | (static_cast<std::uint32_t>(bytes[1]) << 8) | (static_cast<std::uint32_t>(bytes[2]) << 16);
}

std::uint32_t ReadLittle32(const std::uint8_t* bytes) noexcept
{
    return ReadLittle24(bytes) | (static_cast<std::uint32_t>(bytes[3]) << 24);
}

struct Chunk
{
    const std::uint8_t* header = nullptr;
    std::size_t size = 0; ///< 区块正文，不含四字节类型、长度及偶数对齐填充。
    std::size_t span = 0;
    bool Is(const char (&type)[5]) const noexcept
    {
        return std::memcmp(header, type, 4) == 0;
    }
};

// 只管 RIFF 长度、遍历预算和取消；位流及解复用均使用锁定的库。
Status NextChunk(const std::uint8_t* bytes, const std::size_t end, std::size_t& position, Chunk& chunk, std::uint32_t& visited, const BudgetLimits& limits, const WorkContext& context)
{
    if (context.IsStopRequested())
    {
        return context.GetStopStatus();
    }
    if (visited >= limits.numTraversalNodes)
    {
        return WebpError(StatusCode::ResourceExhausted, "WebP 容器块数量超过遍历预算");
    }
    if (position > end || end - position < 8)
    {
        return WebpError(StatusCode::InvalidImage, "WebP 容器块头不完整");
    }
    chunk.header = bytes + position;
    chunk.size = ReadLittle32(chunk.header + 4);
    const auto available = end - position - 8;
    const auto padding = chunk.size & 1;
    if (chunk.size > available || padding > available - chunk.size)
    {
        return WebpError(StatusCode::InvalidImage, "WebP 容器块超出声明长度");
    }
    chunk.span = 8 + chunk.size + padding;
    position += chunk.span;
    visited++;
    return Status::Ok();
}

struct ContainerInfo
{
    std::size_t riffSize = 0;
    std::uint32_t frames = 0;
    bool hasAnimationHeader = false;
    bool hasIcc = false;
    const std::uint8_t* iccBytes = nullptr;
    std::size_t numIccBytes = 0;
    bool hasExif = false;
    MapExifHints exif{};
};

Status CheckDeclaredFrame(const Chunk& frame, const std::uint32_t width, const std::uint32_t height, std::uint32_t& visited, const BudgetLimits& limits, const WorkContext& context)
{
    if (frame.size < 16)
    {
        return WebpError(StatusCode::InvalidImage, "WebP 动画帧头不完整");
    }
    const auto payload = frame.header + 8;
    const auto left = 2 * ReadLittle24(payload);
    const auto top = 2 * ReadLittle24(payload + 3);
    const auto frameWidth = 1 + ReadLittle24(payload + 6);
    const auto frameHeight = 1 + ReadLittle24(payload + 9);
    if (left >= width || top >= height || frameWidth > width - left || frameHeight > height - top)
    {
        return WebpError(StatusCode::InvalidImage, "WebP 动画图块超出画布");
    }
    // 上游解复用器用 VP8/VP8L 实际尺寸覆盖 ANMF 的声明；两者分歧会改变地图配准，不能略过。
    bool sawImage = false;
    std::size_t position = 16;
    while (position < frame.size)
    {
        Chunk child;
        const auto status = NextChunk(payload, frame.size, position, child, visited, limits, context);
        if (!status.IsSuccess())
        {
            return status;
        }
        if (child.Is("VP8 ") || child.Is("VP8L"))
        {
            WebPBitstreamFeatures features{};
            if (sawImage || WebPGetFeatures(child.header, child.span, &features) != VP8_STATUS_OK || features.width != static_cast<int>(frameWidth) || features.height != static_cast<int>(frameHeight))
            {
                return WebpError(StatusCode::InvalidImage, "WebP 动画帧的声明与图块头不一致");
            }
            sawImage = true;
        }
    }
    return sawImage ? Status::Ok() : WebpError(StatusCode::InvalidImage, "WebP 动画帧没有图像");
}

Status InspectContainer(const std::uint8_t* bytes, const std::size_t numBytes, const std::uint32_t width, const std::uint32_t height, const BudgetLimits& limits, const WorkContext& context, ContainerInfo& info)
{
    if (numBytes < 12 || std::memcmp(bytes, "RIFF", 4) || std::memcmp(bytes + 8, "WEBP", 4))
    {
        return WebpError(StatusCode::InvalidImage, "WebP 不是完整的 RIFF/WEBP 文件");
    }
    const auto declared = static_cast<std::uint64_t>(ReadLittle32(bytes + 4)) + 8;
    if (declared > numBytes || declared < 20)
    {
        return WebpError(StatusCode::InvalidImage, "WebP 的 RIFF 文件长度无效或正文被截断");
    }
    // RFC 9649：允许忽略一个完整 RIFF 文件末尾的多余字节；不把它们当帧、颜色声明或其他依据。
    info.riffSize = static_cast<std::size_t>(declared);
    std::size_t position = 12;
    std::uint32_t visited = 0;
    while (position < info.riffSize)
    {
        Chunk chunk;
        const auto status = NextChunk(bytes, info.riffSize, position, chunk, visited, limits, context);
        if (!status.IsSuccess())
        {
            return status;
        }
        if (chunk.Is("ANMF"))
        {
            const auto geometry = CheckDeclaredFrame(chunk, width, height, visited, limits, context);
            if (!geometry.IsSuccess())
            {
                return geometry;
            }
            info.frames++;
        }
        else if (chunk.Is("ANIM"))
        {
            if (info.hasAnimationHeader || chunk.size < 6)
            {
                return WebpError(StatusCode::InvalidImage, "WebP 动画头不完整或重复");
            }
            info.hasAnimationHeader = true;
        }
        else if (chunk.Is("ICCP") || chunk.Is("EXIF"))
        {
            const bool icc = chunk.Is("ICCP");
            bool& seen = icc ? info.hasIcc : info.hasExif;
            if (seen || !chunk.size)
            {
                return WebpError(StatusCode::InvalidImage, "WebP 必需解释的嵌入元数据为空或重复");
            }
            if (chunk.size > (icc ? limits.numIccBytes : limits.numMetadataBytes))
            {
                return WebpError(StatusCode::ResourceExhausted, "WebP 嵌入的颜色或 Exif 资料超过预算");
            }
            if (icc)
            {
                info.iccBytes = chunk.header + 8;
                info.numIccBytes = chunk.size;
            }
            else
            {
                const auto* bytesExif = chunk.header + 8;
                // WebP 常用原始 TIFF 头；也兼容写入了一个 JPEG 风格 Exif 标识的实际文件，不扫描任意偏移猜头。
                const std::size_t prefix = chunk.size >= 6 && std::memcmp(bytesExif, "Exif\0\0", 6) == 0 ? 6 : 0;
                const auto stopped = [](void* input) -> int
                {
                    return static_cast<const WorkContext*>(input)->IsStopRequested() ? 1 : 0;
                };
                const auto parsed = ReadMapWeaverExif(bytesExif + prefix, chunk.size - prefix, &info.exif, &visited, limits.numTraversalNodes, limits.numTraversalDepth, const_cast<WorkContext*>(&context), stopped);
                if (parsed != MapExifOk)
                {
                    if (parsed == MapExifStopped)
                    {
                        return context.GetStopStatus();
                    }
                    if (parsed == MapExifResourceLimit)
                    {
                        return WebpError(StatusCode::ResourceExhausted, "WebP Exif 目录或条目超过遍历预算");
                    }
                    if (parsed == MapExifUnsupportedColor)
                    {
                        return WebpError(StatusCode::UnsupportedInput, "WebP Exif 声明了当前不能解释的颜色空间");
                    }
                    return WebpError(StatusCode::InvalidImage, "WebP Exif 的目录、方向或色彩声明损坏或冲突");
                }
            }
            seen = true;
        }
    }
    return Status::Ok();
}

class FrameIterator final
{
public:
    WebPIterator frame{};
    ~FrameIterator()
    {
        WebPDemuxReleaseIterator(&frame);
    }
};

Status DecodeFirstImage(const WebPIterator& frame, RgbaImage& image, const NativeMemoryDomain& domain, const WorkContext& context)
{
    const auto offset = (static_cast<std::size_t>(frame.y_offset) * image.width + static_cast<std::size_t>(frame.x_offset)) * 4;
    const int stride = static_cast<int>(image.width * 4);
    auto* const destination = image.pixels.data() + offset;
    using Decoder = std::unique_ptr<WebPIDecoder, decltype(&WebPIDelete)>;
    const Decoder decoder(WebPINewRGB(MODE_RGBA, destination, image.pixels.size() - offset, stride), WebPIDelete);
    if (!decoder)
    {
        return context.IsStopRequested() ? context.GetStopStatus() : WebpError(StatusCode::ResourceExhausted, "WebP 增量解码器没有可用工作内存");
    }
    VP8StatusCode status = VP8_STATUS_SUSPENDED;
    std::size_t submitted = 0;
    while (submitted < frame.fragment.size && status == VP8_STATUS_SUSPENDED)
    {
        if (context.IsStopRequested())
        {
            return context.GetStopStatus();
        }
        // 传入同一块有界正文的递增长度，不把压缩正文重复复制到缓冲区。
        submitted += std::min<std::size_t>(32768, frame.fragment.size - submitted);
        status = WebPIUpdate(decoder.get(), frame.fragment.bytes, submitted);
    }
    if (context.IsStopRequested())
    {
        return context.GetStopStatus();
    }
    if (status == VP8_STATUS_OUT_OF_MEMORY || domain.exhausted.load())
    {
        return WebpError(StatusCode::ResourceExhausted, "WebP 原生解码工作内存超过预算");
    }
    int rows = 0, decodedWidth = 0, decodedHeight = 0, decodedStride = 0;
    if (status != VP8_STATUS_OK || WebPIDecGetRGB(decoder.get(), &rows, &decodedWidth, &decodedHeight, &decodedStride) != destination || rows != frame.height || decodedWidth != frame.width || decodedHeight != frame.height || decodedStride != stride)
    {
        return WebpError(status == VP8_STATUS_UNSUPPORTED_FEATURE ? StatusCode::UnsupportedInput : StatusCode::InvalidImage, "WebP 图块损坏、被截断或不能按完整尺寸解码");
    }
    return Status::Ok();
}
}

extern "C" void* MapWeaverWebpAllocate(const std::size_t numBytes, const int zeroFill) noexcept
{
    if (!allocationContext || allocationContext->IsStopRequested())
    {
        return nullptr;
    }
    void* const result = AllocateNativeBytes(numBytes);
    if (result && zeroFill)
    {
        std::memset(result, 0, numBytes);
    }
    return result;
}
extern "C" void MapWeaverWebpFree(void* memory) noexcept
{
    FreeNativeBytes(memory);
}

Result<std::shared_ptr<const RgbaImage>> DecodeWebp(const std::uint8_t* bytes, const std::size_t numBytes, const std::uint32_t expectedWidth, const std::uint32_t expectedHeight, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    using Output = Result<std::shared_ptr<const RgbaImage>>;
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if (!bytes || !numBytes || !expectedWidth || !expectedHeight)
    {
        return Output::Failure(WebpError(StatusCode::InvalidArgument, "WebP 需要非空正文和协议原图的尺寸"));
    }
    const auto numPixels = static_cast<std::uint64_t>(expectedWidth) * expectedHeight;
    if (numBytes > limits.numImageBodyBytes || expectedWidth > limits.numImageSidePixels || expectedHeight > limits.numImageSidePixels || expectedWidth > static_cast<std::uint32_t>(std::numeric_limits<int>::max() / 4) || numPixels > limits.numImagePixels || numPixels > (std::numeric_limits<std::size_t>::max() - 4096) / 4)
    {
        return Output::Failure(WebpError(StatusCode::ResourceExhausted, "WebP 正文、像元或行跨度超过预算"));
    }
    try
    {
        const auto overhead = ledger.TryReserve(4096);
        if (!overhead.IsSuccess())
        {
            return Output::Failure(overhead.GetStatus());
        }
        const auto domain = std::make_shared<NativeMemoryDomain>(ledger);
        const NativeMemoryScope memoryScope(domain);
        const WebpWorkScope workScope(context);
        ContainerInfo info;
        const auto envelope = InspectContainer(bytes, numBytes, expectedWidth, expectedHeight, limits, context, info);
        if (!envelope.IsSuccess())
        {
            return Output::Failure(context.IsStopRequested() ? context.GetStopStatus() : envelope);
        }
        const WebPData data{bytes, info.riffSize};
        using Demuxer = std::unique_ptr<WebPDemuxer, decltype(&WebPDemuxDelete)>;
        const Demuxer demuxer(WebPDemux(&data), WebPDemuxDelete);
        if (context.IsStopRequested())
        {
            return Output::Failure(context.GetStopStatus());
        }
        if (!demuxer)
        {
            return Output::Failure(domain->exhausted.load() ? WebpError(StatusCode::ResourceExhausted, "WebP 解复用工作内存超过预算") : WebpError(StatusCode::InvalidImage, "WebP 容器不完整或图块布局无效"));
        }
        const auto flags = WebPDemuxGetI(demuxer.get(), WEBP_FF_FORMAT_FLAGS);
        const bool animation = (flags & ANIMATION_FLAG) != 0;
        const auto frames = WebPDemuxGetI(demuxer.get(), WEBP_FF_FRAME_COUNT);
        if (WebPDemuxGetI(demuxer.get(), WEBP_FF_CANVAS_WIDTH) != expectedWidth || WebPDemuxGetI(demuxer.get(), WEBP_FF_CANVAS_HEIGHT) != expectedHeight || animation != info.hasAnimationHeader || (animation ? !frames || frames != info.frames : frames != 1 || info.frames) || info.hasIcc != ((flags & ICCP_FLAG) != 0) || info.hasExif != ((flags & EXIF_FLAG) != 0))
        {
            return Output::Failure(WebpError(StatusCode::InvalidImage, "WebP 画布、帧数或元数据声明与正文及协议网格不一致"));
        }
        if (info.exif.uncalibrated && !info.hasIcc)
        {
            return Output::Failure(WebpError(StatusCode::UnsupportedInput, "WebP Exif 声明颜色未校准，且没有可使用的嵌入 ICC"));
        }
        FrameIterator iterator;
        const auto& frame = iterator.frame;
        if (!WebPDemuxGetFrame(demuxer.get(), 1, &iterator.frame) || !frame.complete || !frame.fragment.bytes || !frame.fragment.size || frame.x_offset < 0 || frame.y_offset < 0 || frame.width <= 0 || frame.height <= 0 || static_cast<std::uint64_t>(frame.x_offset) + frame.width > expectedWidth || static_cast<std::uint64_t>(frame.y_offset) + frame.height > expectedHeight || (!animation && (static_cast<std::uint32_t>(frame.width) != expectedWidth || static_cast<std::uint32_t>(frame.height) != expectedHeight)))
        {
            return Output::Failure(WebpError(StatusCode::InvalidImage, "WebP 首展示图块完整性或配准无效"));
        }
        const auto lease = ledger.TryReserve(256 + numPixels * 4);
        if (!lease.IsSuccess())
        {
            return Output::Failure(lease.GetStatus());
        }
        const auto image = std::make_shared<RgbaImage>();
        image->lease = *lease.GetValue();
        image->width = expectedWidth;
        image->height = expectedHeight;
        image->assumedSrgb = !info.hasIcc && !info.exif.explicitSrgb;
        image->exifOrientation = info.exif.orientation;
        image->isStaticPreview = animation;
        image->pixels.resize(static_cast<std::size_t>(numPixels) * 4, 0);
        // 未被首图块覆盖的区段保持透明。对透明底，首图块直通 RGBA 即是源覆盖的显示结果；
        // 不引入 ANIM 的可选背景色，不按帧处置方式提前擦除，也不把局部图块扩成整图。
        const auto decoded = DecodeFirstImage(frame, *image, *domain, context);
        if (!decoded.IsSuccess() || context.IsStopRequested())
        {
            return Output::Failure(context.IsStopRequested() ? context.GetStopStatus() : decoded);
        }
        if (info.hasIcc)
        {
            // libwebp MODE_RGBA 的 RGB 是未预乘的设备样本；alpha 和首帧透明边界已在上面建立。
            const IccPixelView pixels{image->pixels.data(), image->pixels.size(), static_cast<std::size_t>(expectedWidth) * 4, expectedWidth, expectedHeight, IccSampleLayout::Rgba, 8};
            const auto converted = ConvertIccToLinear(info.iccBytes, info.numIccBytes, pixels, ledger, context, limits);
            if (!converted.IsSuccess())
            {
                return Output::Failure(converted.GetStatus());
            }
            image->linear = *converted.GetValue();
            image->usedIccProfile = true;
        }
        return Output::Success(std::move(image));
    }
    catch (const std::bad_alloc&)
    {
        return Output::Failure(WebpError(StatusCode::ResourceExhausted, "WebP 解码工作内存不足"));
    }
}
}
}
