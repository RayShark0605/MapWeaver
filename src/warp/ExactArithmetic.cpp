#include "ExactArithmetic.h"
#include <boost/version.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

static_assert(BOOST_VERSION == 109200, "Pinned private numeric version required");
static_assert(__cplusplus == 201402L, "Numeric implementation must remain C++14");

namespace mapweaver
{
namespace detail
{
namespace
{
thread_local ExactArithmeticScope* currentScope = nullptr;

struct alignas(16) ExactBlockHeader
{
    void* userData;
    void (*free)(void*, void*);
};

BudgetLedger ValidateDomain(BudgetLedger ledger, const WorkContext& context, const ExactArithmeticLimits& limits)
{
    if (!context.stop || limits.numMaxIntegerBits < 64 || limits.numMaxIntegerBits > 65536 || limits.numMaxOperations == 0 || limits.numMaxAllocationBytes < 64 || limits.numMaxAllocations == 0 || sizeof(double) != 8 || sizeof(float) != 4 || !std::numeric_limits<double>::is_iec559 || !std::numeric_limits<float>::is_iec559)
    {
        throw ExactArithmeticFailure(ExactFailureCode::InvalidArgument);
    }
    return ledger;
}

ExactArithmeticDomain& BeginOperation()
{
    auto& domain = ExactArithmeticScope::GetCurrent().GetDomain();
    domain.BeginOperation();
    return domain;
}

bool IntegerFits(const ExactIntegerBackend& integer, std::uint32_t maxBits)
{
    const auto numLimbs = integer.size();
    constexpr auto numBitsPerLimb = std::numeric_limits<boost::multiprecision::limb_type>::digits;
    if (numLimbs == 0)
    {
        throw ExactArithmeticFailure(ExactFailureCode::BackendFailure);
    }
    std::uint64_t numBits = static_cast<std::uint64_t>(numLimbs - 1) * numBitsPerLimb;
    auto highestLimb = integer.limbs()[numLimbs - 1];
    while (highestLimb != 0)
    {
        numBits++;
        highestLimb >>= 1;
    }
    return numBits <= maxBits;
}

void ValidateNumber(const ExactRational& value)
{
    // 只读已拥有的后端limb，不为检查复制大数；外域输入也须满足接收域的逻辑位数。
    const auto maxBits = ExactArithmeticScope::GetCurrent().GetDomain().GetLimits().numMaxIntegerBits;
    if (!IntegerFits(value.backend().num(), maxBits) || !IntegerFits(value.backend().denom(), maxBits))
    {
        throw ExactArithmeticFailure(ExactFailureCode::ResourceExhausted);
    }
}

ExactRational Decode(std::uint64_t bits, int precision, int exponentBits, int bias)
{
    const auto fractionMask = (std::uint64_t(1) << (precision - 1)) - 1;
    const auto exponentMask = (std::uint64_t(1) << exponentBits) - 1;
    const auto exponent = (bits >> (precision - 1)) & exponentMask;
    const auto fraction = bits & fractionMask;
    if (exponent == exponentMask)
    {
        throw ExactArithmeticFailure(ExactFailureCode::InvalidArgument);
    }
    ExactInteger numerator = exponent == 0 ? fraction : fraction | (std::uint64_t(1) << (precision - 1));
    ExactInteger denominator = 1;
    const int shift = (exponent == 0 ? 1 - bias : static_cast<int>(exponent) - bias) - (precision - 1);
    if (shift >= 0)
    {
        numerator <<= shift;
    }
    else
    {
        denominator <<= -shift;
    }
    if ((bits >> (precision - 1 + exponentBits)) != 0)
    {
        numerator = -numerator;
    }
    return ExactRational(numerator, denominator);
}

template<class Calculation>
ExactRational Evaluate(Calculation calculation)
{
    auto& domain = BeginOperation();
    ExactRational result = calculation();
    ValidateNumber(result);
    domain.CheckStop();
    return result;
}

struct BinaryBounds
{
    std::uint64_t lower;
    std::uint64_t upper;
};

BinaryBounds PositiveBinaryBounds(const ExactRational& value, int precision, int minExponent, int maxExponent)
{
    ExactInteger numerator = boost::multiprecision::numerator(value);
    ExactInteger denominator = boost::multiprecision::denominator(value);
    if (numerator < 0)
    {
        numerator = -numerator;
    }
    if (numerator == 0)
    {
        return {0, 0};
    }
    int exponent = static_cast<int>(boost::multiprecision::msb(numerator)) - static_cast<int>(boost::multiprecision::msb(denominator));
    const bool belowPower = exponent >= 0 ? numerator < ExactInteger(denominator << exponent) : ExactInteger(numerator << -exponent) < denominator;
    if (belowPower)
    {
        exponent--;
    }
    if (exponent > maxExponent)
    {
        throw ExactArithmeticFailure(ExactFailureCode::PrecisionNotMet);
    }
    const int scale = precision - 1 - std::max(exponent, minExponent);
    if (scale >= 0)
    {
        numerator <<= scale;
    }
    else
    {
        denominator <<= -scale;
    }
    const ExactInteger quotient = numerator / denominator;
    const ExactInteger remainder = numerator % denominator;
    const auto significand = quotient.convert_to<std::uint64_t>();
    const auto implicitBit = std::uint64_t(1) << (precision - 1);
    const auto lower = exponent < minExponent ? significand : (static_cast<std::uint64_t>(exponent - minExponent + 1) << (precision - 1)) | (significand - implicitBit);
    const auto upper = lower + (remainder == 0 ? 0 : 1);
    const auto infinity = static_cast<std::uint64_t>(maxExponent - minExponent + 2) << (precision - 1);
    if (upper >= infinity)
    {
        throw ExactArithmeticFailure(ExactFailureCode::PrecisionNotMet);
    }
    return {lower, upper};
}
} // namespace

ExactArithmeticDomain::ExactArithmeticDomain(BudgetLedger ledger, const WorkContext& context, const ExactArithmeticLimits& limits)
    : memory(ValidateDomain(std::move(ledger), context, limits)), context(context), limits(limits)
{
}

void ExactArithmeticDomain::CheckStop()
{
    if (!stopped)
    {
        const auto reason = context.stop->reason.load();
        if (reason != StatusCode::Ok)
        {
            stopped = true;
            stopReason = reason == StatusCode::DeadlineExceeded ? ExactFailureCode::DeadlineExceeded : ExactFailureCode::Canceled;
        }
        else if (std::chrono::steady_clock::now() >= context.deadline)
        {
            stopped = true;
            stopReason = ExactFailureCode::DeadlineExceeded;
        }
    }
    if (stopped)
    {
        throw ExactArithmeticFailure(stopReason);
    }
}

void ExactArithmeticDomain::BeginOperation()
{
    CheckStop();
    if (numOperations >= limits.numMaxOperations)
    {
        throw ExactArithmeticFailure(ExactFailureCode::ResourceExhausted);
    }
    numOperations++;
}

void ExactArithmeticDomain::RecordAllocation()
{
    CheckStop();
    if (numAllocations >= limits.numMaxAllocations)
    {
        throw ExactArithmeticFailure(ExactFailureCode::ResourceExhausted);
    }
    numAllocations++;
}

const ExactArithmeticLimits& ExactArithmeticDomain::GetLimits() const noexcept
{
    return limits;
}

std::uint64_t ExactArithmeticDomain::GetNumAllocationAttempts() const noexcept
{
    return numAllocations;
}

ExactAllocatorCallbacks ExactArithmeticDomain::GetDefaultCallbacks() const noexcept
{
    return {memory.GetUserData(), KernelMemoryDomain::Allocate, KernelMemoryDomain::Free};
}

ExactArithmeticScope::ExactArithmeticScope(ExactArithmeticDomain& domain, const ExactAllocatorCallbacks& callbacks)
    : domain(domain), callbacks(callbacks), previous(currentScope)
{
    if (callbacks.allocate == nullptr && callbacks.free == nullptr && callbacks.userData == nullptr)
    {
        this->callbacks = domain.GetDefaultCallbacks();
    }
    else if (callbacks.allocate == nullptr || callbacks.free == nullptr)
    {
        throw ExactArithmeticFailure(ExactFailureCode::InvalidArgument);
    }
    currentScope = this;
}

ExactArithmeticScope::~ExactArithmeticScope()
{
    currentScope = previous;
}

ExactArithmeticDomain& ExactArithmeticScope::GetDomain() const noexcept
{
    return domain;
}

const ExactAllocatorCallbacks& ExactArithmeticScope::GetCallbacks() const noexcept
{
    return callbacks;
}

ExactArithmeticScope& ExactArithmeticScope::GetCurrent()
{
    if (currentScope == nullptr)
    {
        throw ExactArithmeticFailure(ExactFailureCode::NotReady);
    }
    return *currentScope;
}

void* AllocateExactBytes(std::size_t numBytes, std::size_t alignment)
{
    auto& scope = ExactArithmeticScope::GetCurrent();
    auto& domain = scope.GetDomain();
    domain.RecordAllocation();
    if (numBytes > domain.GetLimits().numMaxAllocationBytes - sizeof(ExactBlockHeader) || numBytes > std::numeric_limits<std::size_t>::max() - sizeof(ExactBlockHeader) || alignment == 0 || (alignment & (alignment - 1)) != 0 || alignment > alignof(ExactBlockHeader))
    {
        throw ExactArithmeticFailure(ExactFailureCode::ResourceExhausted);
    }
    const auto callbacks = scope.GetCallbacks();
    void* const memory = callbacks.allocate(callbacks.userData, sizeof(ExactBlockHeader) + numBytes, alignof(ExactBlockHeader));
    if (memory == nullptr)
    {
        throw ExactArithmeticFailure(ExactFailureCode::ResourceExhausted);
    }
    if (reinterpret_cast<std::uintptr_t>(memory) % alignof(ExactBlockHeader) != 0)
    {
        callbacks.free(callbacks.userData, memory);
        throw ExactArithmeticFailure(ExactFailureCode::BackendFailure);
    }
    try
    {
        domain.CheckStop();
    }
    catch (...)
    {
        callbacks.free(callbacks.userData, memory);
        throw;
    }
    auto* const header = new (memory) ExactBlockHeader{callbacks.userData, callbacks.free};
    return header + 1;
}

void FreeExactBytes(void* memory) noexcept
{
    if (memory != nullptr)
    {
        auto* const header = static_cast<ExactBlockHeader*>(memory) - 1;
        const auto saved = *header;
        header->~ExactBlockHeader();
        saved.free(saved.userData, header);
    }
}

ExactRational ExactFromBinary64(double value)
{
    return Evaluate([value]()
    {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        return Decode(bits, 53, 11, 1023);
    });
}

ExactRational ExactFromBinary32(float value)
{
    return Evaluate([value]()
    {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        return Decode(bits, 24, 8, 127);
    });
}

ExactRational ExactAdd(const ExactRational& left, const ExactRational& right)
{
    return Evaluate([&]()
    {
        ValidateNumber(left);
        ValidateNumber(right);
        return ExactRational(left + right);
    });
}

ExactRational ExactSubtract(const ExactRational& left, const ExactRational& right)
{
    return Evaluate([&]()
    {
        ValidateNumber(left);
        ValidateNumber(right);
        return ExactRational(left - right);
    });
}

ExactRational ExactMultiply(const ExactRational& left, const ExactRational& right)
{
    return Evaluate([&]()
    {
        ValidateNumber(left);
        ValidateNumber(right);
        return ExactRational(left * right);
    });
}

ExactRational ExactDivide(const ExactRational& left, const ExactRational& right)
{
    return Evaluate([&]()
    {
        ValidateNumber(left);
        ValidateNumber(right);
        if (right == 0)
        {
            throw ExactArithmeticFailure(ExactFailureCode::InvalidArgument);
        }
        return ExactRational(left / right);
    });
}

int ExactCompare(const ExactRational& left, const ExactRational& right)
{
    auto& domain = BeginOperation();
    ValidateNumber(left);
    ValidateNumber(right);
    const int result = left < right ? -1 : left > right ? 1 : 0;
    domain.CheckStop();
    return result;
}

std::int64_t ExactFloorToInt64(const ExactRational& value)
{
    auto& domain = BeginOperation();
    ValidateNumber(value);
    const ExactInteger numerator = boost::multiprecision::numerator(value);
    const ExactInteger denominator = boost::multiprecision::denominator(value);
    ExactInteger quotient = numerator / denominator;
    if (numerator < 0 && numerator % denominator != 0)
    {
        quotient--;
    }
    if (quotient < std::numeric_limits<std::int64_t>::min() || quotient > std::numeric_limits<std::int64_t>::max())
    {
        throw ExactArithmeticFailure(ExactFailureCode::PrecisionNotMet);
    }
    domain.CheckStop();
    return quotient.convert_to<std::int64_t>();
}

ExactDoubleBounds ExactBinary64Bounds(const ExactRational& value)
{
    auto& domain = BeginOperation();
    ValidateNumber(value);
    const auto bits = PositiveBinaryBounds(value, 53, -1022, 1023);
    double lower = 0;
    double upper = 0;
    std::memcpy(&lower, &bits.lower, sizeof(lower));
    std::memcpy(&upper, &bits.upper, sizeof(upper));
    domain.CheckStop();
    return value < 0 ? ExactDoubleBounds{-upper, -lower} : ExactDoubleBounds{lower, upper};
}

float ExactRoundToFloat32(const ExactRational& value, double numMaxAbsoluteError)
{
    auto& domain = BeginOperation();
    ValidateNumber(value);
    if (!std::isfinite(numMaxAbsoluteError) || numMaxAbsoluteError < 0)
    {
        throw ExactArithmeticFailure(ExactFailureCode::InvalidArgument);
    }
    const auto bits = PositiveBinaryBounds(value, 24, -126, 127);
    const ExactRational magnitude = value < 0 ? ExactRational(-value) : value;
    const ExactRational low = Decode(bits.lower, 24, 8, 127);
    const ExactRational high = Decode(bits.upper, 24, 8, 127);
    const ExactRational midpoint = (low + high) / 2;
    std::uint32_t rounded = static_cast<std::uint32_t>(magnitude < midpoint || (magnitude == midpoint && (bits.lower & 1) == 0) ? bits.lower : bits.upper);
    if (value < 0)
    {
        rounded |= 0x80000000U;
    }
    const ExactRational decoded = Decode(rounded, 24, 8, 127);
    const ExactRational difference = value > decoded ? ExactRational(value - decoded) : ExactRational(decoded - value);
    std::uint64_t toleranceBits = 0;
    std::memcpy(&toleranceBits, &numMaxAbsoluteError, sizeof(toleranceBits));
    const auto tolerance = Decode(toleranceBits, 53, 11, 1023);
    ValidateNumber(tolerance);
    if (difference > tolerance)
    {
        throw ExactArithmeticFailure(ExactFailureCode::PrecisionNotMet);
    }
    float result = 0;
    std::memcpy(&result, &rounded, sizeof(result));
    domain.CheckStop();
    return result;
}
} // namespace detail
} // namespace mapweaver
