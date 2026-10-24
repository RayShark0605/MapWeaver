#include "support/KernelFixtures.h"
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <string>

using namespace mapweaver::detail;
using namespace mapweaver_kernel_test;

int main(int count, char** arguments)
{
    if (count != 3)
    {
        return 64;
    }
    try
    {
        const std::string samplingName(arguments[1]);
        if (samplingName != "nearest" && samplingName != "bilinear")
        {
            return 64;
        }
        const auto ordinal = std::stoull(arguments[2]);
        KernelFixture fixture;
        fixture.failOrdinal = ordinal;
        const auto initial = fixture.ledger.GetUsedBytes();
        const auto request = fixture.MakeRequest(samplingName == "nearest" ? KernelSampling::Nearest : KernelSampling::Bilinear);
        const auto callbacks = fixture.MakeCallbacks();
        KernelObservation observation;
        const auto status = MapWeaverRunKernel(&request, &callbacks, &observation);
        const bool unchanged = std::all_of(fixture.target.begin(), fixture.target.end(), [](float value) { return value == -7.0f; });
        const bool clean = fixture.memory.GetNumLiveBlocks() == 0 && fixture.ledger.GetUsedBytes() == initial && observation.numAllocations == observation.numFrees && observation.numNativeAllocations == observation.numNativeFrees;
        const bool passed = clean && (ordinal == 0 ? status == KernelStatus::Ok : status == KernelStatus::ResourceExhausted && unchanged && observation.numDeniedAllocations != 0 && fixture.numAllocateAttempts == ordinal);
        std::cout << "{\"status\":" << static_cast<std::uint32_t>(status) << ",\"faultOrdinal\":" << ordinal << ",\"allocationAttempts\":" << fixture.numAllocateAttempts << ",\"nativeAllocations\":" << observation.numNativeAllocations << ",\"nativeFrees\":" << observation.numNativeFrees << ",\"unchanged\":" << (unchanged ? "true" : "false") << ",\"clean\":" << (clean ? "true" : "false") << ",\"passed\":" << (passed ? "true" : "false") << "}\n";
        return passed ? 0 : 3;
    }
    catch (...)
    {
        return 65;
    }
}
