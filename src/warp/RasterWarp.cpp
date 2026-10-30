#include "RasterWarp.h"
#include "RasterWarpNative.h"
#include "KernelMemory.h"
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
using PointResult = Result<std::array<double, 2>>;

Status Failure(const StatusCode code, const char* message)
{
    return Status::Error(code, OperationStage::Processing, message);
}

bool ValidMapping(const DisplayAxisMapping& mapping)
{
    return mapping.xAxisIndex < 2 && mapping.yAxisIndex < 2 && mapping.xAxisIndex != mapping.yAxisIndex
        && (mapping.xSign == -1 || mapping.xSign == 1) && (mapping.ySign == -1 || mapping.ySign == 1);
}

std::array<double, 2> GridToWorld(const PixelGrid& grid, const std::array<double, 2>& point)
{
    const auto& transform = grid.transform;
    return {{transform[0] + point[0] * transform[1] + point[1] * transform[2], transform[3] + point[0] * transform[4] + point[1] * transform[5]}};
}

std::array<double, 2> WorldToGrid(const PixelGrid& grid, const std::array<double, 2>& point)
{
    const auto& transform = grid.transform;
    const double scale = std::max({std::abs(transform[1]), std::abs(transform[2]), std::abs(transform[4]), std::abs(transform[5])});
    const double columnX = transform[1] / scale;
    const double rowX = transform[2] / scale;
    const double columnY = transform[4] / scale;
    const double rowY = transform[5] / scale;
    const double determinant = columnX * rowY - rowX * columnY;
    const double x = (point[0] - transform[0]) / scale;
    const double y = (point[1] - transform[3]) / scale;
    return {{(x * rowY - y * rowX) / determinant, (y * columnX - x * columnY) / determinant}};
}

std::array<double, 2> ToNative(const DisplayAxisMapping& mapping, const std::array<double, 2>& point)
{
    std::array<double, 2> native{};
    native[mapping.xAxisIndex] = point[0] * mapping.xSign;
    native[mapping.yAxisIndex] = point[1] * mapping.ySign;
    return native;
}

std::array<double, 2> ToDisplay(const DisplayAxisMapping& mapping, const std::array<double, 2>& point)
{
    return {{point[mapping.xAxisIndex] * mapping.xSign, point[mapping.yAxisIndex] * mapping.ySign}};
}

PointResult TargetToSourceWorld(const RasterWarpPlan& plan, const std::array<double, 2>& point, const WorkContext& context)
{
    const auto transformed = plan.operation->Transform(ProjectionDirection::Inverse, ToNative(plan.target.displayMapping, GridToWorld(plan.target.grid, point)), context);
    return transformed.IsSuccess() ? PointResult::Success(ToDisplay(plan.sourceMapping, *transformed.GetValue())) : transformed;
}

PointResult SourceWorldToTarget(const RasterWarpPlan& plan, const std::array<double, 2>& point, const WorkContext& context)
{
    const auto transformed = plan.operation->Transform(ProjectionDirection::Forward, ToNative(plan.sourceMapping, point), context);
    return transformed.IsSuccess() ? PointResult::Success(WorldToGrid(plan.target.grid, ToDisplay(plan.target.displayMapping, *transformed.GetValue()))) : transformed;
}

Status KernelFailure(const KernelStatus code, const WorkContext& context)
{
    if (context.IsStopRequested())
    {
        return context.GetStopStatus();
    }
    const auto mapped = code == KernelStatus::ResourceExhausted ? StatusCode::ResourceExhausted
        : code == KernelStatus::Canceled ? StatusCode::Canceled : code == KernelStatus::DeadlineExceeded ? StatusCode::DeadlineExceeded
        : code == KernelStatus::InvalidArgument ? StatusCode::InvalidArgument : code == KernelStatus::TransformFailure ? StatusCode::OutsideDomain : StatusCode::InternalError;
    return Failure(mapped, "Raster reprojection backend did not produce a complete result");
}

