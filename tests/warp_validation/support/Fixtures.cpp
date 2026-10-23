#include "Fixtures.h"
#include <cmath>

namespace warp_validation
{
Image::Image(const uint32_t width, const uint32_t height)
    : width(width), height(height), rgba(static_cast<size_t>(width) * height * 4, 0.0f), validity(static_cast<size_t>(width) * height, 1), coverage(static_cast<size_t>(width) * height, 0.0f)
{
}
WarpImageView Image::GetSource() const
{
    return {rgba.data(), validity.data(), width, height, static_cast<size_t>(width) * 4 * sizeof(float), rgba.size() * sizeof(float), validity.size()};
}
WarpOutputView Image::GetOutput()
{
    return {rgba.data(), coverage.data(), width, height, static_cast<size_t>(width) * 4 * sizeof(float), rgba.size() * sizeof(float), coverage.size()};
}
WarpCaseSpec IdentityCase(const WarpSampling sampling)
{
    WarpCaseSpec spec{};
    spec.sampling = sampling;
    spec.affine[1] = 1.0;
    spec.affine[5] = 1.0;
    spec.sourceToWorld[1] = 1.0;
    spec.sourceToWorld[5] = 1.0;
    spec.targetToWorld[1] = 1.0;
    spec.targetToWorld[5] = 1.0;
    return spec;
}
WarpValidationOptions DefaultOptions()
{
    return {MAPWEAVER_VALIDATION_RESOURCES, 512ULL * 1024 * 1024, MAPWEAVER_WARP_ADAPTED, nullptr, nullptr, 0};
}
double WebMercatorX(const double longitude)
{
    return 6378137.0 * longitude * std::acos(-1.0) / 180.0;
}
double WebMercatorY(const double latitude)
{
    return 6378137.0 * std::log(std::tan(std::acos(-1.0) / 4.0 + latitude * std::acos(-1.0) / 360.0));
}
} // namespace warp_validation
