#include "Compositor.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace mapweaver
{
namespace detail
{
namespace
{
Status InvalidPixels()
{
    return Status::Error(StatusCode::InvalidImage, OperationStage::Processing, "Pixel layout or finite sample values are inconsistent");
}
bool Matches(const RgbaImage& source, const std::uint32_t width, const std::uint32_t height, const DirectGridPlan& plan)
{
    return source.width == (plan.swapDimensions ? height : width) && source.height == (plan.swapDimensions ? width : height) && source.width == plan.requestGrid.numColumns && source.height == plan.requestGrid.numRows && HasSourcePixelPlane(source) && (source.validity.empty() || source.validity.size() == static_cast<std::uint64_t>(source.width) * source.height);
}
std::size_t SourceOffset(const RgbaImage& source, const std::uint32_t column, const std::uint32_t row, const DirectGridPlan& plan)
{
    const auto sourceColumn = plan.swapDimensions ? row : column;
    const auto sourceRow = plan.swapDimensions ? column : row;
    return (static_cast<std::size_t>(plan.reverseRows ? source.height - sourceRow - 1 : sourceRow) * source.width + (plan.reverseColumns ? source.width - sourceColumn - 1 : sourceColumn)) * 4;
}
} // namespace

Result<std::shared_ptr<const RgbaImage>> ReorderImage(const RgbaImage& source, const std::uint32_t width, const std::uint32_t height, const DirectGridPlan& plan, BudgetLedger ledger, const WorkContext& context)
{
    using Output = Result<std::shared_ptr<const RgbaImage>>;
    if (source.linear || !source.validity.empty() || !Matches(source, width, height, plan))
    {
        return Output::Failure(InvalidPixels());
    }
    const auto reserved = ledger.TryReserve(1024 + static_cast<std::uint64_t>(source.pixels.size()));
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto image = std::make_shared<RgbaImage>();
    image->lease = *reserved.GetValue();
    image->width = width;
    image->height = height;
    image->assumedSrgb = source.assumedSrgb;
    image->pixels.resize(source.pixels.size());
    for (std::uint32_t row = 0; row < height; row++)
    {
        if (context.IsStopRequested())
        {
            return Output::Failure(context.GetStopStatus());
        }
        for (std::uint32_t column = 0; column < width; column++)
        {
            const auto sourceOffset = SourceOffset(source, column, row, plan);
            const auto targetOffset = (static_cast<std::size_t>(row) * width + column) * 4;
            std::copy_n(source.pixels.data() + sourceOffset, 4, image->pixels.data() + targetOffset);
        }
    }
    return Output::Success(image);
}
Status CompositeImage(LinearImage& target, const RgbaImage& source, const DirectGridPlan& plan, const WorkContext& context)
{
    if (!Matches(source, target.width, target.height, plan) || static_cast<std::uint64_t>(target.width) * target.height * 4 != target.pixels.size())
    {
        return InvalidPixels();
    }
    for (std::uint32_t row = 0; row < target.height; row++)
    {
        if (context.IsStopRequested())
        {
            return context.GetStopStatus();
        }
        for (std::uint32_t column = 0; column < target.width; column++)
        {
            const auto sourceOffset = SourceOffset(source, column, row, plan);
            const auto targetOffset = (static_cast<std::size_t>(row) * target.width + column) * 4;
            if (!source.validity.empty() && !source.validity[sourceOffset / 4])
            {
                continue;
            }
            if (source.linear)
            {
                const auto input = source.linear->pixels.data() + sourceOffset;
                const double alpha = input[3];
                if (!std::isfinite(alpha) || alpha < 0.0 || alpha > 1.0)
                {
                    return InvalidPixels();
                }
                for (std::size_t channel = 0; channel < 3; channel++)
                {
                    if (!std::isfinite(input[channel]))
                    {
                        return InvalidPixels();
                    }
                    target.pixels[targetOffset + channel] = static_cast<float>(input[channel] + target.pixels[targetOffset + channel] * (1.0 - alpha));
                }
                target.pixels[targetOffset + 3] = static_cast<float>(alpha + target.pixels[targetOffset + 3] * (1.0 - alpha));
                continue;
            }
            const auto alpha = static_cast<double>(source.pixels[sourceOffset + 3]) / 255.0;
            for (std::size_t channel = 0; channel < 3; channel++)
            {
                target.pixels[targetOffset + channel] = static_cast<float>(DecodeSrgb(source.pixels[sourceOffset + channel]) * alpha + target.pixels[targetOffset + channel] * (1.0 - alpha));
            }
            target.pixels[targetOffset + 3] = static_cast<float>(alpha + target.pixels[targetOffset + 3] * (1.0 - alpha));
        }
    }
    return Status::Ok();
}
Status CompositeLinearImage(LinearImage& target, const LinearImage& source, const WorkContext& context)
{
    if (source.width != target.width || source.height != target.height || source.pixels.size() != target.pixels.size()
        || static_cast<std::uint64_t>(source.width) * source.height * 4 != source.pixels.size())
    {
        return InvalidPixels();
    }
    for (std::size_t offset = 0; offset < source.pixels.size(); offset += 4)
    {
        if ((offset & 255) == 0 && context.IsStopRequested())
        {
            return context.GetStopStatus();
        }
        const double alpha = source.pixels[offset + 3];
        if (!std::isfinite(alpha) || alpha < 0 || alpha > 1)
        {
            return InvalidPixels();
        }
        for (std::size_t channel = 0; channel < 3; channel++)
        {
            if (!std::isfinite(source.pixels[offset + channel]))
            {
                return InvalidPixels();
            }
            target.pixels[offset + channel] = static_cast<float>(source.pixels[offset + channel] + target.pixels[offset + channel] * (1 - alpha));
        }
        target.pixels[offset + 3] = static_cast<float>(alpha + target.pixels[offset + 3] * (1 - alpha));
    }
    return Status::Ok();
}

Result<std::shared_ptr<const PixelPlanes>> BuildPixelPlanes(std::shared_ptr<LinearImage> image, const PixelOutputs& outputs, std::shared_ptr<const RgbaImage> exact, BudgetLedger ledger, const WorkContext& context)
{
    using Output = Result<std::shared_ptr<const PixelPlanes>>;
    if (!image || (!outputs.rgba8 && !outputs.rgbaFloat32 && !outputs.whiteBackground) || image->width == 0 || image->height == 0 || static_cast<std::uint64_t>(image->width) * image->height * 4 != image->pixels.size() || (exact && (exact->linear || exact->width != image->width || exact->height != image->height || exact->pixels.size() != image->pixels.size())))
    {
        return Output::Failure(InvalidPixels());
    }
    const auto numSamples = image->pixels.size();
    if (numSamples > (std::numeric_limits<std::size_t>::max() - 1024) / 2)
    {
        return Output::Failure(InvalidPixels());
    }
    const auto reserved = ledger.TryReserve(1024 + static_cast<std::uint64_t>(numSamples) * (static_cast<unsigned>(outputs.rgba8) + static_cast<unsigned>(outputs.whiteBackground)));
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto planes = std::make_shared<PixelPlanes>();
    planes->lease = *reserved.GetValue();
    planes->width = image->width;
    planes->height = image->height;
    if (outputs.rgba8)
    {
        planes->rgba8.resize(numSamples);
    }
    if (outputs.whiteBackground)
    {
        planes->white.resize(numSamples);
    }
    if (outputs.rgbaFloat32)
    {
        planes->linear = image;
    }
    for (std::uint32_t row = 0; row < image->height; row++)
    {
        if (context.IsStopRequested())
        {
            return Output::Failure(context.GetStopStatus());
        }
        for (std::uint32_t column = 0; column < image->width; column++)
        {
            const auto offset = (static_cast<std::size_t>(row) * image->width + column) * 4;
            const auto alpha = static_cast<double>(image->pixels[offset + 3]);
            if (!std::isfinite(alpha) || alpha < 0.0 || alpha > 1.0)
            {
                return Output::Failure(InvalidPixels());
            }
            const auto alpha8 = static_cast<std::uint8_t>(std::floor(alpha * 255.0 + 0.5));
            for (std::size_t channel = 0; channel < 3; channel++)
            {
                const auto premultiplied = static_cast<double>(image->pixels[offset + channel]);
                if (!std::isfinite(premultiplied))
                {
                    return Output::Failure(InvalidPixels());
                }
                const auto color = alpha > 0.0 ? premultiplied / alpha : 0.0;
                if (outputs.rgba8)
                {
                    planes->rgba8[offset + channel] = exact ? exact->pixels[offset + channel] : alpha8 > 0 ? EncodeSrgb(color) : 0;
                    planes->colorClipped = planes->colorClipped || (!exact && (color < 0.0 || color > 1.0));
                }
                if (outputs.whiteBackground)
                {
                    const auto whiteColor = premultiplied + 1.0 - alpha;
                    planes->white[offset + channel] = EncodeSrgb(whiteColor);
                    planes->colorClipped = planes->colorClipped || whiteColor < 0.0 || whiteColor > 1.0;
                }
            }
            if (outputs.rgba8)
            {
                planes->rgba8[offset + 3] = exact ? exact->pixels[offset + 3] : alpha8;
            }
            if (outputs.whiteBackground)
            {
                planes->white[offset + 3] = 255;
            }
        }
    }
    return Output::Success(planes);
}
} // namespace detail
} // namespace mapweaver