struct Callbacks
{
    const RasterWarpPlan& plan;
    const WorkContext& context;
    KernelMemoryDomain* memory;
    bool planning;
    Status failure = Status::Ok();
    static void* Allocate(void* argument, const std::size_t numBytes, const std::size_t alignment) noexcept
    {
        auto& self = *static_cast<Callbacks*>(argument);
        return self.memory == nullptr ? nullptr : KernelMemoryDomain::Allocate(self.memory->GetUserData(), numBytes, alignment);
    }
    static void Free(void* argument, void* block) noexcept
    {
        auto& self = *static_cast<Callbacks*>(argument);
        KernelMemoryDomain::Free(self.memory->GetUserData(), block);
    }
    static KernelStopReason Stop(void* argument) noexcept
    {
        const auto& work = static_cast<Callbacks*>(argument)->context;
        const auto reason = work.stop->reason.load();
        return reason == StatusCode::Canceled ? KernelStopReason::Canceled
            : reason == StatusCode::DeadlineExceeded || std::chrono::steady_clock::now() >= work.deadline ? KernelStopReason::DeadlineExceeded : KernelStopReason::None;
    }
    static int Transform(void* argument, const KernelTransformDirection direction, const int numPoints, double* x, double* y, double*, int* succeeded)
    {
        auto& self = *static_cast<Callbacks*>(argument);
        for (int index = 0; index < numPoints; index++)
        {
            if ((index & 63) == 0 && self.context.IsStopRequested())
            {
                self.failure = self.context.GetStopStatus();
                return 0;
            }
            const std::array<double, 2> point{{x[index], y[index]}};
            const auto transformed = self.planning
                ? direction == KernelTransformDirection::SourceToTarget ? TargetToSourceWorld(self.plan, point, self.context) : SourceWorldToTarget(self.plan, point, self.context)
                : TransformRasterPoint(self.plan, direction == KernelTransformDirection::TargetToSource, point, self.context);
            succeeded[index] = transformed.IsSuccess() ? 1 : 0;
            if (transformed.IsSuccess())
            {
                x[index] = (*transformed.GetValue())[0];
                y[index] = (*transformed.GetValue())[1];
            }
            else if (transformed.GetStatus().GetCode() != StatusCode::OutsideDomain && transformed.GetStatus().GetCode() != StatusCode::InvalidArgument)
            {
                self.failure = transformed.GetStatus();
                return 0;
            }
        }
        return 1;
    }
    KernelCallbacks Get() noexcept
    {
        return {this, Allocate, Free, Transform, Stop};
    }
};
}

PointResult TransformRasterPoint(const RasterWarpPlan& plan, const bool targetToSource, const std::array<double, 2>& point, const WorkContext& context)
{
    if (!context.stop || !plan.operation || !ValidMapping(plan.sourceMapping) || !ValidMapping(plan.target.displayMapping)
        || !std::isfinite(point[0]) || !std::isfinite(point[1]))
    {
        return PointResult::Failure(Failure(StatusCode::InvalidArgument, "Raster transform inputs are invalid"));
    }
    const auto transformed = targetToSource ? TargetToSourceWorld(plan, point, context)
        : SourceWorldToTarget(plan, GridToWorld(plan.request.requestGrid, point), context);
    if (!transformed.IsSuccess())
    {
        return transformed;
    }
    const auto output = targetToSource ? WorldToGrid(plan.request.requestGrid, *transformed.GetValue()) : *transformed.GetValue();
    return std::isfinite(output[0]) && std::isfinite(output[1]) ? PointResult::Success(output)
        : PointResult::Failure(Failure(StatusCode::OutsideDomain, "Raster transform has no finite pixel coordinate"));
}

