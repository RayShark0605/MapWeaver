#include "ProbeRead.h"
#include "ResourceContext.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <new>
#include <string>
#include <thread>
#include <vector>

namespace
{
using Bytes = std::vector<std::uint8_t>;
Bytes ReadCase(const std::string& folder, const char* name)
{
    std::ifstream input(folder + "/" + name, std::ios::binary | std::ios::ate);
    if (!input || input.tellg() <= 0 || input.tellg() > 4 * 1024 * 1024)
    {
        return {};
    }
    input.seekg(0);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
MapWeaverGtiffRequest Limits(void* context)
{
    return {0,
            0,
            1024,
            4u << 20,
            1u << 20,
            1u << 20,
            8191,
            4096,
            nullptr,
            nullptr,
            1u << 20,
            32,
            8u << 20,
            context,
            32u << 10,
            nullptr,
            0,
            8u << 20,
            MapWeaverGtiffProbeScratch,
            MapWeaverGtiffProbeRelease};
}
struct ScratchTrace
{
    std::uint64_t initialCache = MapWeaverGtiffProbeCacheUsed(), cacheGrowth = 0;
    std::size_t bytes = 0;
    unsigned acquired = 0, released = 0;
    bool refuse = false;
};
void* TrackScratch(void* context, std::size_t bytes)
{
    auto& trace = *static_cast<ScratchTrace*>(context);
    trace.bytes = bytes;
    trace.acquired++;
    return trace.refuse ? nullptr : MapWeaverGtiffProbeScratch(nullptr, bytes);
}
void UntrackScratch(void* context, void* memory)
{
    static_cast<ScratchTrace*>(context)->released++;
    MapWeaverGtiffProbeRelease(nullptr, memory);
}
int ObserveCache(void* context, std::uint64_t)
{
    auto& trace = *static_cast<ScratchTrace*>(context);
    const auto observed = MapWeaverGtiffProbeCacheUsed();
    if (observed > trace.initialCache)
    {
        trace.cacheGrowth = std::max(trace.cacheGrowth, observed - trace.initialCache);
    }
    return 0;
}
struct Run
{
    MapWeaverGtiffEvidence evidence{};
    Bytes pixels = Bytes(8192, 0xB7);
    std::array<char, 8192> wkt{};
    MapWeaverGtiffResult status = MapWeaverGtiffInvalidImage;
    Run(const Bytes& input, const MapWeaverGtiffRequest& limits)
    {
        status = MapWeaverGtiffCandidateRead(&limits, input.data(), input.size(), &evidence, pixels.data(), pixels.size(), wkt.data(), wkt.size());
    }
};
}

bool CheckGtiffCandidate(const std::string& folder, const std::shared_ptr<const mapweaver::detail::ResourceBundle>& bundle, void* currentContext)
{
    const auto limits = [&] { return Limits(currentContext); };
    unsigned passed = 0, total = 0;
    const auto check = [&](const char* field, const bool condition)
    {
        total++;
        passed += condition ? 1u : 0u;
        std::cout << field << "=" << condition << std::endl;
    };
    const auto tile = ReadCase(folder, "tile-rgb-deflate.tif");
    const auto area = ReadCase(folder, "strip-rgba-area.tif");
    const auto plain = Run(tile, limits());
    const auto reference = Run(area, limits());
    check("missing-projection-scope-does-not-use-machine-database", Run(area, Limits(nullptr)).status == MapWeaverGtiffMissingProjectionResource);
    check("plain-stays-without-internal-registration",
          plain.status == MapWeaverGtiffOk && !plain.evidence.hasGeoDeclaration && !plain.evidence.hasUnknownGeoRegistration && !plain.evidence.wktBytes && plain.evidence.completedBlocks == 4);
    check("full-geokeys-wkt-and-signed-axis-mapping", reference.status == MapWeaverGtiffOk && reference.evidence.hasGeoDeclaration && !reference.evidence.hasUnknownGeoRegistration &&
                                                          reference.evidence.dataAxisToCrsAxis[0] == 2 && reference.evidence.dataAxisToCrsAxis[1] == 1 && reference.evidence.wktBytes > 64 &&
                                                          std::string(reference.wkt.data()).find("GEOGCRS[") == 0);
    check("native-tiff-accounting-observed", plain.evidence.maxObservedTiffHandleBytes > 0 && reference.evidence.maxObservedTiffHandleBytes > 0 && !plain.evidence.tiffBudgetRefused);
    ScratchTrace trace;
    auto traced = limits();
    traced.context = &trace;
    traced.AcquireScratch = TrackScratch;
    traced.ReleaseScratch = UntrackScratch;
    traced.ShouldStop = ObserveCache;
    const auto uncached = Run(tile, traced);
    check("one-host-owned-plane-no-global-GDAL-cache", uncached.status == MapWeaverGtiffOk && !uncached.evidence.nativeAccountingError && trace.acquired == 1 && trace.released == 1 &&
                                                           trace.bytes == 16 * 16 && uncached.evidence.scratchBytes == trace.bytes && !trace.cacheGrowth && !uncached.evidence.jpegAllocations);
    trace.refuse = true;
    const auto deniedPlane = Run(tile, traced);
    check("refused-scratch-no-pixel-and-no-release-of-null",
          deniedPlane.status == MapWeaverGtiffExceeded && !deniedPlane.evidence.completedBlocks && deniedPlane.pixels[0] == 0xB7 && trace.acquired == 2 && trace.released == 1);
    trace.refuse = false;
    auto nativeException = traced;
    nativeException.ShouldStop = [](void* pointer, std::uint64_t) -> int
    {
        if (static_cast<ScratchTrace*>(pointer)->acquired > 2)
        {
            throw std::bad_alloc();
        }
        return 0;
    };
    const auto failedAllocation = Run(tile, nativeException);
    check("allocation-exception-cleans-plane-dataset-and-thread-scope", failedAllocation.status == MapWeaverGtiffExceeded && trace.acquired == 3 && trace.released == 2 &&
                                                                            !failedAllocation.evidence.tiffLiveAtClose && !failedAllocation.evidence.jpegLiveAtClose &&
                                                                            !failedAllocation.evidence.nativeAccountingError && Run(tile, limits()).status == MapWeaverGtiffOk);
    const auto jpegInput = ReadCase(folder, "strip-ycbcr-jpeg.tif");
    const auto jpeg = Run(jpegInput, limits());
    auto deniedJpegLimits = limits();
    deniedJpegLimits.maxJpegHeapBytes = 1;
    const auto deniedJpeg = Run(jpegInput, deniedJpegLimits);
    check("actual-IJG-pools-charged-and-released", jpeg.status == MapWeaverGtiffOk && jpeg.evidence.jpegPeakBytes > 0 && jpeg.evidence.jpegAllocations > 0 && !jpeg.evidence.jpegBudgetRefused &&
                                                       !jpeg.evidence.jpegLiveAtClose && !jpeg.evidence.tiffLiveAtClose && !jpeg.evidence.nativeAccountingError);
    check("IJG-one-byte-limit-fails-without-silent-pixels",
          deniedJpeg.status == MapWeaverGtiffExceeded && deniedJpeg.evidence.jpegBudgetRefused && !deniedJpeg.evidence.completedBlocks && !deniedJpeg.evidence.nativeAccountingError);
    std::cout << "tile: aggregate TIFF=" << plain.evidence.aggregateTiffPeakBytes << " handle=" << plain.evidence.maxObservedTiffHandleBytes << " cache growth=" << trace.cacheGrowth
              << " plane=" << trace.bytes << "; JPEG: aggregate TIFF=" << jpeg.evidence.aggregateTiffPeakBytes << " IJG peak=" << jpeg.evidence.jpegPeakBytes
              << " pools=" << jpeg.evidence.jpegAllocations << " remaining TIFF/IJG=" << jpeg.evidence.tiffLiveAtClose << "/" << jpeg.evidence.jpegLiveAtClose << " status=" << jpeg.status
              << "; refused JPEG status=" << deniedJpeg.status << std::endl;
    auto stop = limits();
    stop.ShouldStop = [](void*, const std::uint64_t completed) -> int { return completed >= 1; };
    const auto canceled = Run(tile, stop);
    check("stopped-after-first-real-tile",
          canceled.status == MapWeaverGtiffStopped && canceled.evidence.completedBlocks == 1 && canceled.pixels[0] != 0xB7 && canceled.pixels[(18 + 16 * 19) * 3] == 0xB7);
    auto cap = limits();
    cap.maxBlockSampleBytes = 16u * 16u * 3u - 1u;
    const auto smallBlock = Run(tile, cap);
    check("uncompressed-block-too-large-no-pixels", smallBlock.status == MapWeaverGtiffExceeded && !smallBlock.evidence.completedBlocks && smallBlock.pixels[0] == 0xB7);
    cap = limits();
    cap.expectedWidth = 18;
    const auto wrong = Run(tile, cap);
    check("wrong-service-width-no-native-open", wrong.status == MapWeaverGtiffInvalidImage && !wrong.evidence.maxObservedTiffHandleBytes);
    cap = limits();
    cap.maxWktBytes = 24;
    const auto smallWkt = Run(area, cap);
    check("metadata-not-truncated-to-fit", smallWkt.status == MapWeaverGtiffExceeded && !smallWkt.evidence.completedBlocks && smallWkt.wkt[0] == 0);
    cap = limits();
    cap.maxFullSampleBytes = 16;
    const auto smallOutput = Run(tile, cap);
    check("output-budget-before-first-pixel", smallOutput.status == MapWeaverGtiffExceeded && !smallOutput.evidence.completedBlocks && smallOutput.pixels[0] == 0xB7);
    cap = limits();
    cap.maxTiffHeapBytes = 1;
    const auto native = Run(tile, cap);
    check("new-libTIFF-handle-refuses-budget-even-after-successful-open",
          native.status == MapWeaverGtiffExceeded && native.evidence.tiffBudgetRefused && !native.evidence.completedBlocks && native.pixels[0] == 0xB7);
    check("next-normal-handle-unaffected", Run(tile, limits()).status == MapWeaverGtiffOk);
    const auto pages = Run(ReadCase(folder, "ordinary-multipage.tif"), limits());
    check("second-main-page-marks-preview", pages.status == MapWeaverGtiffOk && pages.evidence.primaryIsPreview && pages.evidence.epsg == 4326 && pages.pixels == reference.pixels);
    const auto overview = Run(ReadCase(folder, "overview-only-after-main.tif"), limits());
    check("overview-is-not-another-display-page", overview.status == MapWeaverGtiffOk && !overview.evidence.primaryIsPreview);
    const auto thumb = Run(ReadCase(folder, "thumbnail-first.tif"), limits());
    check("cannot-silently-display-thumbnail", thumb.status == MapWeaverGtiffUnsupported && !thumb.evidence.completedBlocks);
    const auto cycle = Run(ReadCase(folder, "cyclic.tif"), limits());
    check("cyclic-directories-not-opened", cycle.status == MapWeaverGtiffInvalidImage && !cycle.evidence.maxObservedTiffHandleBytes);
    const auto paletteInput = ReadCase(folder, "non-byte-palette.tif");
    const auto finePalette = Run(paletteInput, limits());
    const auto paletteOffset = finePalette.evidence.palette16Offset;
    check("raw-16bit-palette-values-not-truncated", finePalette.status == MapWeaverGtiffOk && finePalette.evidence.photometric == 3 && finePalette.evidence.bitsPerSample[0] == 8 &&
                                                        !finePalette.evidence.bigEndian && finePalette.evidence.palette16Bytes == 1536 && paletteOffset + 1536 <= paletteInput.size() &&
                                                        paletteInput[paletteOffset + 2] == 9 && paletteInput[paletteOffset + 512] == 1 && paletteInput[paletteOffset + 513] == 8);
    const auto iccInput = ReadCase(folder, "real-icc.tif");
    const auto iccOriginal = ReadCase(folder, "original.icc");
    const auto icc = Run(iccInput, limits());
    check("original-rgb-ICC-span-preserved", icc.status == MapWeaverGtiffOk && icc.evidence.iccBytes == iccOriginal.size() && icc.evidence.iccOffset + icc.evidence.iccBytes <= iccInput.size() &&
                                                 std::equal(iccOriginal.begin(), iccOriginal.end(), iccInput.begin() + icc.evidence.iccOffset));
    auto constrainedIcc = limits();
    constrainedIcc.maxIccBytes = iccOriginal.size() - 1;
    check("oversized-ICC-does-not-open-native-TIFF", Run(iccInput, constrainedIcc).status == MapWeaverGtiffExceeded);
    const auto noData = Run(ReadCase(folder, "gray-with-nodata.tif"), limits());
    check("NoData-kept-as-metadata-not-alpha",
          noData.status == MapWeaverGtiffOk && noData.evidence.hasNoData[0] && noData.evidence.noData[0] == 9 && !noData.evidence.hasIndependentMask && noData.pixels[0] == 9);
    const auto gcps = Run(ReadCase(folder, "gcp-only.tif"), limits());
    check("unhandled-GCP-cannot-fall-back-to-no-geography", gcps.status == MapWeaverGtiffOk && gcps.evidence.hasGeoDeclaration && gcps.evidence.hasUnknownGeoRegistration);
    const auto orientation = Run(ReadCase(folder, "explicit-orientation.tif"), limits());
    check("no-silent-geographic-rotation", orientation.status == MapWeaverGtiffUnsupported && orientation.evidence.orientation == 6 && !orientation.evidence.completedBlocks);
    const auto maskedInput = ReadCase(folder, "independent-mask.tif");
    auto maskLimits = limits();
    std::array<uint8_t, 8> mask{};
    maskLimits.independentMask = mask.data();
    maskLimits.maskCapacity = mask.size();
    const auto masked = Run(maskedInput, maskLimits);
    check("independent-mask-and-original-gray-both-returned", masked.status == MapWeaverGtiffOk && masked.evidence.hasIndependentMask && masked.evidence.hasMaskDirectory &&
                                                                  !masked.evidence.primaryIsPreview && masked.pixels[0] == 10 && masked.pixels[7] == 17 &&
                                                                  mask == std::array<uint8_t, 8>{{255, 0, 255, 255, 0, 255, 255, 0}});
    check("aggregate-budget-spans-primary-and-mask-handles",
          masked.evidence.aggregateTiffPeakBytes > masked.evidence.maxObservedTiffHandleBytes && !masked.evidence.nativeAccountingError && !masked.evidence.tiffLiveAtClose);
    MapWeaverGtiffPlan maskPlan{}, tilePlan{}, jpegPlan{};
    const auto plainLimits = limits();
    const auto maskPlanned = MapWeaverGtiffPlanRead(&plainLimits, maskedInput.data(), maskedInput.size(), &maskPlan);
    const auto tilePlanned = MapWeaverGtiffPlanRead(&plainLimits, tile.data(), tile.size(), &tilePlan);
    const auto jpegPlanned = MapWeaverGtiffPlanRead(&plainLimits, jpegInput.data(), jpegInput.size(), &jpegPlan);
    check("TIFF-plan-accounts-exact-raw-mask-and-natural-plane", tilePlanned == MapWeaverGtiffOk && tilePlan.rawSampleBytes == 19 * 17 * 3 && !tilePlan.maskBytes &&
                                                                     tilePlan.hostPlaneUpperBound == 256 && !tilePlan.mayNeedJpeg && maskPlanned == MapWeaverGtiffOk &&
                                                                     maskPlan.rawSampleBytes == 8 && maskPlan.maskBytes == 8 && maskPlan.directories == 2 &&
                                                                     maskPlan.metadataAllowance > maskPlan.directoryValueBytes && jpegPlanned == MapWeaverGtiffOk &&
                                                                     jpegPlan.rawSampleBytes == 64 * 32 * 3 && jpegPlan.mayNeedJpeg && jpegPlan.largestPrimaryStrile > 0);
    check("separate-GDAL-working-block-within-preflight-allowance", uncached.evidence.admittedDatasetBlockBytes == 16 * 16 * 3 &&
                                                                        uncached.evidence.admittedDatasetBlockBytes <= tilePlan.datasetBlockAllowance &&
                                                                        !uncached.evidence.datasetBlockBudgetRefused);
    const auto attributeTable = Run(ReadCase(folder, "raster-attribute-table.tif"), limits());
    check("attribute-table-not-silently-presented-as-ready-imagery", attributeTable.status == MapWeaverGtiffUnsupported && !attributeTable.evidence.completedBlocks);
    const auto subMaskedInput = ReadCase(folder, "subifd-mask.tif");
    MapWeaverGtiffPlan subPlan{};
    const auto subPlanned = MapWeaverGtiffPlanRead(&plainLimits, subMaskedInput.data(), subMaskedInput.size(), &subPlan);
    mask.fill(0x67);
    const auto subMasked = Run(subMaskedInput, maskLimits);
    check("SubIFD-mask-is-bounded-planned-and-read-without-sidecars", subPlanned == MapWeaverGtiffOk && subPlan.maskBytes == 8 && subPlan.directories == 2 &&
                                                                          subMasked.status == MapWeaverGtiffOk && !subMasked.evidence.primaryIsPreview &&
                                                                          mask == std::array<uint8_t, 8>{{255, 0, 255, 255, 0, 255, 255, 0}});
    std::cout << "physical RGB: native dataset block=" << uncached.evidence.admittedDatasetBlockBytes << " plan=" << tilePlan.datasetBlockAllowance
              << " directory=" << tilePlan.directoryValueBytes << " metadataReserve=" << tilePlan.metadataAllowance << "; mask SubIFD status=" << subMasked.status << std::endl;
    check("cannot-silently-ignore-requested-mask", Run(maskedInput, limits()).status == MapWeaverGtiffUnsupported);
    for (const int bits : {1, 2, 4, 8, 16})
    {
        const std::vector<unsigned> expected = bits == 1   ? std::vector<unsigned>{0, 1, 1, 0, 1, 0, 0, 1}
                                               : bits == 2 ? std::vector<unsigned>{0, 1, 3, 2}
                                               : bits == 4 ? std::vector<unsigned>{0, 1, 7, 8, 14, 15}
                                               : bits == 8 ? std::vector<unsigned>{0, 64, 173, 255}
                                                           : std::vector<unsigned>{0, 1, 32760, 65535};
        for (const std::string type : {"white", "black", "indices"})
        {
            if (type == "indices" && bits == 16)
            {
                continue;
            }
            const auto label = type + "-" + std::to_string(bits);
            const auto dataset = Run(ReadCase(folder, (label + ".tif").c_str()), limits());
            std::cout << label << " returned=" << dataset.status << " role=" << dataset.evidence.colorRoles[0] << " native-table=" << dataset.evidence.paletteEntries
                      << " photometric=" << dataset.evidence.photometric << " actual samples:";
            bool correct = dataset.status == MapWeaverGtiffOk && dataset.evidence.bitsPerSample[0] == bits && dataset.evidence.sampleBytes == (bits == 16 ? 2 : 1);
            for (std::size_t i = 0; i < expected.size(); i++)
            {
                const unsigned sample = bits == 16 ? dataset.pixels[i * 2] | (static_cast<unsigned>(dataset.pixels[i * 2 + 1]) << 8) : dataset.pixels[i];
                std::cout << " " << sample;
                correct &= sample == expected[i];
            }
            std::cout << std::endl;
            check((label + "-unchanged").c_str(), correct);
        }
    }
    const auto grayAlpha = Run(ReadCase(folder, "gray16-alpha.tif"), limits());
    check("16bit-gray-alpha-unassociated-roles", grayAlpha.status == MapWeaverGtiffOk && grayAlpha.evidence.bands == 2 && grayAlpha.evidence.colorRoles[0] == 1 &&
                                                     grayAlpha.evidence.colorRoles[1] == 6 && grayAlpha.evidence.extraSamples[0] == 2 && grayAlpha.pixels[4] == 0 && grayAlpha.pixels[5] == 128 &&
                                                     grayAlpha.pixels[6] == 255 && grayAlpha.pixels[7] == 255);
    std::atomic<int> ready{0};
    const auto parallelRead = [&](const MapWeaverGtiffRequest& settings)
    {
        ready.fetch_add(1);
        while (ready.load() < 2)
        {
            std::this_thread::yield();
        }
        const mapweaver::detail::GtiffResourceContext owned(bundle);
        auto isolated = settings;
        isolated.approvedProjContext = owned.Get();
        return Run(tile, isolated);
    };
    auto first = std::async(std::launch::async, parallelRead, cap);
    auto second = std::async(std::launch::async, parallelRead, limits());
    const auto denied = first.get();
    const auto accepted = second.get();
    check("parallel-readers-independent-names-and-limits", denied.status == MapWeaverGtiffExceeded && denied.evidence.tiffBudgetRefused && accepted.status == MapWeaverGtiffOk &&
                                                               !accepted.evidence.tiffBudgetRefused && accepted.evidence.completedBlocks == 4);
    std::cout << "candidate-guard-checks " << passed << "/" << total << "; maximum observed test TIFF handle=" << plain.evidence.maxObservedTiffHandleBytes << " bytes; not whole-GDAL memory"
              << std::endl;
    return passed == total;
}
