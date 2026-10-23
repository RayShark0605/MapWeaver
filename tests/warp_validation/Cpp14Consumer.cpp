#include "bridge/WarpValidation.h"
#include <mapweaver/Runtime.h>
#include <chrono>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <thread>

#if defined(_MSVC_LANG)
static_assert(_MSVC_LANG == 201402L, "Consumer must actually compile as C++14");
#else
static_assert(__cplusplus == 201402L, "Consumer must actually compile as C++14");
#endif

int main(const int argc, char** argv)
{
    const uint64_t faultOrdinal = argc == 3 && std::strcmp(argv[1], "--fault-ordinal") == 0 ? std::strtoull(argv[2], nullptr, 10) : 0;
    const WarpValidationOptions options{MAPWEAVER_VALIDATION_RESOURCES, 512ULL * 1024 * 1024, MAPWEAVER_WARP_ADAPTED, nullptr, nullptr, faultOrdinal};
    WarpValidationOperation* operation = nullptr;
    if (WarpValidationCreate(&options, &operation) != WarpOk)
    {
        return 1;
    }
    const float sourcePixels[]{0.25f, 0.0f, 0.0f, 1.0f};
    const uint8_t validity[]{1};
    float targetPixels[4]{};
    float coverage[1]{};
    const WarpImageView source{sourcePixels, validity, 1, 1, sizeof(sourcePixels), sizeof(sourcePixels), 1};
    WarpOutputView target{targetPixels, coverage, 1, 1, sizeof(targetPixels), sizeof(targetPixels), 1};
    WarpCaseSpec spec{};
    spec.affine[1] = 1.0;
    spec.affine[5] = 1.0;
    WarpObservation observation{};
    const auto result = WarpValidationRun(operation, &spec, &source, &target, &observation);
    WarpValidationDestroy(operation);
    if (faultOrdinal != 0)
    {
        std::cout << "WARP_FAULT {\"ordinal\":" << faultOrdinal << ",\"status\":" << result << ",\"allocations\":" << observation.numNativeAllocations << ",\"adapted\":" << options.isAdapted << "}\n";
        return result == WarpOk && targetPixels[0] != 0.25f ? 7 : 0;
    }
    if (result != WarpOk || targetPixels[0] != 0.25f || observation.numTransformerCalls == 0)
    {
        return 2;
    }
    mapweaver::RuntimeOptions runtimeOptions;
    runtimeOptions.resourceLocations.resourceDirectory = MAPWEAVER_VALIDATION_RESOURCES;
    const auto created = mapweaver::Runtime::Create(runtimeOptions);
    if (!created.IsSuccess())
    {
        return 3;
    }
    const auto close = (*created.GetValue())->Close();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!close->GetState().IsQuiescent() && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::yield();
    }
    return close->GetState().IsQuiescent() ? 0 : 4;
}
