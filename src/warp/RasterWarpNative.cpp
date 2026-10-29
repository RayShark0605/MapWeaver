#include "RasterWarpNative.h"
#include <gdal_alg.h>
#include <gdal_priv.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <new>

namespace mapweaver
{
namespace detail
{
namespace
{
class RasterSizeDataset final : public GDALDataset
{
public:
    RasterSizeDataset(const std::uint32_t numColumns, const std::uint32_t numRows)
    {
        nRasterXSize = static_cast<int>(numColumns);
        nRasterYSize = static_cast<int>(numRows);
    }
};

int Transform(void* argument, const int inverse, const int numPoints, double* x, double* y, double* z, int* succeeded)
{
    const auto& callbacks = *static_cast<const KernelCallbacks*>(argument);
    if (callbacks.checkStop(callbacks.userData) != KernelStopReason::None)
    {
        std::fill_n(succeeded, numPoints, 0);
        return 0;
    }
    if (callbacks.transform(callbacks.userData, inverse ? KernelTransformDirection::TargetToSource : KernelTransformDirection::SourceToTarget,
        numPoints, x, y, z, succeeded) == 0)
    {
        return 0;
    }
    // GDAL 3.11起外部transformer返回值表示全部点成功；逐点失败仍由原数组表达。
    return std::all_of(succeeded, succeeded + numPoints, [](const int value)
        {
            return value != 0;
        }) ? 1 : 0;
}

KernelStatus StopStatus(const KernelCallbacks& callbacks)
{
    const auto stop = callbacks.checkStop(callbacks.userData);
    return stop == KernelStopReason::Canceled ? KernelStatus::Canceled
        : stop == KernelStopReason::DeadlineExceeded ? KernelStatus::DeadlineExceeded : KernelStatus::Ok;
}
}

KernelStatus MapWeaverSuggestRasterGrid(const std::uint32_t numColumns, const std::uint32_t numRows, const KernelCallbacks* callbacks, RasterSuggestedGrid* gridOut) noexcept
{
    if (callbacks == nullptr || callbacks->transform == nullptr || callbacks->checkStop == nullptr || gridOut == nullptr || numColumns == 0 || numRows == 0
        || numColumns > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) || numRows > static_cast<std::uint32_t>(std::numeric_limits<int>::max()))
    {
        return KernelStatus::InvalidArgument;
    }
    try
    {
        const auto initialStop = StopStatus(*callbacks);
        if (initialStop != KernelStatus::Ok)
        {
            return initialStop;
        }
        RasterSizeDataset dataset(numColumns, numRows);
        RasterSuggestedGrid candidate;
        int columns = 0;
        int rows = 0;
        const auto result = GDALSuggestedWarpOutput2(GDALDataset::ToHandle(&dataset), Transform, const_cast<KernelCallbacks*>(callbacks),
            candidate.transform, &columns, &rows, candidate.bounds, GDAL_SWO_ROUND_UP_SIZE);
        const auto finalStop = StopStatus(*callbacks);
        if (finalStop != KernelStatus::Ok)
        {
            return finalStop;
        }
        if (result != CE_None || columns <= 0 || rows <= 0 || !std::all_of(candidate.transform, candidate.transform + 6, [](const double value)
        {
            return std::isfinite(value);
        })
            || !std::all_of(candidate.bounds, candidate.bounds + 4, [](const double value)
        {
            return std::isfinite(value);
        }))
        {
            return KernelStatus::TransformFailure;
        }
        candidate.numColumns = static_cast<std::uint32_t>(columns);
        candidate.numRows = static_cast<std::uint32_t>(rows);
        *gridOut = candidate;
        return KernelStatus::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return KernelStatus::ResourceExhausted;
    }
    catch (...)
    {
        return KernelStatus::NativeFailure;
    }
}
}
}