Result<std::shared_ptr<RasterWarpPlan>> PlanRasterWarp(const CrsSnapshot& source, const ViewSpec& target,
    const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, const CoordinateOperationPolicy policy)
{
    using Output = Result<std::shared_ptr<RasterWarpPlan>>;
    if (!context.stop || !target.crs || !IsPixelGridValid(target.grid) || !ValidMapping(target.displayMapping))
    {
        return Output::Failure(Failure(StatusCode::InvalidArgument, "Raster target grid is invalid"));
    }
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if (target.grid.numColumns > limits.numImageSidePixels || target.grid.numRows > limits.numImageSidePixels
        || static_cast<std::uint64_t>(target.grid.numColumns) * target.grid.numRows > limits.numImagePixels)
    {
        return Output::Failure(Failure(StatusCode::ResourceExhausted, "Raster target dimensions exceed the configured limits"));
    }
    const auto sourceMapping = source.GetDefaultDisplayMapping();
    if (!sourceMapping.IsSuccess())
    {
        return Output::Failure(sourceMapping.GetStatus());
    }
    const auto operation = ProjectionOperation::Create(source, *target.crs, resources, ledger, context, policy);
    if (!operation.IsSuccess())
    {
        return Output::Failure(operation.GetStatus());
    }
    const auto reserved = ledger.TryReserve(sizeof(RasterWarpPlan) + 4096);
    const auto working = ledger.TryReserve(1024 * 1024);
    if (!reserved.IsSuccess() || !working.IsSuccess())
    {
        return Output::Failure(!reserved.IsSuccess() ? reserved.GetStatus() : working.GetStatus());
    }
    try
    {
        const auto plan = std::make_shared<RasterWarpPlan>();
        plan->lease = *reserved.GetValue();
        plan->operation = *operation.GetValue();
        plan->target = target;
        plan->sourceMapping = *sourceMapping.GetValue();
        Callbacks callbacks{*plan, context, nullptr, true};
        const auto nativeCallbacks = callbacks.Get();
        RasterSuggestedGrid suggested;
        const auto suggestedStatus = MapWeaverSuggestRasterGrid(target.grid.numColumns, target.grid.numRows, &nativeCallbacks, &suggested);
        if (!callbacks.failure.IsSuccess() || suggestedStatus != KernelStatus::Ok)
        {
            return Output::Failure(!callbacks.failure.IsSuccess() ? callbacks.failure : KernelFailure(suggestedStatus, context));
        }
        const double stepX = std::abs(suggested.transform[1]);
        const double stepY = std::abs(suggested.transform[5]);
        if (!std::isfinite(stepX) || !std::isfinite(stepY) || stepX <= 0 || stepY <= 0)
        {
            return Output::Failure(Failure(StatusCode::OutsideDomain, "Raster source resolution is not finite and positive"));
        }
        std::array<double, 4> bounds{{suggested.bounds[0], suggested.bounds[1], suggested.bounds[2], suggested.bounds[3]}};
        std::uint64_t numValid = 0;
        // GDAL建议不是中心需求的全集证明；遍历本次全部真实中心，补齐采样邻域。
        for (std::uint32_t row = 0; row < target.grid.numRows; row++)
        {
            for (std::uint32_t column = 0; column < target.grid.numColumns; column++)
            {
                const auto point = TargetToSourceWorld(*plan, {{column + 0.5, row + 0.5}}, context);
                if (!point.IsSuccess())
                {
                    if (point.GetStatus().GetCode() == StatusCode::OutsideDomain)
                    {
                        continue;
                    }
                    return Output::Failure(point.GetStatus());
                }
                numValid++;
                bounds[0] = std::min(bounds[0], (*point.GetValue())[0] - stepX);
                bounds[1] = std::min(bounds[1], (*point.GetValue())[1] - stepY);
                bounds[2] = std::max(bounds[2], (*point.GetValue())[0] + stepX);
                bounds[3] = std::max(bounds[3], (*point.GetValue())[1] + stepY);
            }
        }
        if (numValid == 0)
        {
            return Output::Failure(Failure(StatusCode::OutsideDomain, "No target center has a defined source coordinate"));
        }
        if (source.GetKind() == CrsKind::Geographic)
        {
            const double pi = std::acos(-1.0);
            const auto& axes = source.GetAxes();
            const double longitudeLimit = pi / axes[plan->sourceMapping.xAxisIndex].unitToSi;
            const double latitudeLimit = (pi / 2) / axes[plan->sourceMapping.yAxisIndex].unitToSi;
            bounds[0] = std::max(bounds[0], -longitudeLimit);
            bounds[2] = std::min(bounds[2], longitudeLimit);
            bounds[1] = std::max(bounds[1], -latitudeLimit);
            bounds[3] = std::min(bounds[3], latitudeLimit);
        }
        const double columns = std::ceil((bounds[2] - bounds[0]) / stepX);
        const double rows = std::ceil((bounds[3] - bounds[1]) / stepY);
        if (!std::isfinite(columns) || !std::isfinite(rows) || columns < 1 || rows < 1 || columns > limits.numImageSidePixels || rows > limits.numImageSidePixels
            || columns * rows > static_cast<double>(limits.numImagePixels))
        {
            return Output::Failure(Failure(StatusCode::ResourceExhausted, "Raster source grid exceeds the configured limits"));
        }
        auto& request = plan->request;
        request.sourceBounds = bounds;
        request.requestGrid.numColumns = static_cast<std::uint32_t>(columns);
        request.requestGrid.numRows = static_cast<std::uint32_t>(rows);
        request.requestGrid.transform = {{bounds[0], (bounds[2] - bounds[0]) / columns, 0, bounds[3], 0, -(bounds[3] - bounds[1]) / rows}};
        if (!IsPixelGridValid(request.requestGrid))
        {
            return Output::Failure(Failure(StatusCode::OutsideDomain, "Raster source grid cannot be represented"));
        }
        if (context.IsStopRequested())
        {
            return Output::Failure(context.GetStopStatus());
        }
        return Output::Success(plan);
    }
    catch (const std::bad_alloc&)
    {
        return Output::Failure(Failure(StatusCode::ResourceExhausted, "Raster planning memory could not be allocated"));
    }
}

