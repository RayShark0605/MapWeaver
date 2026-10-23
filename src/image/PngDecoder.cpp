#include "PngDecoder.h"
#include "PngRead.h"
#include "../http/NativeMemory.h"
#include <algorithm>
#include <limits>

namespace mapweaver
{
namespace detail
{
namespace
{
int IsStopped(void* context)
{
    return static_cast<const WorkContext*>(context)->IsStopRequested() ? 1 : 0;
}
} // namespace

Result<std::shared_ptr<const RgbaImage>> DecodePng(const std::uint8_t* bytes, const std::size_t numBytes, const std::uint32_t expectedWidth, const std::uint32_t expectedHeight, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    using Output = Result<std::shared_ptr<const RgbaImage>>;
    const auto failed = [](const StatusCode code)
    {
        return Output::Failure(Status::Error(code, OperationStage::Processing, "PNG input could not produce the requested static sRGB image"));
    };
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if (bytes == nullptr || numBytes == 0 || expectedWidth == 0 || expectedHeight == 0)
    {
        return failed(StatusCode::InvalidArgument);
    }
    const auto numPixels = static_cast<std::uint64_t>(expectedWidth) * expectedHeight;
    if (numBytes > limits.numImageBodyBytes || expectedWidth > limits.numImageSidePixels || expectedHeight > limits.numImageSidePixels || numPixels > limits.numImagePixels || numPixels > (std::numeric_limits<std::size_t>::max() - 4096) / 4)
    {
        return failed(StatusCode::ResourceExhausted);
    }
    const auto reservation = ledger.TryReserve(4096 + numPixels * 4);
    if (!reservation.IsSuccess())
    {
        return Output::Failure(reservation.GetStatus());
    }
    const auto image = std::make_shared<RgbaImage>();
    image->lease = *reservation.GetValue();
    image->width = expectedWidth;
    image->height = expectedHeight;
    image->pixels.resize(static_cast<std::size_t>(numPixels) * 4);
    const auto domain = std::make_shared<NativeMemoryDomain>(ledger);
    const NativeMemoryScope scope(domain);
    PngReadState state{};
    state.bytes = bytes;
    state.numBytes = numBytes;
    state.width = expectedWidth;
    state.height = expectedHeight;
    state.pixels = image->pixels.data();
    state.context = const_cast<WorkContext*>(&context);
    state.IsStopped = IsStopped;
    state.Allocate = AllocateNativeBytes;
    state.Free = FreeNativeBytes;
    const auto code = ReadPngLeaf(&state, static_cast<std::size_t>(std::min<std::uint64_t>(limits.numIccBytes, std::numeric_limits<std::size_t>::max())));
    if (code != 0)
    {
        if (code == 4)
        {
            return Output::Failure(context.GetStopStatus());
        }
        return failed(domain->exhausted.load() || code == 3 ? StatusCode::ResourceExhausted : code == 2 ? StatusCode::UnsupportedInput : StatusCode::InvalidImage);
    }
    image->assumedSrgb = state.assumedSrgb != 0;
    return Output::Success(image);
}
} // namespace detail
} // namespace mapweaver
