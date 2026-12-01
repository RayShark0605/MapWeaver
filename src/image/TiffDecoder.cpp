#include "TiffDecoder.h"
#include "IccTransform.h"
#include "../http/NativeMemory.h"
#include "Leaf.h"
#include "ResourceContext.h"
#include <algorithm>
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
using Output = Result<std::shared_ptr<const RgbaImage>>;
Status ImageError(const StatusCode code, const char* diagnostic)
{
    return Status::Error(code, OperationStage::Processing, diagnostic);
}
struct RetainedTiffInfo
{
    AllocationLease lease;
    TiffSourceMetadata info;
};
unsigned ReadSample(const std::uint8_t* raw, const std::size_t index, const int sampleBytes)
{
    if (sampleBytes == 1)
    {
        return raw[index];
    }
    std::uint16_t value = 0;
    std::memcpy(&value, raw + index * 2, sizeof(value));
    return value;
}
unsigned PaletteWord(const std::uint8_t* colorTable, const std::size_t index, const bool bigEndian)
{
    const auto entry = colorTable + index * 2;
    return bigEndian ? (static_cast<unsigned>(entry[0]) << 8) | entry[1] : (static_cast<unsigned>(entry[1]) << 8) | entry[0];
}
double LinearSrgb(const double encoded)
{
    return encoded <= 0.04045 ? encoded / 12.92 : std::pow((encoded + 0.055) / 1.055, 2.4);
}
Status Colorize(RgbaImage& output, const MapWeaverGtiffEvidence& source, const std::uint8_t* raw, const std::uint8_t* encoded, const std::size_t size, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    const auto photo = source.photometric;
    const bool gray = photo == 0 || photo == 1;
    const bool palette = photo == 3;
    const bool rgb = photo == 2 || photo == 6;
    const int colors = gray || palette ? 1 : 3;
    const bool hasAlpha = source.bands == colors + 1;
    const bool associated = hasAlpha && source.extraSamples[0] == 1;
    const auto bits = source.bitsPerSample[0];
    if ((!gray && !palette && !rgb) || (source.sampleBytes != 1 && source.sampleBytes != 2) || (!hasAlpha && source.bands != colors) ||
        (bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16) || (hasAlpha && source.extraSamples[0] != 1 && source.extraSamples[0] != 2) ||
        (rgb && (source.colorRoles[0] != 3 || source.colorRoles[1] != 4 || source.colorRoles[2] != 5)) || (palette && hasAlpha))
    {
        return ImageError(StatusCode::UnsupportedInput, "TIFF 色彩角色、位深或额外带没有可解释的已渲染组合");
    }
    const unsigned maximum = (1u << bits) - 1;
    const std::size_t entries = static_cast<std::size_t>(maximum) + 1;
    if (source.iccOffset > size || source.iccBytes > size - source.iccOffset || source.palette16Offset > size || source.palette16Bytes > size - source.palette16Offset ||
        (palette && (bits > 8 || source.palette16Bytes != entries * 6)))
    {
        return ImageError(StatusCode::InvalidImage, "TIFF 的调色板或 ICC 范围不能完整解释");
    }
    const auto colorTable = encoded + source.palette16Offset;
    bool fullPalette8 = true;
    if (palette)
    {
        for (std::size_t index = 0; index < 3 * entries; index++)
        {
            if (PaletteWord(colorTable, index, source.bigEndian != 0) % 257 != 0)
            {
                fullPalette8 = false;
                break;
            }
        }
    }
    const auto pixelCount = static_cast<std::size_t>(output.width) * output.height;
    const bool exact8 = !source.iccBytes && !associated && bits <= 8 && fullPalette8;
    std::shared_ptr<LinearImage> linear;
    std::vector<std::uint16_t> deviceSamples;
    AllocationLease deviceLease;
    if (source.iccBytes)
    {
        const auto reserved = ledger.TryReserve(1024 + static_cast<std::uint64_t>(pixelCount) * (gray ? 2 : 4) * sizeof(std::uint16_t));
        if (!reserved.IsSuccess())
        {
            return reserved.GetStatus();
        }
        deviceLease = *reserved.GetValue();
        deviceSamples.resize(pixelCount * (gray ? 2 : 4));
    }
    else if (!exact8)
    {
        const auto created = MakeLinearImage(output.width, output.height, ledger, limits);
        if (!created.IsSuccess())
        {
            return created.GetStatus();
        }
        linear = *created.GetValue();
    }
    else
    {
        const auto reserved = ledger.TryReserve(4 * static_cast<std::uint64_t>(pixelCount));
        if (!reserved.IsSuccess())
        {
            return reserved.GetStatus();
        }
        output.additionalPlaneLease = *reserved.GetValue();
        output.pixels.resize(pixelCount * 4);
    }
    for (std::size_t index = 0; index < pixelCount; index++)
    {
        if (!(index & 1023) && context.IsStopRequested())
        {
            return context.GetStopStatus();
        }
        const auto start = index * static_cast<unsigned>(source.bands);
        const auto alphaSample = hasAlpha ? ReadSample(raw, start + colors, source.sampleBytes) : maximum;
        if (alphaSample > maximum)
        {
            return ImageError(StatusCode::InvalidImage, "TIFF alpha 样本超出声明位深");
        }
        const double alpha = static_cast<double>(alphaSample) / maximum;
        const unsigned first = ReadSample(raw, start, source.sampleBytes);
        if (first > maximum)
        {
            return ImageError(StatusCode::InvalidImage, "TIFF 首通道样本超出声明位深");
        }
        std::array<double, 3> straight{};
        for (unsigned channel = 0; channel < 3; channel++)
        {
            if (palette)
            {
                straight[channel] = PaletteWord(colorTable, channel * entries + first, source.bigEndian != 0) / 65535.0;
                continue;
            }
            const auto sample = gray ? first : ReadSample(raw, start + channel, source.sampleBytes);
            if (sample > maximum)
            {
                return ImageError(StatusCode::InvalidImage, "TIFF 颜色样本超出声明位深");
            }
            const double value = static_cast<double>(sample) / maximum;
            const double normalized = associated ? (alphaSample ? static_cast<double>(sample) / alphaSample : 0.0) : value;
            if (associated && sample > alphaSample)
            {
                return ImageError(StatusCode::InvalidImage, "TIFF 已关联的颜色样本超出其 alpha 范围");
            }
            straight[channel] = photo == 0 ? 1.0 - normalized : normalized;
        }
        if (source.iccBytes)
        {
            const auto offset = index * (gray ? 2 : 4);
            for (unsigned channel = 0; channel < (gray ? 1u : 3u); channel++)
            {
                deviceSamples[offset + channel] = static_cast<std::uint16_t>(std::floor(straight[channel] * 65535.0 + 0.5));
            }
            deviceSamples[offset + (gray ? 1 : 3)] = static_cast<std::uint16_t>(std::floor(alpha * 65535.0 + 0.5));
        }
        else if (linear)
        {
            for (unsigned channel = 0; channel < 3; channel++)
            {
                linear->pixels[index * 4 + channel] = static_cast<float>(LinearSrgb(straight[channel]) * alpha);
            }
            linear->pixels[index * 4 + 3] = static_cast<float>(alpha);
        }
        else
        {
            for (unsigned channel = 0; channel < 3; channel++)
            {
                output.pixels[index * 4 + channel] = static_cast<std::uint8_t>(std::floor(straight[channel] * 255.0 + 0.5));
            }
            output.pixels[index * 4 + 3] = static_cast<std::uint8_t>(std::floor(alpha * 255.0 + 0.5));
        }
    }
    if (source.iccBytes)
    {
        IccPixelView view;
        view.data = reinterpret_cast<const std::uint8_t*>(deviceSamples.data());
        view.numBytes = deviceSamples.size() * sizeof(std::uint16_t);
        view.rowStride = static_cast<std::size_t>(output.width) * (gray ? 2u : 4u) * sizeof(std::uint16_t);
        view.width = output.width;
        view.height = output.height;
        view.bitsPerSample = 16;
        view.layout = gray ? IccSampleLayout::GrayAlpha : IccSampleLayout::Rgba;
        const auto converted = ConvertIccToLinear(encoded + source.iccOffset, source.iccBytes, view, ledger, context, limits);
        if (!converted.IsSuccess())
        {
            return converted.GetStatus();
        }
        linear = *converted.GetValue();
        output.usedIccProfile = true;
    }
    output.linear = std::move(linear);
    output.assumedSrgb = !output.usedIccProfile;
    return Status::Ok();
}
} // namespace
Result<std::shared_ptr<const RgbaImage>> DecodeTiff(const std::uint8_t* bytes, const std::size_t size, const PixelGrid& grid, const CrsSnapshot& operationCrs, const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if (!bytes || size < 8 || !grid.numColumns || !grid.numRows)
    {
        return Output::Failure(ImageError(StatusCode::InvalidImage, "TIFF 缺少完整正文或原图格网"));
    }
    const auto count = static_cast<std::uint64_t>(grid.numColumns) * grid.numRows;
    if (size > limits.numImageBodyBytes || grid.numColumns > limits.numImageSidePixels || grid.numRows > limits.numImageSidePixels ||
        count > limits.numImagePixels || count > std::numeric_limits<std::size_t>::max() / 32 || grid.numColumns > std::numeric_limits<int>::max() || grid.numRows > std::numeric_limits<int>::max())
    {
        return Output::Failure(ImageError(StatusCode::ResourceExhausted, "TIFF 正文或服务实际尺寸超过任务预算"));
    }
    if (!resources)
    {
        return Output::Failure(ImageError(StatusCode::MissingResource, "TIFF 地理解释需要本 Runtime 的固定资源"));
    }
    try
    {
        const auto wktLimit = static_cast<std::size_t>(std::min<std::uint64_t>(limits.numMetadataBytes, 65536));
        MapWeaverGtiffRequest requested{};
        requested.expectedWidth = static_cast<int>(grid.numColumns);
        requested.expectedHeight = static_cast<int>(grid.numRows);
        requested.maxImageSide = limits.numImageSidePixels;
        requested.maxInputBytes = size;
        requested.maxBlocks = limits.numPlanUnits;
        requested.context = const_cast<WorkContext*>(&context);
        requested.ShouldStop = [](void* pointer, std::uint64_t)
        { return static_cast<WorkContext*>(pointer)->IsStopRequested() ? 1 : 0; };
        requested.maxDirectoryValueBytes = static_cast<std::size_t>(std::min<std::uint64_t>(limits.numMetadataBytes, std::numeric_limits<std::size_t>::max()));
        requested.maxDirectories = limits.numTraversalNodes;
        requested.maxWktBytes = wktLimit;
        requested.maxIccBytes = static_cast<std::size_t>(std::min<std::uint64_t>(limits.numIccBytes, std::numeric_limits<std::size_t>::max()));
        MapWeaverGtiffPlan plan{};
        const auto inspected = MapWeaverGtiffPlanRead(&requested, bytes, size, &plan);
        if (context.IsStopRequested())
        {
            return Output::Failure(context.GetStopStatus());
        }
        if (inspected != MapWeaverGtiffOk)
        {
            const auto code = inspected == MapWeaverGtiffExceeded ? StatusCode::ResourceExhausted : inspected == MapWeaverGtiffUnsupported ? StatusCode::UnsupportedInput
                                                                                                                                           : StatusCode::InvalidImage;
            return Output::Failure(ImageError(code, "TIFF 目录、其中的引用或主要样本配置不满足本次读取条件"));
        }
        if (!plan.rawSampleBytes || plan.rawSampleBytes > count * 8 || plan.maskBytes > count || plan.hostPlaneUpperBound > limits.numTotalBytes || plan.datasetBlockAllowance > limits.numTotalBytes || plan.largestPrimaryStrile > size)
        {
            return Output::Failure(ImageError(StatusCode::ResourceExhausted, "TIFF 物理块或主样本超过任务可准入的内存"));
        }
        const auto blockLimit = std::min(limits.numTotalBytes, plan.datasetBlockAllowance);
        const auto handleLimit = std::min<std::uint64_t>(limits.numTotalBytes, 1024 * 1024 + std::max<std::uint64_t>(size, plan.rawSampleBytes));
        // 源数据与物理块均受前述上限；任何异常的大配额先安全拒绝，不做乘法溢出。
        if (plan.hostPlaneUpperBound > (std::numeric_limits<std::uint64_t>::max() - 262144) / 16 || plan.largestPrimaryStrile > (std::numeric_limits<std::uint64_t>::max() - 262144) / 4)
        {
            return Output::Failure(ImageError(StatusCode::ResourceExhausted, "TIFF 单块工作量超出可计量范围"));
        }
        const auto jpegLimit = plan.mayNeedJpeg ? std::min<std::uint64_t>(limits.numTotalBytes, 262144 + 8 * plan.hostPlaneUpperBound + 2 * plan.largestPrimaryStrile) : 0;
        requested.maxFullSampleBytes = static_cast<std::size_t>(plan.rawSampleBytes);
        requested.maxBlockSampleBytes = static_cast<std::size_t>(blockLimit);
        requested.maxTiffHeapBytes = handleLimit;
        requested.maxJpegHeapBytes = jpegLimit;
        // 主体原带和 mask、地理资料、数据集块与 TIFF/IJG 各自有独立上限。
        // GDALReadBlock 使用的单带临时平面另由下面的实际分配回调记入同一任务，不重复预留。
        std::uint64_t total = 0;
        const std::array<std::uint64_t, 7> parts{{64ULL * 1024 * 1024, plan.rawSampleBytes, wktLimit + 1, plan.metadataAllowance, blockLimit, handleLimit, jpegLimit}};
        for (const auto amount : parts)
        {
            if (amount > limits.numTotalBytes - total)
            {
                return Output::Failure(ImageError(StatusCode::ResourceExhausted, "TIFF 当前块、元数据与内存投影上下文无法同时纳入预算"));
            }
            total += amount;
        }
        const auto scratch = ledger.TryReserve(total);
        if (!scratch.IsSuccess())
        {
            return Output::Failure(scratch.GetStatus());
        }
        const auto imageLease = ledger.TryReserve(1024 + plan.maskBytes);
        if (!imageLease.IsSuccess())
        {
            return Output::Failure(imageLease.GetStatus());
        }
        const auto domain = std::make_shared<NativeMemoryDomain>(ledger);
        const NativeMemoryScope memoryScope(domain);
        requested.AcquireScratch = [](void* pointer, std::size_t numBytes) -> void*
        { return static_cast<WorkContext*>(pointer)->IsStopRequested() ? nullptr : AllocateNativeBytes(numBytes); };
        requested.ReleaseScratch = [](void*, void* memory)
        { FreeNativeBytes(memory); };
        GtiffResourceContext projection(resources);
        if (!projection.Get())
        {
            return Output::Failure(ImageError(StatusCode::MissingResource, "不能创建 TIFF 的受控内存投影上下文"));
        }
        std::vector<std::uint8_t> raw(static_cast<std::size_t>(plan.rawSampleBytes)), mask(static_cast<std::size_t>(plan.maskBytes));
        std::vector<char> wkt(wktLimit + 1);
        requested.independentMask = mask.data();
        requested.maskCapacity = mask.size();
        requested.approvedProjContext = projection.Get();
        MapWeaverGtiffEvidence evidence{};
        const auto outcome = MapWeaverGtiffCandidateRead(&requested, bytes, size, &evidence, raw.data(), raw.size(), wkt.data(), wkt.size());
        if (context.IsStopRequested())
        {
            return Output::Failure(context.GetStopStatus());
        }
        if (outcome != MapWeaverGtiffOk)
        {
            const auto code = domain->exhausted.load() || outcome == MapWeaverGtiffExceeded ? StatusCode::ResourceExhausted : outcome == MapWeaverGtiffUnsupported             ? StatusCode::UnsupportedInput
                                                                                                                          : outcome == MapWeaverGtiffStopped                   ? StatusCode::Canceled
                                                                                                                          : outcome == MapWeaverGtiffMissingProjectionResource ? StatusCode::MissingResource
                                                                                                                                                                               : StatusCode::InvalidImage;
            return Output::Failure(ImageError(code, "不能在本次内存、元数据及已渲染图像约束内读取完整 TIFF 主图"));
        }
        TiffEmbeddedRegistration embedded;
        embedded.hasDeclaration = evidence.hasGeoDeclaration != 0;
        embedded.hasUnknownGeoRegistration = evidence.hasUnknownGeoRegistration != 0;
        embedded.hasTransform = evidence.hasTransform != 0;
        embedded.grid = grid;
        std::copy_n(evidence.transform, 6, embedded.grid.transform.begin());
        embedded.wkt.assign(wkt.data(), evidence.wktBytes);
        std::copy_n(evidence.dataAxisToCrsAxis, 2, embedded.dataAxisToCrsAxis.begin());
        const auto match = CheckTiffRegistration(embedded, grid, operationCrs, resources, ledger, context, limits);
        if (!match.IsSuccess())
        {
            return Output::Failure(match.GetStatus());
        }
        auto result = std::make_shared<RgbaImage>();
        result->lease = *imageLease.GetValue();
        result->width = grid.numColumns;
        result->height = grid.numRows;
        const auto converted = Colorize(*result, evidence, raw.data(), bytes, size, ledger, context, limits);
        if (!converted.IsSuccess())
        {
            return Output::Failure(converted);
        }
        if (evidence.hasIndependentMask)
        {
            result->validity = std::move(mask);
        }
        result->isStaticPreview = evidence.primaryIsPreview != 0;
        const auto reserveMetadata = ledger.TryReserve(sizeof(RetainedTiffInfo) + 256);
        if (!reserveMetadata.IsSuccess())
        {
            return Output::Failure(reserveMetadata.GetStatus());
        }
        const auto holder = std::make_shared<RetainedTiffInfo>();
        holder->lease = *reserveMetadata.GetValue();
        auto& info = holder->info;
        info.hasEmbeddedRegistration = match.GetValue()->kind == TiffRegistrationKind::Matched;
        info.maximumRegistrationOffsetPixels = match.GetValue()->maximumSourcePixelError;
        info.rasterPixelIsPoint = evidence.point != 0;
        info.bitsPerSample = static_cast<std::uint32_t>(evidence.bitsPerSample[0]);
        info.numBands = static_cast<std::uint32_t>(evidence.bands);
        info.associatedAlpha = evidence.numExtraSamples && evidence.extraSamples[0] == 1;
        info.hasIndependentMask = evidence.hasIndependentMask != 0;
        for (int band = 0; band < evidence.bands; band++)
        {
            info.hasNoData[band] = evidence.hasNoData[band] != 0;
            info.noData[band] = evidence.noData[band];
        }
        result->tiff = std::shared_ptr<const TiffSourceMetadata>(holder, &info);
        return Output::Success(std::move(result));
    }
    catch (const std::bad_alloc&)
    {
        return Output::Failure(ImageError(StatusCode::ResourceExhausted, "TIFF 处理无法取得所需内存"));
    }
}
} // namespace detail
} // namespace mapweaver
