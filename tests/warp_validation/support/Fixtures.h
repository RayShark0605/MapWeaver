#pragma once

#include "../bridge/WarpValidation.h"
#include <vector>

namespace warp_validation
{
/** @brief 测试拥有的图像；独立有效性与RGBA分开，桥不拥有这些缓冲。 */
struct Image
{
    Image(uint32_t width, uint32_t height);
    WarpImageView GetSource() const;
    WarpOutputView GetOutput();
    uint32_t width;
    uint32_t height;
    std::vector<float> rgba;
    std::vector<uint8_t> validity;
    std::vector<float> coverage;
};
WarpCaseSpec IdentityCase(WarpSampling sampling = WarpNearest);
WarpValidationOptions DefaultOptions();
double WebMercatorX(double longitude);
double WebMercatorY(double latitude);
} // namespace warp_validation
