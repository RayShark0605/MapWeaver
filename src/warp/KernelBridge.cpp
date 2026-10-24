#include "KernelBridge.h"
#include "KernelHooks.h"
#include <gdalwarper.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>

namespace mapweaver
{
namespace detail
{
namespace
{
struct ImageLayout
{
    std::size_t numPixels = 0;
    std::size_t rowBytes = 0;
    std::size_t requiredBytes = 0;
};

bool ValidateLayout(std::uint32_t width, std::uint32_t height, const void* buffer, std::size_t strideBytes, std::size_t capacityBytes, ImageLayout& layout)
{
    const auto maximum = std::numeric_limits<std::size_t>::max();
    if (width == 0 || height == 0 || width > static_cast<std::uint32_t>(std::numeric_limits<int>::max() / 2) || height > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) || buffer == nullptr || reinterpret_cast<std::uintptr_t>(buffer) % alignof(float) != 0)
    {
        return false;
    }
    if (width > maximum / (4 * sizeof(float)))
    {
        return false;
    }
    layout.rowBytes = static_cast<std::size_t>(width) * 4 * sizeof(float);
    if (strideBytes < layout.rowBytes || strideBytes % alignof(float) != 0 || height > maximum / width || height - 1 > (maximum - layout.rowBytes) / strideBytes)
    {
        return false;
    }
    layout.numPixels = static_cast<std::size_t>(width) * height;
    layout.requiredBytes = static_cast<std::size_t>(height - 1) * strideBytes + layout.rowBytes;
    // 核使用有符号GPtrDiff_t偏移；planar总字节及哨兵也必须可表示。
    return capacityBytes >= layout.requiredBytes && layout.numPixels <= (maximum / (4 * sizeof(float))) - WARP_EXTRA_ELTS;
}

bool Overlap(const void* first, std::size_t firstBytes, const void* second, std::size_t secondBytes)
{
    const auto firstAddress = reinterpret_cast<std::uintptr_t>(first);
    const auto secondAddress = reinterpret_cast<std::uintptr_t>(second);
    const auto maximum = std::numeric_limits<std::uintptr_t>::max();
    if (firstBytes > maximum - firstAddress || secondBytes > maximum - secondAddress)
    {
        return true;
    }
    return firstAddress < secondAddress + secondBytes && secondAddress < firstAddress + firstBytes;
}

class OwnedBlock
{
public:
    OwnedBlock(KernelInvocation& invocation, std::size_t numBytes) : memory(invocation.Allocate(numBytes, false))
    {
    }
    ~OwnedBlock()
    {
        MapWeaverKernelFree(memory);
    }
    void* Get() const noexcept
    {
        return memory;
    }
    void Reset() noexcept
    {
        MapWeaverKernelFree(memory);
        memory = nullptr;
    }
    OwnedBlock(const OwnedBlock&) = delete;
    OwnedBlock& operator=(const OwnedBlock&) = delete;
private:
    void* memory;
};

class AreaRetirement
{
public:
    explicit AreaRetirement(KernelInvocation& invocation) : invocation(invocation)
    {
    }
    ~AreaRetirement()
    {
        invocation.RetireArea();
    }
private:
    KernelInvocation& invocation;
};

int Transform(void* argument, int inverse, int numPoints, double* x, double* y, double* z, int* succeeded)
{
    return static_cast<KernelInvocation*>(argument)->Transform(inverse != 0 ? KernelTransformDirection::TargetToSource : KernelTransformDirection::SourceToTarget, numPoints, x, y, z, succeeded);
}

int Progress(double, const char*, void* argument)
{
    return static_cast<KernelInvocation*>(argument)->ShouldStop() ? 0 : 1;
}
} // namespace

KernelStatus MapWeaverRunKernel(const KernelRequest* request, const KernelCallbacks* callbacks, KernelObservation* observation) noexcept
{
    if (observation == nullptr)
    {
        return KernelStatus::InvalidArgument;
    }
    *observation = KernelObservation{};
    if (request == nullptr || callbacks == nullptr || callbacks->allocate == nullptr || callbacks->free == nullptr || callbacks->transform == nullptr || callbacks->checkStop == nullptr || MapWeaverKernelIsActive())
    {
        return KernelStatus::InvalidArgument;
    }
    if (request->sampling != KernelSampling::Nearest && request->sampling != KernelSampling::Bilinear && request->sampling != KernelSampling::TargetArea)
    {
        return KernelStatus::UnsupportedSampling;
    }
    const auto* const area = request->sampling == KernelSampling::TargetArea ? request->areaProvider : nullptr;
    if (request->sampling == KernelSampling::TargetArea && (area == nullptr || area->begin == nullptr || area->source == nullptr || area->add == nullptr || area->finish == nullptr || area->retire == nullptr))
    {
        return KernelStatus::UnsupportedSampling;
    }
    if (area != nullptr && (area->sourceWidth != request->sourceWidth || area->sourceHeight != request->sourceHeight))
    {
        return KernelStatus::InvalidArgument;
    }
    ImageLayout sourceLayout;
    ImageLayout targetLayout;
    if (!ValidateLayout(request->sourceWidth, request->sourceHeight, request->sourceRgba, request->sourceStrideBytes, request->sourceCapacityBytes, sourceLayout) || !ValidateLayout(request->targetWidth, request->targetHeight, request->targetRgba, request->targetStrideBytes, request->targetCapacityBytes, targetLayout))
    {
        return KernelStatus::InvalidArgument;
    }
    if (Overlap(request->sourceRgba, sourceLayout.requiredBytes, request->targetRgba, targetLayout.requiredBytes) || (request->sourceValidity != nullptr && (request->validityCapacityBytes < sourceLayout.numPixels || Overlap(request->sourceValidity, sourceLayout.numPixels, request->targetRgba, targetLayout.requiredBytes))))
    {
        return KernelStatus::InvalidArgument;
    }
    KernelInvocation invocation(*callbacks, *observation, area);
    AreaRetirement areaRetirement(invocation);
    try
    {
        const auto numSourceElements = sourceLayout.numPixels + WARP_EXTRA_ELTS;
        const auto numMaskWords = (numSourceElements + 31) / 32;
        OwnedBlock sourceBlock(invocation, 4 * sizeof(float) * numSourceElements);
        OwnedBlock targetBlock(invocation, 4 * sizeof(float) * targetLayout.numPixels);
        OwnedBlock validityBlock(invocation, numMaskWords * sizeof(GUInt32));
        OwnedBlock candidateBlock(invocation, 4 * sizeof(float) * targetLayout.numPixels);
        if (invocation.ShouldStop())
        {
            return invocation.GetStatus();
        }
        auto* const source = static_cast<float*>(sourceBlock.Get());
        auto* const target = static_cast<float*>(targetBlock.Get());
        auto* const validity = static_cast<GUInt32*>(validityBlock.Get());
        auto* const candidate = static_cast<float*>(candidateBlock.Get());
        std::memset(source, 0, 4 * sizeof(float) * numSourceElements);
        std::memset(target, 0, 4 * sizeof(float) * targetLayout.numPixels);
        std::memset(validity, 0, numMaskWords * sizeof(GUInt32));
        for (std::uint32_t row = 0; row < request->sourceHeight; row++)
        {
            const auto* const input = reinterpret_cast<const float*>(reinterpret_cast<const std::uint8_t*>(request->sourceRgba) + row * request->sourceStrideBytes);
            for (std::uint32_t column = 0; column < request->sourceWidth; column++)
            {
                if ((column & 63) == 0 && invocation.ShouldStop())
                {
                    return invocation.GetStatus();
                }
                const auto pixel = static_cast<std::size_t>(row) * request->sourceWidth + column;
                for (std::size_t band = 0; band < 4; band++)
                {
                    source[band * numSourceElements + pixel] = input[4 * column + band];
                }
                if (request->sourceValidity == nullptr || request->sourceValidity[pixel] != 0)
                {
                    validity[pixel / 32] |= static_cast<GUInt32>(1U << (pixel % 32));
                }
            }
        }
        std::array<GByte*, 4> sourceBands{};
        std::array<GByte*, 4> targetBands{};
        for (std::size_t band = 0; band < 4; band++)
        {
            sourceBands[band] = reinterpret_cast<GByte*>(source + band * numSourceElements);
            targetBands[band] = reinterpret_cast<GByte*>(target + band * targetLayout.numPixels);
        }
        // 面积接缝只接受显式权重，不用GDAL经验尺度采样代替后续区域证书/局部分类。
        char xScale[] = "XSCALE=1";
        char yScale[] = "YSCALE=1";
        char* options[]{xScale, yScale, nullptr};
        GDALWarpKernel kernel;
        kernel.papszWarpOptions = options;
        kernel.eResample = request->sampling == KernelSampling::Nearest ? GRA_NearestNeighbour : request->sampling == KernelSampling::Bilinear ? GRA_Bilinear : GRA_Average;
        kernel.eWorkingDataType = GDT_Float32;
        kernel.nBands = 4;
        kernel.nSrcXSize = static_cast<int>(request->sourceWidth);
        kernel.nSrcYSize = static_cast<int>(request->sourceHeight);
        kernel.nDstXSize = static_cast<int>(request->targetWidth);
        kernel.nDstYSize = static_cast<int>(request->targetHeight);
        kernel.papabySrcImage = sourceBands.data();
        kernel.papabyDstImage = targetBands.data();
        kernel.panUnifiedSrcValid = validity;
        kernel.pfnTransformer = Transform;
        kernel.pTransformerArg = &invocation;
        kernel.pfnProgress = Progress;
        kernel.pProgress = &invocation;
        kernel.psThreadData = nullptr;
        if (invocation.ShouldStop())
        {
            return invocation.GetStatus();
        }
        const auto nativeStatus = kernel.PerformWarp();
        if (nativeStatus != CE_None)
        {
            invocation.Fail(KernelStatus::NativeFailure);
        }
        if (invocation.ShouldStop())
        {
            return invocation.GetStatus();
        }
        for (std::size_t pixel = 0; pixel < targetLayout.numPixels; pixel++)
        {
            if ((pixel & 63) == 0 && invocation.ShouldStop())
            {
                return invocation.GetStatus();
            }
            for (std::size_t band = 0; band < 4; band++)
            {
                candidate[4 * pixel + band] = target[band * targetLayout.numPixels + pixel];
            }
        }
        sourceBlock.Reset();
        targetBlock.Reset();
        validityBlock.Reset();
        if (invocation.ShouldStop() || observation->numNativeAllocations != observation->numNativeFrees)
        {
            invocation.Fail(KernelStatus::NativeFailure);
            return invocation.GetStatus();
        }
        // 成功线性化点在此；之后不倒退失败，外层正式帧仍必须独立检查StopRecord/deadline。
        for (std::uint32_t row = 0; row < request->targetHeight; row++)
        {
            auto* const output = reinterpret_cast<std::uint8_t*>(request->targetRgba) + row * request->targetStrideBytes;
            std::memcpy(output, candidate + static_cast<std::size_t>(row) * request->targetWidth * 4, targetLayout.rowBytes);
        }
        return KernelStatus::Ok;
    }
    catch (...)
    {
        invocation.Fail(KernelStatus::NativeFailure);
        return invocation.GetStatus();
    }
}
} // namespace detail
} // namespace mapweaver
