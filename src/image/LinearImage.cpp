#include "LinearImage.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace mapweaver
{
namespace detail
{
namespace
{
bool HasFloat32Representation()
{
    return sizeof(float) == 4 && std::numeric_limits<float>::is_iec559;
}
} // namespace
Result<std::shared_ptr<LinearImage>> MakeLinearImage(const std::uint32_t width, const std::uint32_t height, BudgetLedger ledger, const BudgetLimits& limits)
{
    using Output = Result<std::shared_ptr<LinearImage>>;
    if (width == 0 || height == 0)
    {
        return Output::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "A pixel image requires positive dimensions"));
    }
    const auto numPixels = static_cast<std::uint64_t>(width) * height;
    if (width > limits.numImageSidePixels || height > limits.numImageSidePixels || numPixels > limits.numImagePixels || numPixels > (std::numeric_limits<std::size_t>::max() - 1024) / (4 * sizeof(float)))
    {
        return Output::Failure(Status::Error(StatusCode::ResourceExhausted, OperationStage::Admission, "Pixel image dimensions exceed the owned budget"));
    }
    if (!HasFloat32Representation())
    {
        return Output::Failure(Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, "The platform cannot represent the Float32 pixel contract"));
    }
    const auto reserved = ledger.TryReserve(1024 + numPixels * 4 * sizeof(float));
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto image = std::make_shared<LinearImage>();
    image->lease = *reserved.GetValue();
    image->width = width;
    image->height = height;
    image->pixels.resize(static_cast<std::size_t>(numPixels) * 4, 0.0f);
    return Output::Success(image);
}
double DecodeSrgb(const std::uint8_t sample)
{
    const auto encoded = static_cast<double>(sample) / 255.0;
    return encoded <= 0.04045 ? encoded / 12.92 : std::pow((encoded + 0.055) / 1.055, 2.4);
}
bool HasSourcePixelPlane(const RgbaImage& source) noexcept
{
    const auto count = static_cast<std::uint64_t>(source.width) * source.height;
    if (!count || count > std::numeric_limits<std::size_t>::max() / 4)
    {
        return false;
    }
    if (source.linear)
    {
        return source.linear->width == source.width && source.linear->height == source.height && source.linear->pixels.size() == count * 4;
    }
    return source.pixels.size() == count * 4;
}
void ReadSourceLinearPixel(const RgbaImage& source, const std::size_t offset, float* output) noexcept
{
    if (source.linear)
    {
        std::copy_n(source.linear->pixels.data() + offset, 4, output);
        return;
    }
    const double alpha = source.pixels[offset + 3] / 255.0;
    for (std::size_t channel = 0; channel < 3; channel++)
    {
        output[channel] = static_cast<float>(DecodeSrgb(source.pixels[offset + channel]) * alpha);
    }
    output[3] = static_cast<float>(alpha);
}
std::uint8_t EncodeSrgb(const double linear)
{
    const auto bounded = std::max(0.0, std::min(1.0, linear));
    const auto encoded = bounded <= 0.0031308 ? bounded * 12.92 : 1.055 * std::pow(bounded, 1.0 / 2.4) - 0.055;
    return static_cast<std::uint8_t>(std::floor(255.0 * encoded + 0.5));
}
} // namespace detail
} // namespace mapweaver
