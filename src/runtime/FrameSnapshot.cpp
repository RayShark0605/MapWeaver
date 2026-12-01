#include "SceneExecution.h"

namespace mapweaver
{
FrameSnapshot::FrameSnapshot(std::shared_ptr<const detail::FrameRecord> record) : record(std::move(record))
{
}
const FrameMetadata& FrameSnapshot::GetMetadata() const noexcept
{
    return record->metadata;
}
namespace
{
Result<PixelBufferView> Pixels(const detail::PixelPlanes& planes, const PixelFormat format, const bool white)
{
    PixelBufferView view;
    view.width = planes.width;
    view.height = planes.height;
    view.format = format;
    if (white || format == PixelFormat::Rgba8Srgb)
    {
        const auto& bytes = white ? planes.white : planes.rgba8;
        view.data = bytes.empty() ? nullptr : bytes.data();
        view.numBytes = bytes.size();
        view.rowStride = static_cast<std::size_t>(view.width) * 4;
    }
    else if (format == PixelFormat::RgbaFloat32LinearPremultiplied)
    {
        view.data = planes.linear ? planes.linear->pixels.data() : nullptr;
        view.numBytes = planes.linear ? planes.linear->pixels.size() * sizeof(float) : 0;
        view.rowStride = static_cast<std::size_t>(view.width) * 4 * sizeof(float);
    }
    else
    {
        return Result<PixelBufferView>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "Unknown pixel format"));
    }
    if (view.data == nullptr)
    {
        return Result<PixelBufferView>::Failure(Status::Error(StatusCode::OutputNotGenerated, OperationStage::Validation, "The snapshot does not contain the selected pixel plane"));
    }
    return Result<PixelBufferView>::Success(view);
}
} // namespace
Result<PixelBufferView> FrameSnapshot::GetPixels(const PixelFormat pixelFormat) const
{
    return Pixels(*record->planes, pixelFormat, false);
}
Result<PixelBufferView> FrameSnapshot::GetWhiteBackgroundPixels() const
{
    return Pixels(*record->planes, PixelFormat::Rgba8Srgb, true);
}
namespace detail
{
const FrameRecord& FrameFactory::Read(const FrameSnapshot& frame) noexcept
{
    return *frame.record;
}
std::shared_ptr<const FrameSnapshot> FrameFactory::Create(FrameMetadata metadata, AllocationLease lease, std::shared_ptr<const PixelPlanes> planes, std::vector<std::shared_ptr<const IdentifyGeometry>> geometries)
{
    const auto record = std::make_shared<FrameRecord>();
    record->lease = std::move(lease);
    record->metadata = std::move(metadata);
    record->geometries = std::move(geometries);
    record->planes = std::move(planes);
    return std::shared_ptr<const FrameSnapshot>(new FrameSnapshot(record));
}
} // namespace detail
} // namespace mapweaver
