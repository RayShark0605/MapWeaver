#include "budget/BudgetLedger.h"
#include "support/NewObserver.h"
#include <gdalwarper.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <thread>
#include <utility>

namespace
{
struct MappingObservation
{
    explicit MappingObservation(mapweaver::detail::BudgetLedger ledger)
        : ledger(std::move(ledger)), caller(std::this_thread::get_id())
    {
    }
    mapweaver::detail::BudgetLedger ledger;
    std::thread::id caller;
    std::uint64_t numCalls = 0;
    std::uint64_t numPoints = 0;
    std::uint64_t numForwardCalls = 0;
    std::uint64_t numInverseCalls = 0;
    std::uint64_t chargedAtTransform = 0;
    bool sameThread = true;
    bool directionCorrect = true;
};

int Transform(void* argument, int inverse, int numPoints, double*, double*, double*, int* succeeded)
{
    auto& observation = *static_cast<MappingObservation*>(argument);
    observation.numCalls++;
    observation.numPoints += static_cast<std::uint64_t>(numPoints);
    observation.chargedAtTransform = observation.ledger.GetUsedBytes();
    observation.sameThread = observation.sameThread && observation.caller == std::this_thread::get_id();
    observation.directionCorrect = observation.directionCorrect && (inverse == 0 || inverse == 1);
    if (inverse != 0)
    {
        observation.numInverseCalls++;
    }
    else
    {
        observation.numForwardCalls++;
    }
    for (int index = 0; index < numPoints; index++)
    {
        succeeded[index] = 1;
    }
    return 1;
}
} // namespace

int main()
{
    // 所有测试输入/候选由本观察程序拥有；零额度故意不接GDAL，用于证明默认核不会自动绑定账本。
    MappingObservation observation(mapweaver::detail::BudgetLedger(0));
    constexpr int numPixels = 6;
    const std::array<std::array<float, 4>, numPixels> rgba{{{{1, 0, 0, 1}}, {{0, 1, 0, 1}}, {{0, 0, 1, 1}}, {{0.25f, 0.5f, 0.75f, 1}}, {{0.75f, 0.5f, 0.25f, 1}}, {{0.125f, 0.25f, 0.5f, 1}}}};
    std::array<std::array<float, numPixels + WARP_EXTRA_ELTS>, 4> source{};
    std::array<std::array<float, numPixels>, 4> target{};
    std::array<GByte*, 4> sourceBands{};
    std::array<GByte*, 4> targetBands{};
    for (std::size_t band = 0; band < 4; band++)
    {
        sourceBands[band] = reinterpret_cast<GByte*>(source[band].data());
        targetBands[band] = reinterpret_cast<GByte*>(target[band].data());
        for (std::size_t pixel = 0; pixel < numPixels; pixel++)
        {
            source[band][pixel] = rgba[pixel][band];
        }
    }
    const auto original = source;
    GUInt32 validMask = 0x3b; // 第三个源像元独立无效，正常颜色/alpha不替代此标志。
    char xScale[] = "XSCALE=1";
    char yScale[] = "YSCALE=1";
    char numThreads[] = "NUM_THREADS=1";
    char* options[]{xScale, yScale, numThreads, nullptr};
    GDALWarpKernel kernel;
    kernel.papszWarpOptions = options;
    kernel.eResample = GRA_NearestNeighbour;
    kernel.eWorkingDataType = GDT_Float32;
    kernel.nBands = 4;
    kernel.nSrcXSize = 2;
    kernel.nSrcYSize = 3;
    kernel.nDstXSize = 2;
    kernel.nDstYSize = 3;
    kernel.papabySrcImage = sourceBands.data();
    kernel.papabyDstImage = targetBands.data();
    kernel.panUnifiedSrcValid = &validMask;
    kernel.pfnTransformer = Transform;
    kernel.pTransformerArg = &observation;
    kernel.psThreadData = nullptr;
    mapweaver_kernel_test::BeginCppAllocationObservation();
    const auto status = kernel.PerformWarp();
    const auto cppAllocations = mapweaver_kernel_test::EndCppAllocationObservation();
    bool pixelsCorrect = true;
    for (std::size_t pixel = 0; pixel < numPixels; pixel++)
    {
        for (std::size_t band = 0; band < 4; band++)
        {
            const float expected = pixel == 2 ? 0.0f : rgba[pixel][band];
            pixelsCorrect = pixelsCorrect && target[band][pixel] == expected;
        }
    }
    const bool sourcePreserved = std::memcmp(source.data(), original.data(), sizeof(source)) == 0;
    std::cout << "{\"nativeStatus\":" << static_cast<int>(status) << ",\"width\":2,\"height\":3,\"transformCalls\":" << observation.numCalls << ",\"transformedPoints\":" << observation.numPoints << ",\"forwardCalls\":" << observation.numForwardCalls << ",\"inverseCalls\":" << observation.numInverseCalls << ",\"cppAllocations\":" << cppAllocations.numAllocations << ",\"cppBytes\":" << cppAllocations.numBytes << ",\"ledgerLimit\":0,\"chargedAtTransform\":" << observation.chargedAtTransform << ",\"sameThread\":" << (observation.sameThread ? "true" : "false") << ",\"directionCorrect\":" << (observation.directionCorrect ? "true" : "false") << ",\"pixelsCorrect\":" << (pixelsCorrect ? "true" : "false") << ",\"sourcePreserved\":" << (sourcePreserved ? "true" : "false") << ",\"qualification\":\"LowLevelNotQualified\"}\n";
    if (status != CE_None || !pixelsCorrect || !sourcePreserved || !observation.sameThread || !observation.directionCorrect || observation.numPoints < numPixels || observation.numForwardCalls == 0 || observation.numInverseCalls == 0)
    {
        return 3;
    }
    // 像素刻画成功不代表Runtime计量准入；本程序正常调查结果仍为No-Go/2。
    return 2;
}
