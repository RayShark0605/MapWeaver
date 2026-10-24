#include "AffineAreaKernel.h"
#include "KernelHooks.h"
#include <new>

namespace mapweaver
{
namespace detail
{
namespace
{
Result<AreaWeights> NoWeights()
{
    return Result<AreaWeights>::Failure(Status::Error(StatusCode::NotReady, OperationStage::Processing, {}));
}

void* AllocateNative(void*, std::size_t numBytes, std::size_t alignment)
{
    return alignment <= 16 && MapWeaverKernelIsActive() ? MapWeaverKernelMalloc(numBytes) : nullptr;
}

void FreeNative(void*, void* memory)
{
    MapWeaverKernelFree(memory);
}

const ExactAllocatorCallbacks nativeCallbacks{nullptr, AllocateNative, FreeNative};

KernelStatus MapStatus(StatusCode code)
{
    switch (code)
    {
    case StatusCode::Ok: return KernelStatus::Ok;
    case StatusCode::InvalidArgument: return KernelStatus::InvalidArgument;
    case StatusCode::ResourceExhausted: return KernelStatus::ResourceExhausted;
    case StatusCode::Canceled: return KernelStatus::Canceled;
    case StatusCode::DeadlineExceeded: return KernelStatus::DeadlineExceeded;
    case StatusCode::UnsupportedInput: return KernelStatus::PrecisionNotMet;
    default: return KernelStatus::NativeFailure;
    }
}

KernelStatus MapExactFailure(ExactFailureCode code)
{
    switch (code)
    {
    case ExactFailureCode::InvalidArgument: return KernelStatus::InvalidArgument;
    case ExactFailureCode::ResourceExhausted: return KernelStatus::ResourceExhausted;
    case ExactFailureCode::Canceled: return KernelStatus::Canceled;
    case ExactFailureCode::DeadlineExceeded: return KernelStatus::DeadlineExceeded;
    case ExactFailureCode::PrecisionNotMet: return KernelStatus::PrecisionNotMet;
    default: return KernelStatus::NativeFailure;
    }
}

template<class Operation>
KernelStatus Execute(ExactArithmeticDomain& domain, Operation operation) noexcept
{
    try
    {
        ExactArithmeticScope scope(domain, nativeCallbacks);
        domain.CheckStop();
        const auto result = operation();
        domain.CheckStop();
        return result;
    }
    catch (const ExactArithmeticFailure& failure)
    {
        return MapExactFailure(failure.GetCode());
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
} // namespace

AffineAreaKernel::AffineAreaKernel(const AffinePixelMap& mapping, const SourceGridShape& source, BudgetLedger ledger, const WorkContext& context, double numMaxAbsoluteError, const AffineAreaLimits& limits)
    : mapping(mapping), source(source), numMaxAbsoluteError(numMaxAbsoluteError), limits(limits), domain(std::move(ledger), context, limits.arithmetic), weights(NoWeights())
{
}

KernelAreaProvider AffineAreaKernel::GetProvider() noexcept
{
    return {this, Begin, Source, Add, Finish, Retire, source.width, source.height};
}

KernelStatus AffineAreaKernel::Begin(void* argument, std::uint32_t column, std::uint32_t row, std::uint64_t* numWeights) noexcept
{
    auto& state = *static_cast<AffineAreaKernel*>(argument);
    Retire(argument);
    *numWeights = 0;
    return Execute(state.domain, [&]()
    {
        state.weights = BuildAffineAreaWeightsInScope(state.mapping, {static_cast<double>(column), static_cast<double>(row), static_cast<double>(column) + 1, static_cast<double>(row) + 1}, state.source, state.limits.numMaxSourceCandidates);
        if (!state.weights.IsSuccess())
        {
            return MapStatus(state.weights.GetStatus().GetCode());
        }
        *numWeights = state.weights.GetValue()->GetNumWeights();
        return KernelStatus::Ok;
    });
}

KernelStatus AffineAreaKernel::Source(void* argument, std::uint64_t index, std::uint32_t* column, std::uint32_t* row) noexcept
{
    auto& state = *static_cast<AffineAreaKernel*>(argument);
    return Execute(state.domain, [&]()
    {
        if (!state.weights.IsSuccess() || index >= state.weights.GetValue()->GetNumWeights())
        {
            return KernelStatus::InvalidArgument;
        }
        const auto& weight = state.weights.GetValue()->GetWeights()[index];
        *column = weight.sourceColumn;
        *row = weight.sourceRow;
        return KernelStatus::Ok;
    });
}

KernelStatus AffineAreaKernel::Add(void* argument, std::uint64_t index, const float* rgba) noexcept
{
    auto& state = *static_cast<AffineAreaKernel*>(argument);
    return Execute(state.domain, [&]()
    {
        if (!state.weights.IsSuccess() || index >= state.weights.GetValue()->GetNumWeights())
        {
            return KernelStatus::InvalidArgument;
        }
        const auto& weight = state.weights.GetValue()->GetWeights()[index];
        const auto alpha = ExactFromBinary32(rgba[3]);
        if (ExactCompare(alpha, ExactRational(0)) < 0 || ExactCompare(alpha, ExactRational(1)) > 0)
        {
            return KernelStatus::InvalidArgument;
        }
        for (std::size_t band = 0; band < 4; band++)
        {
            const auto channel = band == 3 ? alpha : ExactFromBinary32(rgba[band]);
            state.sums[band] = ExactAdd(state.sums[band], ExactMultiply(weight.fraction, channel));
        }
        state.covered = true;
        return KernelStatus::Ok;
    });
}

KernelStatus AffineAreaKernel::Finish(void* argument, float* rgba, int* covered) noexcept
{
    auto& state = *static_cast<AffineAreaKernel*>(argument);
    return Execute(state.domain, [&]()
    {
        for (std::size_t band = 0; band < 4; band++)
        {
            rgba[band] = ExactRoundToFloat32(state.sums[band], state.numMaxAbsoluteError);
        }
        *covered = state.covered ? 1 : 0;
        return KernelStatus::Ok;
    });
}

void AffineAreaKernel::Retire(void* argument) noexcept
{
    auto& state = *static_cast<AffineAreaKernel*>(argument);
    state.weights = NoWeights();
    state.sums = {};
    state.covered = false;
}
} // namespace detail
} // namespace mapweaver