Result<std::shared_ptr<LinearImage>> WarpRasterImage(const RgbaImage& source, const RasterWarpPlan& plan, const KernelSampling sampling,
    BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, const KernelAreaProvider* areaProvider)
{
    using Output = Result<std::shared_ptr<LinearImage>>;
    if (!context.stop)
    {
        return Output::Failure(Failure(StatusCode::InvalidArgument, "A current raster work context is required"));
    }
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if (!plan.operation || !ValidMapping(plan.sourceMapping) || !ValidMapping(plan.target.displayMapping) || !IsPixelGridValid(plan.target.grid)
        || !IsPixelGridValid(plan.request.requestGrid) || (sampling != KernelSampling::Nearest && sampling != KernelSampling::Bilinear
            && (sampling != KernelSampling::TargetArea || areaProvider == nullptr)))
    {
        return Output::Failure(Failure(StatusCode::InvalidArgument, "Raster sampling plan is invalid"));
    }
    if (source.width != plan.request.requestGrid.numColumns || source.height != plan.request.requestGrid.numRows
        || static_cast<std::uint64_t>(source.width) * source.height * 4 != source.pixels.size()
        || (!source.validity.empty() && source.validity.size() != static_cast<std::size_t>(source.width) * source.height))
    {
        return Output::Failure(Failure(StatusCode::InvalidImage, "Raster source image does not match the actual request grid"));
    }
    try
    {
        const auto converted = MakeLinearImage(source.width, source.height, ledger, limits);
        if (!converted.IsSuccess())
        {
            return converted;
        }
        auto& linear = **converted.GetValue();
        for (std::size_t offset = 0; offset < source.pixels.size(); offset += 4)
        {
            if ((offset & 255) == 0 && context.IsStopRequested())
            {
                return Output::Failure(context.GetStopStatus());
            }
            const double alpha = source.pixels[offset + 3] / 255.0;
            for (std::size_t channel = 0; channel < 3; channel++)
            {
                linear.pixels[offset + channel] = static_cast<float>(DecodeSrgb(source.pixels[offset + channel]) * alpha);
            }
            linear.pixels[offset + 3] = static_cast<float>(alpha);
        }
        const auto target = MakeLinearImage(plan.target.grid.numColumns, plan.target.grid.numRows, ledger, limits);
        if (!target.IsSuccess())
        {
            return target;
        }
        KernelMemoryDomain memory(ledger);
        Callbacks callbacks{plan, context, &memory, false};
        const auto nativeCallbacks = callbacks.Get();
        auto& output = **target.GetValue();
        KernelRequest request;
        request.sampling = sampling;
        request.sourceWidth = source.width;
        request.sourceHeight = source.height;
        request.sourceRgba = linear.pixels.data();
        request.sourceStrideBytes = static_cast<std::size_t>(source.width) * 4 * sizeof(float);
        request.sourceCapacityBytes = linear.pixels.size() * sizeof(float);
        request.targetWidth = output.width;
        request.targetHeight = output.height;
        request.targetRgba = output.pixels.data();
        request.targetStrideBytes = static_cast<std::size_t>(output.width) * 4 * sizeof(float);
        request.targetCapacityBytes = output.pixels.size() * sizeof(float);
        request.areaProvider = areaProvider;
        request.sourceValidity = source.validity.empty() ? nullptr : source.validity.data();
        request.validityCapacityBytes = source.validity.size();
        KernelObservation observation;
        const auto result = MapWeaverRunKernel(&request, &nativeCallbacks, &observation);
        if (!callbacks.failure.IsSuccess() || result != KernelStatus::Ok)
        {
            return Output::Failure(!callbacks.failure.IsSuccess() ? callbacks.failure : KernelFailure(result, context));
        }
        if (context.IsStopRequested())
        {
            return Output::Failure(context.GetStopStatus());
        }
        return target;
    }
    catch (const std::bad_alloc&)
    {
        return Output::Failure(Failure(StatusCode::ResourceExhausted, "Raster working image memory could not be allocated"));
    }
}
}
}
